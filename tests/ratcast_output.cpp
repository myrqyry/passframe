#include <obs.h>
#ifdef APPBRIDGE_RATCAST_PANEL_TEST
#include "sender_panel.hpp"
#include <QApplication>
#include <memory>
#endif
#include <callback/calldata.h>
#include "appbridge/marker.h"
#include <array>
#include <algorithm>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <util/platform.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %s\n",#x);std::exit(1);}}while(0)
using namespace std::chrono_literals;
static bool hd(){return std::getenv("APPBRIDGE_RATCAST_HD")!=nullptr;}
static unsigned width(){return hd()?1920:320;}
static unsigned height(){return hd()?1080:180;}
static unsigned fps(){return hd()?60:30;}

static const char* name(void*){return "Ratcast test pattern";}
static void* create(obs_data_t*,obs_source_t* s){return s;}
static void destroy(void*){}
static void init_module(const char* path,const char* data){
    obs_module_t* m=nullptr;CHECK(obs_open_module(&m,path,data)==MODULE_SUCCESS);CHECK(obs_init_module(m));
}
struct Samples {
    std::atomic<unsigned> changed{0},audio{0};
    unsigned last=0;
    uint64_t first_change=0;
    std::array<unsigned,24> buckets{},audio_buckets{};
    uint64_t first_audible=0;
    struct Mark {uint64_t ts=0,observed=0;};
    std::array<Mark,9> v{},a{};
    std::array<float,appbridge::marker::window> window{};
    unsigned used=0;
    uint64_t first=0;
};
static void video_cb(void* p,video_data* f){
    auto& s=*static_cast<Samples*>(p);
    const auto* pixel=f->data[0]+(height()/2)*f->linesize[0]+(width()/2)*4;
    unsigned value=pixel[2]/32+8*(pixel[1]/32)+64*(pixel[0]/32);
    if(value && s.last!=value){
        ++s.changed;
        const auto now=os_gettime_ns();
        if(!s.first_change)s.first_change=now;
        auto second=(now-s.first_change)/1000000000ull;
        if(second<s.buckets.size())++s.buckets[second];
    }
    s.last=value;
    unsigned code=0;bool valid=true;
    for(unsigned k=0;k<8;++k){
        const auto* q=f->data[0]+(height()/6)*f->linesize[0]+(width()/16+width()/8*k)*4;
        const bool white=q[0]>200&&q[1]>200&&q[2]>200;
        const bool black=q[0]<50&&q[1]<50&&q[2]<50;
        valid &= white||black;if(white)code|=1u<<k;
    }
    const unsigned id=valid?appbridge::marker::visual_id(code):0;
    if(id&&!s.v[id].ts)s.v[id]={f->timestamp,os_gettime_ns()};
}
static void audio_cb(void* p,size_t,audio_data* f){
    auto& s=*static_cast<Samples*>(p);
    const float* v=reinterpret_cast<const float*>(f->data[0]);
    // A single midpoint sample can land near a tone's zero crossing.
    // Measure the entire block in the sustained fixture instead.
    if(v&&f->frames){
        bool audible=std::abs(v[f->frames/2])>.025f;
        if(hd()){
            double energy=0;
            for(unsigned k=0;k<f->frames;++k)energy+=double(v[k])*v[k];
            audible=energy/f->frames>.015*.015;
        }
        if(audible){
            ++s.audio;
            const auto now=os_gettime_ns();
            if(!s.first_audible)s.first_audible=now;
            const auto second=(now-s.first_audible)/1000000000ull;
            if(second<s.audio_buckets.size())++s.audio_buckets[second];
        }
    }
    if(!v)return;
    for(unsigned k=0;k<f->frames;++k){
        if(!s.used)s.first=f->timestamp+uint64_t(k)*1000000000ull/48000;
        s.window[s.used++]=v[k];
        if(s.used==s.window.size()){
            unsigned id=appbridge::marker::audio_id(s.window.data());
            if(id&&!s.a[id].ts)s.a[id]={s.first,os_gettime_ns()};
            s.used=0;
        }
    }
}
static void print_marks(const Samples& samples,const char* stage){
    for(unsigned id=1;id<9;++id){
        auto v=samples.v[id],a=samples.a[id];
        if(v.ts&&a.ts)printf("%s %u %llu %llu %llu %llu\n",stage,id,(unsigned long long)v.ts,(unsigned long long)a.ts,(unsigned long long)v.observed,(unsigned long long)a.observed);
    }
}
static void send(const char* port,const char* ready,bool fault,bool recover){
    std::atomic<int> stop_code{999};
    auto on_stop=[](void* p,calldata_t* data){static_cast<std::atomic<int>*>(p)->store((int)calldata_int(data,"code"));};
    const bool nvenc=std::getenv("APPBRIDGE_RATCAST_NVENC")!=nullptr;
    if(nvenc)init_module("/usr/lib/x86_64-linux-gnu/obs-plugins/obs-nvenc.so","/usr/share/obs/obs-plugins/obs-nvenc");
    else init_module("/usr/lib/x86_64-linux-gnu/obs-plugins/obs-x264.so","/usr/share/obs/obs-plugins/obs-x264");
    init_module("/usr/lib/x86_64-linux-gnu/obs-plugins/obs-ffmpeg.so","/usr/share/obs/obs-plugins/obs-ffmpeg");
    obs_source_info i{};i.id="ratcast_test_pattern";i.type=OBS_SOURCE_TYPE_INPUT;i.output_flags=OBS_SOURCE_ASYNC_VIDEO|OBS_SOURCE_AUDIO;
    i.get_name=name;i.create=create;i.destroy=destroy;obs_register_source(&i);
    auto* source=obs_source_create(i.id,"pattern",nullptr,nullptr);CHECK(source);
    obs_set_output_source(0,source);
    obs_encoder_t* v=nullptr;obs_encoder_t* a=nullptr;obs_output_t* output=nullptr;
#ifdef APPBRIDGE_RATCAST_PANEL_TEST
    std::unique_ptr<appbridge::ratcast::SenderPanel> panel;
    if(std::getenv("APPBRIDGE_RATCAST_PANEL")){
        CHECK(!fault&&!recover);
        panel=std::make_unique<appbridge::ratcast::SenderPanel>();
        auto* portBox=panel->findChild<QSpinBox*>("ratcast.port");
        auto* bitrate=panel->findChild<QSpinBox*>("ratcast.bitrate");
        auto* startButton=panel->findChild<QPushButton*>("ratcast.start");
        auto* stopButton=panel->findChild<QPushButton*>("ratcast.stop");
        CHECK(portBox&&bitrate&&startButton&&stopButton&&startButton->isEnabled()&&!stopButton->isEnabled());
        CHECK(!panel->output());
        auto* encoder=panel->findChild<QComboBox*>("ratcast.encoder");
        auto* track=panel->findChild<QComboBox*>("ratcast.track");
        auto* stats=panel->findChild<QLabel*>("ratcast.stats");
        CHECK(encoder&&track&&stats&&track->count()==6);
        const auto encoderIndex=encoder->findData(nvenc?"obs_nvenc_h264_soft":"obs_x264");
        CHECK(encoderIndex>=0);encoder->setCurrentIndex(encoderIndex);
        portBox->setValue(std::atoi(port));bitrate->setValue(500);
        startButton->click();output=panel->output();
        CHECK(output&&obs_output_active(output)&&!startButton->isEnabled()&&stopButton->isEnabled()&&!portBox->isEnabled());
        CHECK(!encoder->isEnabled()&&!track->isEnabled()&&!bitrate->isEnabled());
        printf("RATCAST_ENCODER id=%s\n",obs_encoder_get_id(obs_output_get_video_encoder(output)));
        printf("RATCAST_PANEL started=1 controls_locked=1\n");
    }else
#endif
    {
    auto* settings=obs_data_create();
    obs_data_set_string(settings,"preset","ultrafast");obs_data_set_string(settings,"tune","zerolatency");
    obs_data_set_int(settings,"bitrate",hd()?4500:500);obs_data_set_int(settings,"keyint_sec",1);
    if(nvenc){
        obs_data_set_string(settings,"preset","p1");obs_data_set_string(settings,"tune","ull");
        obs_data_set_string(settings,"multipass","disabled");
        obs_data_set_bool(settings,"lookahead",false);obs_data_set_bool(settings,"adaptive_quantization",false);
        obs_data_set_int(settings,"bf",0);obs_data_set_bool(settings,"repeat_headers",true);
    }
    const char* encoder_id=nvenc?"obs_nvenc_h264_soft":"obs_x264";
    v=obs_video_encoder_create(encoder_id,"test video",settings,nullptr);CHECK(v);
    if(std::getenv("APPBRIDGE_RATCAST_GPU") || (nvenc && std::getenv("APPBRIDGE_RATCAST_NVDEC")))
        obs_encoder_set_preferred_video_format(v,VIDEO_FORMAT_NV12);
    printf("RATCAST_ENCODER id=%s\n",encoder_id);
    obs_data_release(settings);
    settings=obs_data_create();obs_data_set_int(settings,"bitrate",96);
    a=obs_audio_encoder_create("ffmpeg_aac","test audio",settings,0,nullptr);CHECK(a);
    obs_data_release(settings);
    obs_encoder_set_video(v,obs_get_video());obs_encoder_set_audio(a,obs_get_audio());
    settings=obs_data_create();obs_data_set_int(settings,"port",std::atoi(port));
    obs_data_set_bool(settings,"keep_available",recover);
    output=obs_output_create("appbridge_ratcast_output","test output",settings,nullptr);CHECK(output);
    obs_data_release(settings);obs_output_set_video_encoder(output,v);obs_output_set_audio_encoder(output,a,0);
    }
    signal_handler_connect(obs_output_get_signal_handler(output),"stop",on_stop,&stop_code);
    Samples sender_samples;
    audio_convert_info trace_audio{};trace_audio.samples_per_sec=48000;trace_audio.format=AUDIO_FORMAT_FLOAT_PLANAR;trace_audio.speakers=SPEAKERS_STEREO;
    if(!fault){
        obs_add_raw_video_callback(nullptr,video_cb,&sender_samples);
        obs_add_raw_audio_callback(0,&trace_audio,audio_cb,&sender_samples);
    }
    if(!obs_output_active(output))CHECK(obs_output_start(output));
    FILE* flag=std::fopen(ready,"w");CHECK(flag);std::fclose(flag);
    const unsigned w=width(),h=height(),rate=fps(),samples_per_frame=48000/rate;
    std::vector<uint32_t> pixels(size_t(w)*h);std::vector<float> pcm(samples_per_frame*2);
    auto start=std::chrono::steady_clock::now();const auto anchor=os_gettime_ns();
    for(unsigned n=0;n<(hd()?1200u:recover?330u:210u);++n){
        if(fault && !obs_output_active(output))break;
        if(recover)CHECK(obs_output_active(output));
        std::this_thread::sleep_until(start+std::chrono::nanoseconds(n*1000000000ull/rate));
        std::fill(pixels.begin(),pixels.end(),0xffc00020u|((32u+(n%6)*32u)<<8));
        obs_source_frame f{};f.data[0]=reinterpret_cast<uint8_t*>(pixels.data());f.linesize[0]=w*4;f.width=w;f.height=h;f.format=VIDEO_FORMAT_BGRA;f.timestamp=anchor+n*1000000000ull/rate;
        const unsigned id=std::min(8u,n/rate+1),code=appbridge::marker::visual_code(id);
        for(unsigned y=h/18;y<h*5/18;++y)for(unsigned k=0;k<8;++k)
            std::fill_n(pixels.data()+size_t(y)*w+k*(w/8),w/8,(code&(1u<<k))?0xffffffffu:0xff000000u);
        if(n%rate==0&&n/rate<8)printf("RATCAST_MARK_TX %u %llu\n",id,(unsigned long long)f.timestamp);
        obs_source_output_video(source,&f);
        for(unsigned j=0;j<samples_per_frame;++j)pcm[j*2]=pcm[j*2+1]=2.f*appbridge::marker::wave(id,n*samples_per_frame+j);
        obs_source_audio audio{};audio.data[0]=reinterpret_cast<const uint8_t*>(pcm.data());audio.frames=samples_per_frame;audio.format=AUDIO_FORMAT_FLOAT;
        audio.speakers=SPEAKERS_STEREO;audio.samples_per_sec=48000;audio.timestamp=f.timestamp;obs_source_output_audio(source,&audio);
    }
    if(fault){
        CHECK(!obs_output_active(output));
        CHECK(stop_code==OBS_OUTPUT_ERROR);
        CHECK(obs_output_get_last_error(output) && std::strcmp(obs_output_get_last_error(output),"viewer disconnected")==0);
        printf("RATCAST_FAULT_TX code=%d bytes=%llu elapsed_ms=%lld\n",stop_code.load(),(unsigned long long)obs_output_get_total_bytes(output),(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());
        // Reuse the same output after a fault. With no viewer it must wait,
        // not send stale packets or report the prior session's error.
        stop_code=999;
        CHECK(obs_output_start(output));
        std::this_thread::sleep_for(150ms);
        CHECK(obs_output_active(output));
        CHECK(obs_output_get_total_bytes(output)==0);
        obs_output_stop(output);
        for(int j=0;j<200 && obs_output_active(output);++j)std::this_thread::sleep_for(10ms);
        CHECK(!obs_output_active(output));
        CHECK(stop_code==OBS_OUTPUT_SUCCESS);
        CHECK(!obs_output_get_last_error(output) || !*obs_output_get_last_error(output));
        puts("RATCAST_FAULT_TX restart and normal stop passed");
        signal_handler_disconnect(obs_output_get_signal_handler(output),"stop",on_stop,&stop_code);
        obs_output_release(output);obs_encoder_release(v);obs_encoder_release(a);obs_set_output_source(0,nullptr);obs_source_release(source);
        return;
    }
#ifdef APPBRIDGE_RATCAST_PANEL_TEST
    if(panel)panel->findChild<QPushButton*>("ratcast.stop")->click();else
#endif
    obs_output_stop(output);
    obs_remove_raw_audio_callback(0,audio_cb,&sender_samples);
    obs_remove_raw_video_callback(video_cb,&sender_samples);
    print_marks(sender_samples,"RATCAST_MARK_SENDER_MIX");
    for(int j=0;j<200 && obs_output_active(output);++j)std::this_thread::sleep_for(10ms);
    CHECK(!obs_output_active(output));CHECK(stop_code==OBS_OUTPUT_SUCCESS);CHECK(obs_output_get_total_bytes(output)>0);
    CHECK(obs_output_get_frames_dropped(output)==0);
    CHECK(!obs_output_get_last_error(output) || !*obs_output_get_last_error(output));
    printf("RATCAST_TX bytes=%llu queue_drops=%d\n",(unsigned long long)obs_output_get_total_bytes(output),obs_output_get_frames_dropped(output));
    signal_handler_disconnect(obs_output_get_signal_handler(output),"stop",on_stop,&stop_code);
#ifdef APPBRIDGE_RATCAST_PANEL_TEST
    if(panel){
        panel->refresh();
        auto* startButton=panel->findChild<QPushButton*>("ratcast.start");
        auto* stopButton=panel->findChild<QPushButton*>("ratcast.stop");
        auto* status=panel->findChild<QLabel*>("ratcast.status");
        CHECK(startButton->isEnabled()&&!stopButton->isEnabled()&&status->text().contains("Stopped"));
        CHECK(panel->findChild<QLabel*>("ratcast.stats")->text().contains("Dropped packets: 0"));
        startButton->click();CHECK(panel->output()&&obs_output_active(panel->output()));
        CHECK(obs_output_get_total_bytes(panel->output())==0);
        stopButton->click();
        for(int j=0;j<200&&obs_output_active(panel->output());++j)std::this_thread::sleep_for(10ms);
        CHECK(!obs_output_active(panel->output()));panel->refresh();
        CHECK(startButton->isEnabled()&&!stopButton->isEnabled());
        puts("RATCAST_PANEL stopped=1 restart=1 stale_bytes=0");
        panel.reset();
    }else
#endif
    {obs_output_release(output);obs_encoder_release(v);obs_encoder_release(a);}
    obs_set_output_source(0,nullptr);obs_source_release(source);
}
static void receive(const char* port,bool fault,bool second){
    auto* settings=obs_data_create();obs_data_set_bool(settings,"enabled",true);obs_data_set_bool(settings,"low_latency",true);obs_data_set_int(settings,"port",std::atoi(port));
    if(std::getenv("APPBRIDGE_RATCAST_NVDEC"))obs_data_set_bool(settings,"hardware_decode",true);
    auto* source=obs_source_create(std::getenv("APPBRIDGE_RATCAST_GPU")?"appbridge_ratcast_gpu_loopback":"appbridge_ratcast_loopback","receiver",settings,nullptr);CHECK(source);obs_data_release(settings);
    obs_set_output_source(0,source);
    Samples samples;obs_add_raw_video_callback(nullptr,video_cb,&samples);
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT_PLANAR;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_audio_callback(0,&ac,audio_cb,&samples);
    // Keep the receiver connected through the sender's full seven-second run.
    std::this_thread::sleep_for(hd()?22000ms:second?3500ms:(fault?2500ms:7500ms));
    printf("RATCAST_RX changing=%u audible=%u\n",samples.changed.load(),samples.audio.load());
    CHECK(samples.changed>=(fault?20:120) && samples.audio>=(fault?20:150));
    obs_remove_raw_audio_callback(0,audio_cb,&samples);obs_remove_raw_video_callback(video_cb,&samples);
    print_marks(samples,"RATCAST_MARK_RX");
    if(hd()){
        unsigned minimum=60,total=0,audio_minimum=48,audio_total=0;
        for(unsigned i=1;i<=16;++i){
            minimum=std::min(minimum,samples.buckets[i]);total+=samples.buckets[i];
            audio_minimum=std::min(audio_minimum,samples.audio_buckets[i]);audio_total+=samples.audio_buckets[i];
        }
        printf("RATCAST_HD changing=%u audible=%u steady_min=%u steady_total=%u audio_min=%u audio_total=%u steady_seconds=16\n",
               samples.changed.load(),samples.audio.load(),minimum,total,audio_minimum,audio_total);
        // OBS raw audio blocks contain 1024 samples (about 46.875/s).
        CHECK(minimum>=54&&total>=900&&samples.changed>=1000&&samples.audio>=800&&audio_minimum>=44&&audio_total>=720);
    }
    if(second){
        for(unsigned id=1;id<=3;++id)CHECK(samples.v[id].ts==0 && samples.a[id].ts==0);
        unsigned matched=0;
        for(unsigned id=4;id<=8;++id)if(samples.v[id].ts&&samples.a[id].ts)++matched;
        CHECK(matched>=2);
        printf("RATCAST_SECOND matched_fresh_markers=%u\n",matched);
    }
    obs_set_output_source(0,nullptr);obs_source_release(source);
}
int main(int argc,char** argv){
    CHECK(argc==5);
    XInitThreads();
#ifdef APPBRIDGE_RATCAST_PANEL_TEST
    QApplication app(argc,argv);
#endif
    auto* display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&ai));
    obs_video_info vi{};vi.graphics_module="libobs-opengl";vi.fps_num=fps();vi.fps_den=1;vi.base_width=vi.output_width=width();vi.base_height=vi.output_height=height();
    vi.output_format=VIDEO_FORMAT_BGRA;vi.colorspace=VIDEO_CS_709;vi.range=VIDEO_RANGE_FULL;vi.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&vi)==OBS_VIDEO_SUCCESS);init_module(argv[1],".");
    if(!strncmp(argv[2],"send",4))send(argv[3],argv[4],!strcmp(argv[2],"send-fault"),!strcmp(argv[2],"send-recover"));else receive(argv[3],!strcmp(argv[2],"receive-fault")||!strcmp(argv[2],"receive-second"),!strcmp(argv[2],"receive-second"));
    obs_shutdown();XCloseDisplay(display);return 0;
}
