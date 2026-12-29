#include <obs.h>
#include "../adapters/linux-display/gpu_frame_v1.h"
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <ratcast/ratcast.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <string>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL %s\n",#x); std::exit(1); } } while(0)
using namespace std::chrono_literals;
struct Samples {
    std::atomic<unsigned> video{0}, changed{0}, audio{0}, black{0};
    unsigned last = 0;
};
static void video_cb(void* opaque, video_data* frame) {
    auto& s = *static_cast<Samples*>(opaque);
    unsigned hash=0; bool lit=false;
    for(unsigned y=8;y<180;y+=16) for(unsigned x=8;x<320;x+=16) {
        auto* p=frame->data[0]+y*frame->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c){hash=hash*31+p[c];lit|=p[c]>32;}
    }
    if(lit){++s.video;if(s.last && hash!=s.last)++s.changed;s.last=hash;}else ++s.black;
}
static void audio_cb(void* opaque,size_t,audio_data* frame) {
    auto& s=*static_cast<Samples*>(opaque);
    const auto* p=reinterpret_cast<const float*>(frame->data[0]);
    if(p && std::any_of(p,p+frame->frames,[](float x){return std::abs(x)>.02f;}))++s.audio;
}
int main(int argc,char** argv) {
    CHECK(argc==3||argc==4);
    const bool gpu_reconnect=argc==4 && std::string(argv[3])=="gpu-reconnect";
    const bool gpu_test=gpu_reconnect || (argc==4 && std::string(argv[3])=="gpu");
    const bool cancel_test=argc==4 && (std::string(argv[3])=="cancel"||(gpu_test&&!gpu_reconnect));
    const bool gap_test=argc==4 && std::string(argv[3])=="gap";
    const bool reconnect_test=gpu_reconnect || gap_test || (argc==4 && std::string(argv[3])=="reconnect");
    const bool low_latency=argc==4;
    XInitThreads();auto* display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&ai));
    obs_video_info vi{};vi.graphics_module="libobs-opengl";vi.fps_num=gpu_test?60:30;vi.fps_den=1;
    vi.base_width=vi.output_width=320;vi.base_height=vi.output_height=180;
    vi.output_format=VIDEO_FORMAT_BGRA;vi.colorspace=VIDEO_CS_709;vi.range=VIDEO_RANGE_FULL;
    vi.scale_type=OBS_SCALE_BILINEAR;CHECK(obs_reset_video(&vi)==OBS_VIDEO_SUCCESS);
    obs_module_t* module=nullptr;CHECK(obs_open_module(&module,argv[1],".")==MODULE_SUCCESS);CHECK(obs_init_module(module));
    rats_config_t cfg{};cfg.protocol="appbridge-media-test/1";cfg.bind_address="127.0.0.1";cfg.disable_network_monitor=1;
    rats_t node=rats_create(&cfg);CHECK(node);
    ratcast_t tx=nullptr;CHECK(ratcast_attach(node,nullptr,nullptr,&tx)==RATCAST_OK);
    ratcast_stream_t desc{};desc.id=1;desc.codec=RATCAST_CODEC_MPEG_TS;desc.lifetime_us=500000;desc.label="appbridge-test";
    CHECK(ratcast_add_stream(tx,&desc,nullptr)==RATCAST_OK);CHECK(rats_start(node)==RATS_OK);
    auto* settings=obs_data_create();obs_data_set_int(settings,"port",rats_listen_port(node));
    obs_data_set_bool(settings,"low_latency",low_latency);
    obs_data_set_bool(settings,"auto_reconnect",reconnect_test);
    auto* source=obs_source_create(gpu_test?"appbridge_ratcast_gpu_loopback":"appbridge_ratcast_loopback","Ratcast fixture",settings,nullptr);CHECK(source);
    synapse_gpu_frame_provider_v1 provider{sizeof(provider),SYNAPSE_GPU_FRAME_ABI_V1,nullptr,nullptr};
    if(gpu_test){
        calldata_t args{};calldata_set_ptr(&args,"provider",&provider);
        CHECK(proc_handler_call(obs_source_get_proc_handler(source),SYNAPSE_GPU_FRAME_PROC_V1,&args));calldata_free(&args);
        CHECK(provider.context&&provider.visit);
    }
    auto sequence=[&]{
        uint64_t result=0;
        if(gpu_test){
            obs_enter_graphics();
            provider.visit(provider.context,[](void* p,const synapse_gpu_frame_v1* f)->int{
                CHECK(f->width==320&&f->height==180&&f->texture&&f->published_ns);
                *static_cast<uint64_t*>(p)=f->sequence;return 1;
            },&result);
            obs_leave_graphics();
        }
        return result;
    };
    CHECK(!sequence());
    obs_set_output_source(0,source);obs_source_set_audio_mixers(source,1);
    Samples samples;obs_add_raw_video_callback(nullptr,video_cb,&samples);
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT_PLANAR;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_audio_callback(0,&ac,audio_cb,&samples);
    std::this_thread::sleep_for(150ms);
    ratcast_outgoing_stats_t stats{};CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK);CHECK(stats.subscribers==0);
    obs_data_set_bool(settings,"enabled",true);obs_source_update(source,settings);
    for(int i=0;i<500 && !stats.subscribers;++i){std::this_thread::sleep_for(10ms);CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK);}
    CHECK(stats.subscribers==1);
    std::ifstream in(argv[2],std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),{});CHECK(!bytes.empty());
    auto send_fixture=[&](bool partial=false) {
    const size_t limit=partial?(bytes.size()/2/RATCAST_DATA_FRAME_SIZE)*RATCAST_DATA_FRAME_SIZE:bytes.size();
    for(size_t pos=0;pos<limit;pos+=RATCAST_DATA_FRAME_SIZE){
        ratcast_frame_t f{};f.stream=1;f.number=pos/RATCAST_DATA_FRAME_SIZE;f.capture_time_us=ratcast_now_us();
        f.keyframe=1;f.data=bytes.data()+pos;f.size=std::min<size_t>(RATCAST_DATA_FRAME_SIZE,limit-pos);
        CHECK(ratcast_send_frame(tx,&f)==RATCAST_OK);
        std::this_thread::sleep_for(4ms);
    }
    };
    send_fixture(reconnect_test);
    if(reconnect_test){
        // Destroy the sender without an explicit stream withdrawal while
        // playback is active. Recreate a different node on the same port.
        for(int i=0;i<200 && samples.changed<5;++i)std::this_thread::sleep_for(10ms);
        CHECK(samples.changed>=5 && samples.changed<45);
        const auto before_sequence=sequence();
        if(gpu_reconnect)CHECK(before_sequence>0);
        const auto port=rats_listen_port(node);
        const auto black_before=samples.black.load();
        if(gap_test){
            // Omit one numbered media chunk, then deliver subsequent chunks
            // using the ordinary loopback transport (not IP packet injection).
            const size_t skipped=(bytes.size()/2/RATCAST_DATA_FRAME_SIZE);
            for(size_t index=skipped+1;index<skipped+9;++index){
                const size_t pos=index*RATCAST_DATA_FRAME_SIZE;
                CHECK(pos<bytes.size());
                ratcast_frame_t f{};f.stream=1;f.number=index;f.capture_time_us=ratcast_now_us();
                f.keyframe=1;f.data=bytes.data()+pos;
                f.size=std::min<size_t>(RATCAST_DATA_FRAME_SIZE,bytes.size()-pos);
                CHECK(ratcast_send_frame(tx,&f)==RATCAST_OK);
                std::this_thread::sleep_for(4ms);
            }
            for(int i=0;i<500 && samples.black<=black_before+3;++i)std::this_thread::sleep_for(10ms);
            CHECK(samples.black>black_before+3);
            printf("RATCAST_GAP omitted=%zu picture_cleared=1\n",skipped);
        }
        rats_destroy(node);node=nullptr;tx=nullptr;
        for(int i=0;i<600 && samples.black<=black_before+3;++i)
            std::this_thread::sleep_for(10ms);
        CHECK(samples.black>black_before+3);
        if(gpu_reconnect)CHECK(!sequence());
        std::this_thread::sleep_for(500ms);
        if(gpu_reconnect){
            const auto settled_video=samples.changed.load(),settled_audio=samples.audio.load();
            std::this_thread::sleep_for(250ms);
            CHECK(!sequence()&&samples.changed==settled_video&&samples.audio==settled_audio);
        }
        const auto changed_before=samples.changed.load(),audio_before=samples.audio.load();
        cfg.listen_port=port;
        node=rats_create(&cfg);CHECK(node);
        CHECK(ratcast_attach(node,nullptr,nullptr,&tx)==RATCAST_OK);
        CHECK(ratcast_add_stream(tx,&desc,nullptr)==RATCAST_OK);
        CHECK(rats_start(node)==RATS_OK && rats_listen_port(node)==port);
        // Deliberately no source update: the receiver must redial itself.
        const auto before=std::chrono::steady_clock::now();
        for(int i=0;i<800;++i){
            CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK);
            if(stats.subscribers==1)break;
            std::this_thread::sleep_for(10ms);
        }
        CHECK(stats.subscribers==1);
        const auto reconnect_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-before).count();
        send_fixture();
        std::this_thread::sleep_for(150ms);ratcast_remove_stream(tx,1);
        uint64_t max_sequence=sequence();
        for(int i=0;i<500 && (samples.changed<changed_before+80 || samples.audio<audio_before+125);++i){
            max_sequence=std::max(max_sequence,sequence());
            std::this_thread::sleep_for(10ms);
        }
        max_sequence=std::max(max_sequence,sequence());
        CHECK(samples.changed>=changed_before+80 && samples.audio>=audio_before+125);
        if(gpu_reconnect){
            CHECK(max_sequence>=before_sequence+80);
            printf("RATCAST_GPU_RECONNECT before=%llu recovered=%llu outage_cleared=1 settled_audio_quiet=1\n",
                   (unsigned long long)before_sequence,(unsigned long long)max_sequence);
        }
        std::printf("RATCAST_RECONNECT subscribed_ms=%lld changing=%u audible=%u\n",
            (long long)reconnect_ms,samples.changed.load()-changed_before,samples.audio.load()-audio_before);
        // Disable during a fresh connection attempt/backoff.
        std::this_thread::sleep_for(500ms);
        rats_destroy(node);node=nullptr;tx=nullptr;
        const auto disable_before=std::chrono::steady_clock::now();
        obs_data_set_bool(settings,"enabled",false);obs_source_update(source,settings);
        const auto disable_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-disable_before).count();
        CHECK(disable_ms<500);
        node=rats_create(&cfg);CHECK(node);
        CHECK(ratcast_attach(node,nullptr,nullptr,&tx)==RATCAST_OK);
        CHECK(ratcast_add_stream(tx,&desc,nullptr)==RATCAST_OK);
        CHECK(rats_start(node)==RATS_OK && rats_listen_port(node)==port);
        std::this_thread::sleep_for(750ms);
        CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK && stats.subscribers==0);
        if(gpu_reconnect)CHECK(!sequence());
        printf("RATCAST_RECONNECT disable_ms=%lld no_redial_after_disable=1\n",(long long)disable_ms);
        rats_destroy(node);
        obs_remove_raw_audio_callback(0,audio_cb,&samples);obs_remove_raw_video_callback(video_cb,&samples);
        obs_set_output_source(0,nullptr);obs_source_release(source);obs_data_release(settings);
        obs_shutdown();XCloseDisplay(display);return 0;
    }else if(cancel_test){
        // The burst is still playing when the decoder's bounded queue fills.
        for(int i=0;i<200 && samples.changed<5;++i)std::this_thread::sleep_for(10ms);
        CHECK(samples.changed>=5 && samples.changed<75);
        const auto before_sequence=sequence();if(gpu_test)CHECK(before_sequence>0);
        const auto black_before=samples.black.load();
        const auto before=std::chrono::steady_clock::now();
        obs_data_set_bool(settings,"enabled",false);obs_source_update(source,settings);
        const auto elapsed=std::chrono::steady_clock::now()-before;
        CHECK(elapsed<500ms);
        for(int i=0;i<50 && samples.black<=black_before+2;++i)std::this_thread::sleep_for(10ms);
        CHECK(samples.black>black_before+2);
        const auto cleared_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-before).count();
        if(gpu_test){CHECK(!sequence());CHECK(cleared_ms<500);}
        const auto changed_before=samples.changed.load();
        // OBS may still mix its already-buffered audio. After settling,
        // neither stream may emit any more old-session content.
        std::this_thread::sleep_for(250ms);
        const auto settled_audio=samples.audio.load();
        std::this_thread::sleep_for(250ms);
        CHECK(samples.changed==changed_before && samples.audio==settled_audio);
        printf("RATCAST_CANCEL active_disable_ms=%lld no_stale_video=1 settled_audio_quiet=1\n",(long long)std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
        ratcast_remove_stream(tx,1);
        CHECK(ratcast_add_stream(tx,&desc,nullptr)==RATCAST_OK);
        for(int i=0;i<200;++i){
            CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK);
            if(!stats.subscribers)break;
            std::this_thread::sleep_for(10ms);
        }
        CHECK(!stats.subscribers);
        const auto audio_before=samples.audio.load();
        obs_data_set_bool(settings,"enabled",true);obs_source_update(source,settings);
        for(int i=0;i<500;++i){
            CHECK(ratcast_outgoing_stats(tx,1,&stats)==RATCAST_OK);
            if(stats.subscribers==1)break;
            std::this_thread::sleep_for(10ms);
        }
        CHECK(stats.subscribers==1);
        send_fixture();
        std::this_thread::sleep_for(150ms);ratcast_remove_stream(tx,1);
        for(int i=0;i<500 && (samples.changed<changed_before+80 || samples.audio<audio_before+125);++i)std::this_thread::sleep_for(10ms);
        CHECK(samples.changed>=changed_before+80 && samples.audio>=audio_before+125);
        std::this_thread::sleep_for(400ms);
        printf("RATCAST_CANCEL restarted changing=%u audible=%u\n",samples.changed.load()-changed_before,samples.audio.load()-audio_before);
        if(gpu_test){
            const auto after_sequence=sequence();
            CHECK(after_sequence>before_sequence);
            printf("RATCAST_GPU_VISITOR before=%llu after=%llu cleared_ms=%lld\n",(unsigned long long)before_sequence,(unsigned long long)after_sequence,(long long)cleared_ms);
        }
    }else{
        std::this_thread::sleep_for(150ms);ratcast_remove_stream(tx,1);
    }
    for(int i=0;i<400 && (samples.changed<80 || samples.audio<125);++i)std::this_thread::sleep_for(10ms);
    std::printf("RATCAST_OBS visible=%u changing=%u audible=%u\n",samples.video.load(),samples.changed.load(),samples.audio.load());
    CHECK(samples.changed>=80 && samples.audio>=125);
    if(low_latency)std::this_thread::sleep_for(500ms); // let the publisher drain at EOF
    const auto black_before=samples.black.load();
    obs_data_set_bool(settings,"enabled",false);obs_source_update(source,settings);
    for(int i=0;i<50 && samples.black<=black_before+2;++i)std::this_thread::sleep_for(10ms);
    CHECK(samples.black>black_before+2);
    // Re-enable without a stream, then disable while the demux read is waiting.
    obs_data_set_bool(settings,"enabled",true);obs_source_update(source,settings);
    std::this_thread::sleep_for(150ms);
    auto before=std::chrono::steady_clock::now();
    obs_data_set_bool(settings,"enabled",false);obs_source_update(source,settings);
    const auto elapsed=std::chrono::steady_clock::now()-before;
    CHECK(elapsed<500ms);
    std::printf("RATCAST_OBS idle disable=%lld ms; black output restored\n",
        (long long)std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    obs_remove_raw_audio_callback(0,audio_cb,&samples);obs_remove_raw_video_callback(video_cb,&samples);
    obs_set_output_source(0,nullptr);obs_source_release(source);obs_data_release(settings);
    rats_destroy(node);obs_shutdown();XCloseDisplay(display);return 0;
}
