// Isolated libobs receiver; no desktop audio fallback or capture hooks.
#include <obs.h>
#include <atomic>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <algorithm>
#include <array>
#include "appbridge/marker.h"
#include "appbridge/display_audio_trace.h"
#include "appbridge/audio_trace.h"
#include <util/platform.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <chrono>
#include <thread>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL: %s\n",#x); std::exit(1); } } while(0)
#include "gpu_frame_check.hpp"
struct Mark {
    unsigned id=0;
    uint64_t timestamp=0;
};
struct MarkList {
    std::array<Mark,32> items{};
    unsigned count=0;
    bool overflow=false;
    void add(unsigned id,uint64_t ts) {
        if(count==items.size()){overflow=true;return;}
        items[count++]={id,ts};
    }
};
static bool markers=false, gameplay_probe=false;
static std::atomic<bool> marker_video_done{false};
struct Video {
    MarkList marks;
    unsigned current=0;
    unsigned frames=0, nonblack=0, changes=0;
    uint64_t previous=0, first=0, last=0;
};
struct Audio {
    DisplayAudioTrace mix;
    appbridge::ToneProbe gameplay;
    MarkList marks;
    std::array<float,appbridge::marker::window> window{};
    unsigned current=0,count=0;
    uint64_t onset=0;
    unsigned blocks=0, audible=0, invalid=0, reversed=0;
    uint64_t previous=0, first=0, last=0;
};
static void frame(void *data, video_data *v) {
    auto &s=*static_cast<Video *>(data);
    uint64_t hash=1469598103934665603ull; bool visible=false;
    for(unsigned y=10;y<180;y+=10) for(unsigned x=10;x<320;x+=10){
        const auto *p=v->data[0]+y*v->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c){hash=(hash^p[c])*1099511628211ull;visible|=p[c]>24;}
    }
    if(markers){
        // Sample eight code stripes in the 16:9 fixture; the red
        // center strip independently identifies an active marker.
        const auto *center=v->data[0]+90*v->linesize[0]+160*4;
        const bool active=center[2]>200 && center[0]<40 && center[1]<40;
        if(active){
            unsigned code=0;bool valid=true;
            for(unsigned i=0;i<8;++i){
                const auto *p=v->data[0]+45*v->linesize[0]+(35+35*i)*4;
                bool white=p[0]>200&&p[1]>200&&p[2]>200;
                bool black=p[0]<40&&p[1]<40&&p[2]<40;
                valid &= white||black;
                if(white)code|=1u<<i;
            }
            unsigned id=valid?appbridge::marker::visual_id(code):0;
            if(id && id!=s.current){s.marks.add(id,v->timestamp);s.current=id;if(id==8)marker_video_done.store(true);}
        }else if(center[1]>200 && center[0]<40 && center[2]<40) s.current=0;
    }
    ++s.frames;
    if(visible){++s.nonblack;if(s.previous && s.previous!=hash)++s.changes;s.previous=hash;
        if(!s.first)s.first=v->timestamp;
        s.last=v->timestamp;}
}
static void audio(void *data,size_t,audio_data *a) {
    auto &s=*static_cast<Audio *>(data);
    ++s.blocks;
    if (!a->data[0] || !a->frames || !a->timestamp) {++s.invalid;return;}
    if(s.previous && a->timestamp<=s.previous)++s.reversed;
    s.previous=a->timestamp;
    auto *p=reinterpret_cast<const float *>(a->data[0]); float peak=0;
    for(unsigned i=0;i<a->frames*2;++i){
        if(!std::isfinite(p[i])){++s.invalid;return;}
        peak=std::max(peak,std::abs(p[i]));
    }
    const auto observed=os_gettime_ns();
    s.mix.feed(p,a->frames,2,a->timestamp,observed);
    if(gameplay_probe)s.gameplay.feed(p,a->frames,2,48000,a->timestamp,observed);
    if(markers){
        for(unsigned i=0;i<a->frames;++i){
            const float sample=p[i*2];
            const uint64_t ts=a->timestamp+uint64_t(i)*1000000000ull/48000;
            if(!s.onset && std::abs(sample)>.02f){s.onset=ts;s.count=0;}
            if(s.onset && !s.current){
                s.window[s.count++]=sample;
                if(s.count==s.window.size()){
                    unsigned id=appbridge::marker::audio_id(s.window.data());
                    if(id){s.marks.add(id,s.onset);s.current=id;}
                    s.count=0;
                }
            }
        }
        if(peak<.001f){s.current=0;s.onset=0;s.count=0;}
    }
    if(peak>.002f){++s.audible;if(!s.first)s.first=a->timestamp;
        s.last=a->timestamp+uint64_t(a->frames)*1000000000ull/48000;}
}
static void source_trace(void *opaque,obs_source_t*,const audio_data *a,bool muted) {
    if(!muted && a->data[0])static_cast<DisplayAudioTrace*>(opaque)->feed(
        reinterpret_cast<const float*>(a->data[0]),a->frames,1,a->timestamp,os_gettime_ns());
}
static void load(const char *path,const char *resources) {
    obs_module_t *m=nullptr;
    CHECK(obs_open_module(&m,path,resources)==MODULE_SUCCESS);
    CHECK(obs_init_module(m));
}
int main(int argc,char **argv) {
    CHECK(argc==6);
    markers=getenv("APPBRIDGE_DISPLAY_MARKERS")!=nullptr;
    const std::string sink=argv[5];
    CHECK(sink.rfind("appbridge_play_view_",0)==0 && sink.size()>sizeof("appbridge_play_view_")-1);
    CHECK(sink.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==std::string::npos);
    const char *record=getenv("APPBRIDGE_DISPLAY_RECORDING");
    const bool bench=getenv("APPBRIDGE_DISPLAY_BENCHMARK")!=nullptr;
    CHECK(!record || (bench && access(record,F_OK)!=0));
    gameplay_probe=getenv("APPBRIDGE_DISPLAY_GAMEPLAY_PROBE")!=nullptr;
    CHECK(!gameplay_probe || (record && !markers));
    unsigned duration=markers?17:12;
    if(const char *seconds=getenv("APPBRIDGE_DISPLAY_GAMEPLAY_SECONDS")){
        CHECK(gameplay_probe);
        char *end=nullptr;const auto n=strtoul(seconds,&end,10);
        CHECK(end!=seconds && !*end && n>=26 && n<=120);
        duration=unsigned(n);
    }
    XInitThreads();auto *display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",getenv("APPBRIDGE_TEST_MODULE_CONFIG"),nullptr));
    if(const char *fixed=getenv("APPBRIDGE_DISPLAY_FIXED_BUFFER_MS")){
        CHECK(markers && std::string_view(fixed)=="64");
        obs_audio_info2 a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;
        a.fixed_buffering=true;a.max_buffering_ms=64;CHECK(obs_reset_audio2(&a));
    }else{
        obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    }
    obs_audio_info2 actual{};CHECK(obs_get_audio_info2(&actual));
    printf("AUDIO_BUFFER_CONFIG fixed=%u max_ms=%u\n",unsigned(actual.fixed_buffering),actual.max_buffering_ms);
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;
    if(bench){v.output_width=1280;v.output_height=720;v.gpu_conversion=true;}
    v.output_format=bench?VIDEO_FORMAT_NV12:VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    load(argv[1],".");load(argv[3],argv[4]);
#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
    const char *hyper=getenv("APPBRIDGE_TEST_HYPER_MODULE");
    obs_source_t *hyper_filter=nullptr;
    if(hyper){
        const char *data=getenv("APPBRIDGE_TEST_HYPER_DATA");
        const char *shader=getenv("APPBRIDGE_TEST_HYPER_SHADER");
        CHECK(data&&shader&&markers);
        obs_set_ui_task_handler(hyper_queue_ui);
        load(hyper,data);
        auto *config=obs_data_create();
        obs_data_set_string(config,"shader_file",shader);
        hyper_filter=obs_source_create_private("hypershader_filter","Private HyperShader pair",config);
        obs_data_release(config);CHECK(hyper_filter);
    }
    const char *sight=getenv("APPBRIDGE_TEST_SIGHT_MODULE");
    if(sight){
        const char *data=getenv("APPBRIDGE_TEST_SIGHT_DATA");
        CHECK(data && markers);
        load(sight,data);
    }
#endif
    auto *settings=obs_data_create();obs_data_set_string(settings,"serial",argv[2]);
    obs_data_set_bool(settings,"diagnostic_vulkan",true);
    obs_data_set_bool(settings,"diagnostic_native_fence",getenv("APPBRIDGE_DISPLAY_NATIVE_FENCE")!=nullptr);
    obs_data_set_bool(settings,"diagnostic_vulkan_polling",getenv("APPBRIDGE_DISPLAY_VULKAN_POLLING")!=nullptr);
    auto *source=obs_source_create("appbridge_virtual_display","Virtual display test",settings,nullptr);
    obs_data_release(settings);CHECK(source);
    auto *as=obs_data_create();obs_data_set_string(as,"TargetName",sink.c_str());obs_data_set_int(as,"TargetId",0);
    auto *audio_source=obs_source_create("pipewire_audio_output_capture","Private game mix",as,nullptr);
    obs_data_release(as);CHECK(audio_source);
    obs_set_output_source(0,source);obs_set_output_source(1,audio_source);obs_source_set_audio_mixers(audio_source,1);
    Video vs; Audio au;
    DisplayAudioTrace source_blocks;
    au.mix.enabled=source_blocks.enabled=getenv("APPBRIDGE_DISPLAY_AUDIO_TRACE")!=nullptr;
    if(source_blocks.enabled)obs_source_add_audio_capture_callback(audio_source,source_trace,&source_blocks);
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    video_scale_info conversion{};conversion.format=VIDEO_FORMAT_BGRA;conversion.width=320;conversion.height=180;conversion.range=VIDEO_RANGE_FULL;conversion.colorspace=VIDEO_CS_709;
    obs_add_raw_video_callback(bench?&conversion:nullptr,frame,&vs);obs_add_raw_audio_callback(0,&ac,audio,&au);
    obs_output_t *output=nullptr;
    obs_encoder_t *ve=nullptr,*ae=nullptr;
    if(record){
        load("/usr/lib/x86_64-linux-gnu/obs-plugins/obs-ffmpeg.so","/usr/share/obs/obs-plugins/obs-ffmpeg");
        load("/usr/lib/x86_64-linux-gnu/obs-plugins/obs-nvenc.so","/usr/share/obs/obs-plugins/obs-nvenc");
        auto *cfg=obs_data_create();
        obs_data_set_string(cfg,"rate_control","CBR");obs_data_set_int(cfg,"bitrate",4500);
        obs_data_set_int(cfg,"keyint_sec",2);obs_data_set_bool(cfg,"lookahead",false);
        ve=obs_video_encoder_create("obs_nvenc_h264_tex","Benchmark NVENC",cfg,nullptr);
        obs_data_release(cfg);CHECK(ve);
        obs_encoder_set_preferred_video_format(ve,VIDEO_FORMAT_NV12);
        cfg=obs_data_create();obs_data_set_int(cfg,"bitrate",192);
        ae=obs_audio_encoder_create("ffmpeg_aac","Benchmark AAC",cfg,0,nullptr);
        obs_data_release(cfg);CHECK(ae);
        cfg=obs_data_create();obs_data_set_string(cfg,"path",record);
        output=obs_output_create("ffmpeg_muxer","Benchmark recording",cfg,nullptr);
        obs_data_release(cfg);CHECK(output);
        obs_encoder_set_video(ve,obs_get_video());obs_encoder_set_audio(ae,obs_get_audio());
        obs_output_set_video_encoder(output,ve);obs_output_set_audio_encoder(output,ae,0);
        CHECK(obs_output_start(output));fprintf(stderr,"RECORDING_READY obs_nvenc_h264_tex\n");
    }
    const auto end_capture=std::chrono::steady_clock::now()+std::chrono::seconds(duration);
    if(getenv("APPBRIDGE_DISPLAY_GPU_EXCHANGE_TEST"))check_gpu_exchange(source);
#ifdef APPBRIDGE_TEST_FRAMEBRIDGE
    if(const char *fanout=getenv("APPBRIDGE_TEST_GPU_FANOUT"))check_gpu_fanout(source,fanout);
    if(sight||hyper){
        const char *chain=getenv("APPBRIDGE_TEST_GPU_CHAIN");
        CHECK(bool(chain)==bool(sight&&hyper));
        const auto limit=end_capture-std::chrono::seconds(3);
        while(!marker_video_done.load()&&std::chrono::steady_clock::now()<limit){
            if(hyper)hyper_drain_ui();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(marker_video_done.load());
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if(chain){check_full_chain(source,hyper_filter,chain);obs_source_release(hyper_filter);hyper_drain_ui();}
        else if(sight)check_sight_pair(source);
        else {check_hyper_pair(source,hyper_filter);obs_source_release(hyper_filter);hyper_drain_ui();}
    }
#endif
    std::this_thread::sleep_until(end_capture);
    obs_remove_raw_video_callback(frame,&vs);obs_remove_raw_audio_callback(0,audio,&au);
    if(source_blocks.enabled)obs_source_remove_audio_capture_callback(audio_source,source_trace,&source_blocks);
    source_blocks.dump("source");au.mix.dump("mix");
    auto w=obs_source_get_width(source),h=obs_source_get_height(source);
    auto start=std::max(vs.first,au.first), end=std::min(vs.last,au.last);
    auto overlap=(vs.first && au.first && end>start)?(end-start)/1000000:0;
    std::printf("DISPLAY_OBS frames=%u nonblack=%u changes=%u source=%ux%u\n",vs.frames,vs.nonblack,vs.changes,w,h);
    std::printf("DISPLAY_AUDIO blocks=%u audible=%u invalid=%u reversed=%u overlap_ms=%llu\n",
        au.blocks,au.audible,au.invalid,au.reversed,static_cast<unsigned long long>(overlap));
    if(markers){
        for(unsigned i=0;i<vs.marks.count;++i)std::printf("ID_VIDEO %u %llu\n",vs.marks.items[i].id,(unsigned long long)vs.marks.items[i].timestamp);
        for(unsigned i=0;i<au.marks.count;++i)std::printf("ID_AUDIO %u %llu\n",au.marks.items[i].id,(unsigned long long)au.marks.items[i].timestamp);
    }
    if(gameplay_probe){
        for(unsigned i=0;i<au.gameplay.count;++i){
            const auto &e=au.gameplay.events[i];
            printf("AUDIO_ONSET stable_mix %llu %llu %llu\n",(unsigned long long)e.sample_ns,(unsigned long long)e.packet_ns,(unsigned long long)e.observed_ns);
        }
        printf("AUDIO_ONSET_SUMMARY stable_mix %u %u\n",au.gameplay.count,au.gameplay.overflow);
        printf("VIDEO nonblack=%u changes=%u\n",vs.nonblack,vs.changes);
    }
    bool record_ok=true;
    if(output){
        record_ok=obs_output_active(output);
        obs_output_stop(output);
        for(unsigned i=0;i<500 && obs_output_active(output);++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        record_ok=record_ok && !obs_output_active(output) && (!obs_output_get_last_error(output)||!*obs_output_get_last_error(output));
        printf("RECORDING total=%d dropped=%d ok=%d\n",obs_output_get_total_frames(output),obs_output_get_frames_dropped(output),int(record_ok));
        obs_output_release(output);obs_encoder_release(ve);obs_encoder_release(ae);
    }
    if(bench)printf("OBS_BENCH frames=%u lagged=%u skipped=%u\n",obs_get_total_frames(),obs_get_lagged_frames(),video_output_get_skipped_frames(obs_get_video()));
    obs_set_output_source(1,nullptr);obs_set_output_source(0,nullptr);
    obs_source_release(audio_source);obs_source_release(source);obs_shutdown();XCloseDisplay(display);
    return record_ok && w==1280 && h==720 && vs.nonblack>120 && vs.changes>(markers?14:30) && au.audible>=20 && !au.invalid && !au.reversed && overlap>=500 && (!markers || (!vs.marks.overflow && !au.marks.overflow && vs.marks.count==8 && au.marks.count==8))?0:1;
}
