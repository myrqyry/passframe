#include <obs.h>
#include <graphics/vec2.h>
#include <unistd.h>
#include <util/platform.h>
#include <util/base.h>
#include <mutex>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <string>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "appbridge/marker.h"
#include "appbridge/audio_trace.h"
#include "appbridge/visual_probe.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL: %s\n",#x); std::exit(1); } } while(0)
struct Samples {
    bool visual_trace=false;
    unsigned visual_last=0;
    std::vector<std::array<uint64_t,3>> visual_events;
    bool encoded=false, gameplay_effect=false, effect_before=false, audio_trace=false;
    appbridge::ToneProbe mix_trace,source_trace;
    struct WaveBlock {uint64_t timestamp;uint32_t frames;};
    std::vector<WaveBlock> wave_blocks;
    std::vector<float> waveform;
    bool record_wave=false,wave_overflow=false;
    std::vector<uint64_t> effect_onsets;
    std::vector<std::pair<unsigned,uint64_t>> video_ids,audio_ids;
    unsigned video_current=0;
    std::array<float,appbridge::marker::window> audio_window{};
    unsigned audio_count=0, audio_current=0;
    uint64_t audio_onset=0;

    std::atomic<unsigned> red{0},green{0},tone{0},quiet{0},nonblack{0},changes{0};
    std::vector<uint64_t> video_rises, audio_rises;
    bool red_before=false, green_seen=false, tone_before=false, quiet_seen=false;
    uint64_t last_hash=0;
};
static void video_cb(void *opaque, video_data *v) {
    auto &s=*static_cast<Samples*>(opaque);
    if(s.visual_trace){
        std::array<appbridge::Cell,16> cells{};
        for(unsigned i=0;i<16;++i){
            unsigned x=unsigned(320*(.035+.03*i)),y=unsigned(240*.0575);
            auto *q=v->data[0]+y*v->linesize[0]+x*4;
            cells[i]=appbridge::visual_color(q[2],q[1],q[0]);
        }
        unsigned id=appbridge::decode_visual(cells);
        if(id && id!=s.visual_last && s.visual_events.size()<256)
            s.visual_events.push_back({id,v->timestamp,os_gettime_ns()});
        s.visual_last=id;
    }
    auto *p=v->data[0]+120*v->linesize[0]+160*4;
    bool red=p[2]>220 && p[1]<30 && p[0]<30;
    bool green=p[1]>220 && p[2]<30 && p[0]<30;
    if(red) {++s.red; if(s.green_seen && !s.red_before) s.video_rises.push_back(v->timestamp);}
    if(green) {++s.green; s.green_seen=true;}
    if(red || green) s.red_before=red;
    if(s.encoded){
        unsigned id=0;
        if(red){
            unsigned code=0;bool valid=true;
            for(unsigned i=0;i<8;++i){
                auto *q=v->data[0]+50*v->linesize[0]+(35+i*35)*4;
                bool white=q[0]>220 && q[1]>220 && q[2]>220;
                bool black=q[0]<30 && q[1]<30 && q[2]<30;
                valid &= white||black;
                if(white)code|=1u<<i;
            }
            if(valid)id=appbridge::marker::visual_id(code);
        }
        if(id && id!=s.video_current)s.video_ids.emplace_back(id,v->timestamp);
        if(id || green)s.video_current=id;
    }
    uint64_t hash=1469598103934665603ull; bool nonblack=false;
    for(unsigned y=20;y<240;y+=20) for(unsigned x=20;x<320;x+=20) {
        const auto *q=v->data[0]+y*v->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c) {hash=(hash^q[c])*1099511628211ull; nonblack|=q[c]>16;}
    }
    if(nonblack) {++s.nonblack; if(s.last_hash && s.last_hash!=hash) ++s.changes; s.last_hash=hash;}
}
static void audio_cb(void *opaque,size_t,audio_data *a) {
    auto &s=*static_cast<Samples*>(opaque);
    const float *p=reinterpret_cast<const float*>(a->data[0]);
    float peak=0;
    unsigned onset=a->frames;
    for(unsigned i=0;i<a->frames*2;++i) {
        float amplitude=std::abs(p[i]);peak=std::max(peak,amplitude);
        if(amplitude>.02f) onset=std::min(onset,i/2);
    }
    if(s.record_wave){
        if(s.wave_blocks.size()<s.wave_blocks.capacity() && a->frames<=s.waveform.capacity()-s.waveform.size()){
            s.wave_blocks.push_back({a->timestamp,a->frames});
            for(unsigned i=0;i<a->frames;++i)s.waveform.push_back(p[i*2]);
        }else s.wave_overflow=true;
    }
    if(s.audio_trace)s.mix_trace.feed(p,a->frames,2,48000,a->timestamp,os_gettime_ns());
    if(s.gameplay_effect && a->frames>=480){
        double e=0, z1=0,z2=0;
        const double c=2*std::cos(2*appbridge::marker::pi*1700/48000);
        for(unsigned i=0;i<a->frames;++i){
            double x=p[2*i], z=x+c*z1-z2;z2=z1;z1=z;e+=x*x;
        }
        double power=z1*z1+z2*z2-c*z1*z2;
        bool hit=e>1e-7 && power>.12*a->frames*e;
        if(hit && !s.effect_before && s.effect_onsets.size()<256)s.effect_onsets.push_back(a->timestamp);
        s.effect_before=hit;
    }
    if(s.encoded){
        // Accumulate a bounded window starting at threshold crossing. Decode the
        // first reliable ID but keep its original onset, not decode-completion time.
        for(unsigned i=0;i<a->frames;++i){
            float sample=p[2*i];
            uint64_t ts=a->timestamp+uint64_t(i)*1000000000ull/48000;
            if(!s.audio_onset && std::abs(sample)>.02f){s.audio_onset=ts;s.audio_count=0;}
            if(s.audio_onset && !s.audio_current){
                s.audio_window[s.audio_count++]=sample;
                if(s.audio_count==s.audio_window.size()){
                    unsigned id=appbridge::marker::audio_id(s.audio_window.data());
                    if(id){s.audio_ids.emplace_back(id,s.audio_onset);s.audio_current=id;}
                    s.audio_count=0;
                }
            }
        }
        if(peak<.001f){s.audio_onset=0;s.audio_count=0;s.audio_current=0;}
    }
    if(peak>.02f) {
        ++s.tone;
        if(s.quiet_seen && !s.tone_before) s.audio_rises.push_back(a->timestamp+uint64_t(onset)*1000000000ull/48000);
        s.tone_before=true;
    } else if(peak<.001f) {++s.quiet;s.quiet_seen=true;s.tone_before=false;}
}
static void source_trace_cb(void *opaque,obs_source_t*,const audio_data *a,bool muted){
    auto &s=*static_cast<Samples*>(opaque);
    if(!muted && a->data[0])s.source_trace.feed(reinterpret_cast<const float*>(a->data[0]),a->frames,1,48000,a->timestamp,os_gettime_ns());
}
// Diagnostic pre-placement OBS source callback (resampled planar samples).
// Preserve timestamp, observation and exact zero counts; no allocation or
// logging on the media callback. This is not a PipeWire hardware clock.
struct MixedSourceTrace {
    struct Block {uint64_t ts,observed;unsigned frames,zeros;};
    std::vector<Block> blocks;
    unsigned overflow=0;
    static void callback(void *opaque,obs_source_t*,const audio_data *a,bool muted){
        auto &s=*static_cast<MixedSourceTrace*>(opaque);
        if(muted || !a->data[0] || !a->frames)return;
        if(s.blocks.size()==s.blocks.capacity()){++s.overflow;return;}
        auto observed=os_gettime_ns();
        const auto *p=reinterpret_cast<const float*>(a->data[0]);
        unsigned zeros=0;for(unsigned i=0;i<a->frames;++i)zeros+=p[i]==0;
        s.blocks.push_back({a->timestamp,observed,a->frames,zeros});
    }
    void dump() const {
        for(auto b:blocks)printf("MIX_SOURCE_BLOCK %llu %llu %u %u\n",(unsigned long long)b.ts,(unsigned long long)b.observed,b.frames,b.zeros);
        printf("MIX_SOURCE_SUMMARY %zu %u\n",blocks.size(),overflow);
    }
};
static void dump_trace(const char *name,const appbridge::ToneProbe &p){
    for(unsigned i=0;i<p.count;++i){const auto &e=p.events[i];
        printf("AUDIO_ONSET %s %llu %llu %llu\n",name,(unsigned long long)e.sample_ns,(unsigned long long)e.packet_ns,(unsigned long long)e.observed_ns);}
    printf("AUDIO_ONSET_SUMMARY %s %u %u\n",name,p.count,p.overflow);
}
#include "aligned_probe.hpp"
static void load(const std::string &prefix,const std::string &name) {
    obs_module_t *m=nullptr;
    CHECK(obs_open_module(&m,(prefix+"/lib/obs-plugins/"+name+".so").c_str(),(prefix+"/share/obs/obs-plugins/"+name).c_str())==MODULE_SUCCESS);
    CHECK(obs_init_module(m));
}
// Trace native OBS log events only in the standalone diagnostic receiver.
// Preserve the original handler and its va_list; no changes to OBS buffering.
struct BufferLog {
    struct Event {uint64_t ns; unsigned total; bool fixed;};
    std::array<Event,128> events{};
    unsigned count=0,overflow=0;
    std::mutex mutex;
    log_handler_t previous=nullptr;
    void *param=nullptr;
    static void hook(int level,const char *fmt,va_list args,void *opaque){
        auto &self=*static_cast<BufferLog*>(opaque);
        if(strstr(fmt,"audio buffering")){
            va_list copy;va_copy(copy,args);char line[512];
            vsnprintf(line,sizeof(line),fmt,copy);va_end(copy);
            unsigned add=0,total=0;bool fixed=false;
            if(sscanf(line,"adding %u milliseconds of audio buffering, total audio buffering is now %u milliseconds",&add,&total)==2 ||
               (fixed=sscanf(line,"Enabling fixed audio buffering, total audio buffering is now %u milliseconds",&total)==1)){
                std::lock_guard<std::mutex> lock(self.mutex);
                if(self.count<self.events.size())self.events[self.count++]={os_gettime_ns(),total,fixed};
                else ++self.overflow;
            }
        }
        if(self.previous)self.previous(level,fmt,args,self.param);
    }
    void start(){base_get_log_handler(&previous,&param);base_set_log_handler(hook,this);}
    void finish(){
        base_set_log_handler(previous,param);
        for(unsigned i=0;i<count;++i)printf("OBS_BUFFER_EVENT %llu %s %u\n",
            (unsigned long long)events[i].ns,events[i].fixed?"fixed":"dynamic",events[i].total);
        printf("OBS_BUFFER_SUMMARY %u %u\n",count,overflow);
    }
};
int main(int argc,char **argv) {
    bool video_only=argc==4 && !strcmp(argv[2],"--video-only");
    bool cooperative=argc==5 && !strcmp(argv[2],"--cooperative");
    bool sink=argc==5 && !strcmp(argv[2],"--sink");
    bool app=sink || cooperative || (argc==5 && !strcmp(argv[2],"--application"));
    CHECK(video_only || app || argc==2 || (argc==3 && (!strcmp(argv[2],"--vulkan") || !strcmp(argv[2],"--direct"))));
    bool vulkan=video_only || (argc==3 && !strcmp(argv[2],"--vulkan"));
    bool direct=cooperative || (argc==3 && !strcmp(argv[2],"--direct"));
    XInitThreads();
    auto *display=XOpenDisplay(nullptr); CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
    obs_set_nix_platform_display(display);
    BufferLog buffer_log;
    const bool trace_buffer=(cooperative && getenv("APPBRIDGE_TEST_AUDIO_TRACE") && std::string_view(getenv("APPBRIDGE_TEST_AUDIO_TRACE"))=="1") || getenv("APPBRIDGE_TEST_MIXED_SOURCE_TRACE");
    if(trace_buffer)buffer_log.start();
    CHECK(obs_startup("en-US",nullptr,nullptr));
    if(const char *fixed=getenv("APPBRIDGE_TEST_FIXED_BUFFER_MS")){
        CHECK(cooperative && getenv("APPBRIDGE_TEST_AUDIO_TRACE") && std::string_view(getenv("APPBRIDGE_TEST_AUDIO_TRACE"))=="1");
        CHECK(std::string_view(fixed)=="64");
        obs_audio_info2 ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;
        ai.fixed_buffering=true;ai.max_buffering_ms=64;
        CHECK(obs_reset_audio2(&ai));
        obs_audio_info2 actual{};CHECK(obs_get_audio_info2(&actual));
        CHECK(actual.fixed_buffering && actual.max_buffering_ms>=64 && actual.max_buffering_ms<=86);
        printf("AUDIO_BUFFER_CONFIG fixed=%u max_ms=%u\n",unsigned(actual.fixed_buffering),actual.max_buffering_ms);
    }else{
        obs_audio_info ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&ai));
    }
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=v.output_width=320;v.base_height=v.output_height=240;
    const bool visual_trace=cooperative && getenv("APPBRIDGE_TEST_VISUAL_TRACE") && std::string_view(getenv("APPBRIDGE_TEST_VISUAL_TRACE"))=="1";
    if(visual_trace){v.base_width=1366;v.base_height=768;}
    const bool hd_recording=getenv("APPBRIDGE_TEST_RECORDING_720P")!=nullptr;
    if(hd_recording){
        CHECK(sink && !direct && getenv("APPBRIDGE_TEST_RECORDING") && !visual_trace && !getenv("APPBRIDGE_ENCODED_MARKERS"));
        v.base_width=v.output_width=1280;v.base_height=v.output_height=720;
    }
    const char *record_encoder=getenv("APPBRIDGE_TEST_RECORDING_ENCODER");
    const bool nvenc_recording=record_encoder && !strcmp(record_encoder,"nvenc");
    CHECK(!nvenc_recording || (sink && getenv("APPBRIDGE_TEST_RECORDING")));
    v.output_format=nvenc_recording?VIDEO_FORMAT_NV12:VIDEO_FORMAT_BGRA;v.gpu_conversion=nvenc_recording;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    load(argv[1],"linux-vkcapture");
    if(direct) {
        obs_module_t *m=nullptr;
        CHECK(obs_open_module(&m,"./build/appbridge-pcm.so",".")==MODULE_SUCCESS);
        CHECK(obs_init_module(m));
    } else if(const char *module=getenv("APPBRIDGE_TEST_PW_MODULE")){
        CHECK(sink && *module && getenv("APPBRIDGE_PW_CLOCK_TRACE"));
        obs_module_t *m=nullptr;
        CHECK(obs_open_module(&m,module,(std::string(argv[1])+"/share/obs/obs-plugins/linux-pipewire-audio").c_str())==MODULE_SUCCESS);
        CHECK(obs_init_module(m));
    } else load(argv[1],"linux-pipewire-audio");
    auto *vs=obs_data_create();obs_data_set_string(vs,"window",(app||video_only)?argv[3]:(vulkan?"vkcube":"appbridge-fixture"));obs_data_set_bool(vs,"show_cursor",false);
    auto *video=obs_source_create("vkcapture-source","fixture video",vs,nullptr);obs_data_release(vs);CHECK(video);
    auto *as=obs_data_create();obs_data_set_string(as,"TargetName",app?argv[4]:"appbridge-fixture");
    if(sink) obs_data_set_int(as,"TargetId",0);
    if(direct) obs_data_set_string(as,"bus",cooperative?"music":getenv("APPBRIDGE_PCM_BUS"));
    auto *audio=obs_source_create(direct?"appbridge_pcm":sink?"pipewire_audio_output_capture":"pipewire_audio_application_capture","fixture audio",as,nullptr);obs_data_release(as);CHECK(audio);
    if(const char *offset=getenv("APPBRIDGE_TEST_OFFSET_MS")){
        CHECK(direct && !app && getenv("APPBRIDGE_ALIGNED_PROBE") && getenv("APPBRIDGE_ENCODED_MARKERS"));
        char *end=nullptr;long ms=strtol(offset,&end,10);
        CHECK(end!=offset && !*end && ms>=0 && ms<=250);
        obs_source_set_sync_offset(audio,int64_t(ms)*1000000);
        CHECK(obs_source_get_sync_offset(audio)==int64_t(ms)*1000000);
        printf("FIXTURE_OFFSET_MS %ld\n",ms);
    }
    obs_scene_t *record_scene=nullptr;
    if(hd_recording){
        record_scene=obs_scene_create_private("recording canvas");CHECK(record_scene);
        auto *item=obs_scene_add(record_scene,video);CHECK(item);
        vec2 bounds;vec2_set(&bounds,1280,720);
        obs_sceneitem_set_alignment(item,OBS_ALIGN_TOP|OBS_ALIGN_LEFT);
        obs_sceneitem_set_bounds_alignment(item,OBS_ALIGN_CENTER);
        obs_sceneitem_set_bounds_type(item,OBS_BOUNDS_SCALE_INNER);
        obs_sceneitem_set_bounds(item,&bounds);
        obs_set_output_source(0,obs_scene_get_source(record_scene));
    }else obs_set_output_source(0,video);
    obs_set_output_source(1,audio);obs_source_set_audio_mixers(audio,1);
    obs_source_t *effects=nullptr;
    Samples samples, effect_samples;
    samples.visual_trace=visual_trace;
    const bool stable_replay_trace=app && !cooperative && getenv("APPBRIDGE_TEST_STABLE_REPLAY") && std::string_view(getenv("APPBRIDGE_TEST_STABLE_REPLAY"))=="1";
    samples.audio_trace=stable_replay_trace;
    MixedSourceTrace mixed_source;
    bool trace_mixed=getenv("APPBRIDGE_TEST_MIXED_SOURCE_TRACE")!=nullptr;
    if(trace_mixed){
        CHECK(sink && !direct);
        mixed_source.blocks.reserve(100000);
        obs_source_add_audio_capture_callback(audio,MixedSourceTrace::callback,&mixed_source);
    }
    const char *wave_path=getenv("APPBRIDGE_TEST_STABLE_WAVEFORM");
    if(wave_path){
        CHECK(stable_replay_trace && *wave_path);
        samples.record_wave=true;
        samples.wave_blocks.reserve(12000);
        samples.waveform.reserve(48000*121);
    }
    samples.encoded=getenv("APPBRIDGE_ENCODED_MARKERS")!=nullptr;
    effect_samples.gameplay_effect=cooperative && getenv("APPBRIDGE_GAMEPLAY_TRACE")!=nullptr;
    effect_samples.audio_trace=effect_samples.gameplay_effect && getenv("APPBRIDGE_TEST_AUDIO_TRACE") && std::string_view(getenv("APPBRIDGE_TEST_AUDIO_TRACE"))=="1";
    if(cooperative) {
        auto *es=obs_data_create();obs_data_set_string(es,"bus","effects");
        effects=obs_source_create("appbridge_pcm","effects",es,nullptr);obs_data_release(es);CHECK(effects);
        obs_set_output_source(2,effects);obs_source_set_audio_mixers(effects,2);
        if(effect_samples.audio_trace)obs_source_add_audio_capture_callback(effects,source_trace_cb,&effect_samples);
    }
    video_scale_info diagnostic_scale{};
    diagnostic_scale.format=VIDEO_FORMAT_BGRA;diagnostic_scale.width=320;diagnostic_scale.height=240;
    diagnostic_scale.range=VIDEO_RANGE_FULL;diagnostic_scale.colorspace=VIDEO_CS_709;
    obs_add_raw_video_callback((hd_recording || nvenc_recording)?&diagnostic_scale:nullptr,video_cb,&samples);
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_audio_callback(0,&ac,audio_cb,&samples);
    if(cooperative) obs_add_raw_audio_callback(1,&ac,audio_cb,&effect_samples);
    obs_output_t *probe=nullptr;
    obs_encoder_t *pv=nullptr,*pa=nullptr;
    if(getenv("APPBRIDGE_ALIGNED_PROBE")){
        CHECK(samples.encoded && direct && !app);
        register_probes();
        probe=obs_output_create("appbridge_diag_output","diagnostic output",nullptr,nullptr);
        pv=obs_video_encoder_create("appbridge_diag_video","diagnostic video",nullptr,nullptr);
        pa=obs_audio_encoder_create("appbridge_diag_audio","diagnostic audio",nullptr,0,nullptr);
        CHECK(probe && pv && pa);
        obs_encoder_set_video(pv,obs_get_video());obs_encoder_set_audio(pa,obs_get_audio());
        obs_output_set_video_encoder(probe,pv);obs_output_set_audio_encoder(probe,pa,0);
        CHECK(obs_output_start(probe));
    }
    obs_output_t *recording=nullptr;
    obs_encoder_t *rv=nullptr,*ra=nullptr;
    if(const char *path=getenv("APPBRIDGE_TEST_RECORDING")){
        CHECK(!direct && !video_only && sink && !probe);
        CHECK(access(path,F_OK)!=0);
        // Native installed OBS encoders and muxer, not the diagnostic metadata encoders.
        for(auto name:{"obs-x264","obs-ffmpeg"}){
            obs_module_t *m=nullptr;
            CHECK(obs_open_module(&m,(std::string("/usr/lib/x86_64-linux-gnu/obs-plugins/")+name+".so").c_str(),
                (std::string("/usr/share/obs/obs-plugins/")+name).c_str())==MODULE_SUCCESS);
            CHECK(obs_init_module(m));
        }
        const char *choice=getenv("APPBRIDGE_TEST_RECORDING_ENCODER");
        const bool hw=choice && !strcmp(choice,"nvenc");
        CHECK(!choice || hw || !strcmp(choice,"x264"));
        const char *encoder="obs_x264";
        if(hw){
            // Explicit diagnostic hardware request; never silently substitute
            // software encoding if the installed driver/module cannot start.
            obs_module_t *m=nullptr;
            CHECK(obs_open_module(&m,"/usr/lib/x86_64-linux-gnu/obs-plugins/obs-nvenc.so",
                "/usr/share/obs/obs-plugins/obs-nvenc")==MODULE_SUCCESS);
            CHECK(obs_init_module(m));
            bool found=false;
            for(size_t i=0;;++i){
                const char *id=nullptr;if(!obs_enum_encoder_types(i,&id))break;
                if(!strcmp(id,"obs_nvenc_h264_tex"))found=true;
            }
            CHECK(found);
            encoder="obs_nvenc_h264_tex";
        }
        auto *settings=obs_data_create();
        if(hw){
            obs_data_set_string(settings,"rate_control","CBR");
            obs_data_set_int(settings,"bitrate",hd_recording?4500:1500);
            obs_data_set_int(settings,"keyint_sec",2);
            obs_data_set_bool(settings,"lookahead",false);
        }else{
            obs_data_set_string(settings,"preset","veryfast");
            obs_data_set_string(settings,"rate_control",hd_recording?"CBR":"CRF");
            if(hd_recording){obs_data_set_int(settings,"bitrate",4500);obs_data_set_int(settings,"keyint_sec",2);}
            obs_data_set_int(settings,"crf",18);
        }
        rv=obs_video_encoder_create(encoder,"recording video",settings,nullptr);
        CHECK(rv);
        if(hw)obs_encoder_set_preferred_video_format(rv,VIDEO_FORMAT_NV12);
        fprintf(stderr,"RECORDING_ENCODER %s\n",encoder);
        obs_data_release(settings);
        settings=obs_data_create();obs_data_set_int(settings,"bitrate",192);
        ra=obs_audio_encoder_create("ffmpeg_aac","recording audio",settings,0,nullptr);
        obs_data_release(settings);
        settings=obs_data_create();obs_data_set_string(settings,"path",path);
        recording=obs_output_create("ffmpeg_muxer","recording",settings,nullptr);
        obs_data_release(settings);CHECK(rv && ra && recording);
        obs_encoder_set_video(rv,obs_get_video());obs_encoder_set_audio(ra,obs_get_audio());
        obs_output_set_video_encoder(recording,rv);obs_output_set_audio_encoder(recording,ra,0);
        CHECK(obs_output_start(recording));
        fprintf(stderr,"RECORDING_READY\n");
    }
    int seconds=cooperative?35:app?22:7;
    if (const char *duration=std::getenv("APPBRIDGE_TEST_SECONDS")) {
        char *end=nullptr; long n=std::strtol(duration,&end,10); CHECK(end!=duration && !*end && n>=7 && n<=120); seconds=static_cast<int>(n);
    }
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
    auto next_perf=std::chrono::steady_clock::now();
    while(std::chrono::steady_clock::now()<end){
        if((effect_samples.gameplay_effect || hd_recording) && std::chrono::steady_clock::now()>=next_perf){
            auto *output=obs_get_video();
            // Native cumulative counters, sampled outside the render/audio callbacks.
            printf("OBS_PERF %llu %u %u %u %u %llu %.6f %llu\n",
                (unsigned long long)os_gettime_ns(),obs_get_total_frames(),obs_get_lagged_frames(),
                video_output_get_total_frames(output),video_output_get_skipped_frames(output),
                (unsigned long long)obs_get_average_frame_time_ns(),obs_get_active_fps(),
                (unsigned long long)video_output_get_frame_time(output));
            next_perf=std::chrono::steady_clock::now()+std::chrono::seconds(1);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    printf("CAPTURE red=%u green=%u tone=%u quiet=%u\n",samples.red.load(),samples.green.load(),samples.tone.load(),samples.quiet.load());
    bool passed=app?(samples.nonblack>10 && samples.changes>3 && samples.tone>10):vulkan?(samples.nonblack>10 && samples.changes>3):(samples.red>10 && samples.green>10 && samples.tone>10 && samples.quiet>10);
    obs_remove_raw_video_callback(video_cb,&samples);
    if(visual_trace){
        for(auto &e:samples.visual_events)printf("PROBE_VISUAL_CAPTURE %llu %llu %llu\n",
            (unsigned long long)e[0],(unsigned long long)e[1],(unsigned long long)e[2]);
        printf("PROBE_VISUAL_SUMMARY %zu\n",samples.visual_events.size());
    }obs_remove_raw_audio_callback(0,audio_cb,&samples);
    if(trace_mixed){
        obs_source_remove_audio_capture_callback(audio,MixedSourceTrace::callback,&mixed_source);
        mixed_source.dump();
    }
    if(stable_replay_trace)dump_trace("stable_mix",samples.mix_trace);
    if(samples.record_wave){
        CHECK(!samples.wave_overflow && !samples.wave_blocks.empty());
        // Diagnostic little-endian file; dump only after removing callback.
        FILE *f=fopen(wave_path,"wbx");CHECK(f);
        uint32_t rate=48000;uint64_t count=samples.wave_blocks.size();
        CHECK(fwrite("ABW1",1,4,f)==4 && fwrite(&rate,4,1,f)==1 && fwrite(&count,8,1,f)==1);
        size_t pos=0;
        for(auto b:samples.wave_blocks){
            CHECK(fwrite(&b.timestamp,8,1,f)==1 && fwrite(&b.frames,4,1,f)==1 &&
                fwrite(samples.waveform.data()+pos,sizeof(float),b.frames,f)==b.frames);
            pos+=b.frames;
        }
        CHECK(pos==samples.waveform.size() && fclose(f)==0);
        printf("STABLE_WAVEFORM blocks=%llu frames=%zu overflow=0\n",(unsigned long long)count,pos);
    }
    if(cooperative) {
        obs_remove_raw_audio_callback(1,audio_cb,&effect_samples);
        if(effect_samples.audio_trace){
            obs_source_remove_audio_capture_callback(effects,source_trace_cb,&effect_samples);
            dump_trace("source",effect_samples.source_trace);dump_trace("mix",effect_samples.mix_trace);
        }
        printf("COOPERATIVE music audible=%u effects audible=%u\n",samples.tone.load(),effect_samples.tone.load());
        passed=passed && effect_samples.tone>0;
        for(auto ts:effect_samples.effect_onsets)printf("GAME_EFFECT %llu\n",(unsigned long long)ts);
    }
    printf("VIDEO nonblack=%u changes=%u\n",samples.nonblack.load(),samples.changes.load());
    if(!vulkan && !app) {
        for(auto ts:samples.video_rises) printf("OUTPUT_VIDEO %llu\n",(unsigned long long)ts);
        for(auto ts:samples.audio_rises) printf("OUTPUT_AUDIO %llu\n",(unsigned long long)ts);
        for(auto [id,ts]:samples.video_ids)printf("ID_VIDEO %u %llu\n",id,(unsigned long long)ts);
        for(auto [id,ts]:samples.audio_ids)printf("ID_AUDIO %u %llu\n",id,(unsigned long long)ts);
        unsigned pairs=0;
        for(auto vts:samples.video_rises) {
            int64_t best=500000000;
            for(auto ats:samples.audio_rises) {
                int64_t delta=int64_t(ats)-int64_t(vts);
                if(std::abs(delta)<std::abs(best)) best=delta;
            }
            if(std::abs(best)<500000000) {printf("A/V onset delta (audio minus video): %.3f ms\n",double(best)/1e6);++pairs;}
        }
        printf("TIMING pairs=%u video_rises=%zu audio_rises=%zu\n",pairs,samples.video_rises.size(),samples.audio_rises.size());
        passed=passed && (samples.encoded ? samples.video_ids.size()>=6 && samples.audio_ids.size()>=6 : pairs>=3);
    }
    if(probe){
        obs_output_stop(probe);
        for(unsigned i=0;i<200 && obs_output_active(probe);++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!obs_output_active(probe));
        auto *p=probe_instance;CHECK(p && p->output==probe);
        printf("ALIGNED packets=%u invalid=%d video=%zu audio=%zu\n",p->packets,p->invalid,p->video.size(),p->audio.size());
        printf("PROBE_PACKETS video=%u audio=%u bad=%u\n",p->video_packets,p->audio_packets,p->bad);
        for(auto [id,ts]:p->video)printf("ALIGNED_VIDEO %u %lld\n",id,(long long)ts);
        for(auto [id,ts]:p->audio)printf("ALIGNED_AUDIO %u %lld\n",id,(long long)ts);
        passed=passed && !p->invalid && p->video.size()==8 && p->audio.size()==8;
        obs_output_release(probe);obs_encoder_release(pv);obs_encoder_release(pa);
    }
    if(recording){
        CHECK(obs_output_active(recording));
        obs_output_stop(recording);
        for(unsigned i=0;i<500 && obs_output_active(recording);++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!obs_output_active(recording));
        printf("RECORDING total=%d dropped=%d\n",obs_output_get_total_frames(recording),obs_output_get_frames_dropped(recording));
        CHECK(!obs_output_get_last_error(recording) || !*obs_output_get_last_error(recording));
        obs_output_release(recording);obs_encoder_release(rv);obs_encoder_release(ra);
    }
    if(getenv("APPBRIDGE_TEST_RECORDING")){
        for(auto [id,ts]:samples.video_ids)printf("ID_VIDEO %u %llu\n",id,(unsigned long long)ts);
        for(auto [id,ts]:samples.audio_ids)printf("ID_AUDIO %u %llu\n",id,(unsigned long long)ts);
    }
    obs_set_output_source(0,nullptr);obs_set_output_source(1,nullptr);
    if(record_scene)obs_scene_release(record_scene);
    obs_source_release(video);obs_source_release(audio);
    if(effects) {obs_set_output_source(2,nullptr);obs_source_release(effects);}
    obs_shutdown();
    if(trace_buffer)buffer_log.finish();
    XCloseDisplay(display);
    return passed?0:1;
}
