#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <thread>
#include "attach.hpp"
using namespace appbridge::play;
using namespace std::chrono_literals;
struct Stats {
    std::atomic<unsigned> frames{0},visible{0},changes{0},audible{0},invalid{0};
    uint64_t previous=0;
};
static void video(void *p,video_data *v){
    auto &s=*static_cast<Stats*>(p);
    uint64_t h=1469598103934665603ull;bool visible=false;
    for(unsigned y=10;y<180;y+=10)for(unsigned x=10;x<320;x+=10){
        auto *q=v->data[0]+y*v->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c){h=(h^q[c])*1099511628211ull;visible|=q[c]>24;}
    }
    ++s.frames;
    if(visible){++s.visible;if(s.previous && s.previous!=h)++s.changes;s.previous=h;}
}
static void audio(void *p,size_t,audio_data *a){
    auto &s=*static_cast<Stats*>(p);
    if(!a->data[0]){++s.invalid;return;}
    auto *data=reinterpret_cast<const float*>(a->data[0]);float peak=0;
    for(unsigned i=0;i<a->frames*2;++i){
        if(!std::isfinite(data[i])){++s.invalid;return;}
        peak=std::max(peak,std::abs(data[i]));
    }
    if(peak>.002f)++s.audible;
}
static bool load(const char *path,const char *resources){
    obs_module_t *m=nullptr;
    return obs_open_module(&m,path,resources)==MODULE_SUCCESS && obs_init_module(m);
}
static unsigned count(obs_scene_t *scene){
    unsigned n=0;
    obs_scene_enum_items(scene,[](obs_scene_t*,obs_sceneitem_t*,void *p){++*static_cast<unsigned*>(p);return true;},&n);
    return n;
}
static bool test(char **argv){
    auto endpoint=discover();
    if(!endpoint || !load(argv[1],".") || !load(argv[2],argv[3]))return false;
    const bool compatible=registered("pipewire_audio_input_capture") &&
        registered("pipewire_audio_output_capture") &&
        registered("pipewire_audio_application_capture");
    printf("ATTACH_AUDIO_TYPES pass=%d\n",int(compatible));
    if(!compatible)return false;
    using SceneRef=std::unique_ptr<obs_scene_t,decltype(&obs_scene_release)>;
    SceneRef scene(obs_scene_create("Private attach test"),obs_scene_release);
    SceneRef other(obs_scene_create("Private conflict test"),obs_scene_release);
    if(!scene || !other)return false;
    auto first=attach(scene.get(),*endpoint);
    auto repeated=attach(scene.get(),*endpoint);
    auto opposite=*endpoint;opposite.native_fence=!opposite.native_fence;
    if(attach(scene.get(),opposite)!=Attach::conflict)return false;
    auto conflict=attach(other.get(),*endpoint);
    bool pair=first==Attach::added && repeated==Attach::already && conflict==Attach::conflict &&
              count(scene.get())==2 && count(other.get())==0;
    printf("ATTACH pair=%d first=%d repeated=%d conflict=%d items=%u other=%u\n",int(pair),int(first),int(repeated),int(conflict),count(scene.get()),count(other.get()));
    if(!pair)return false;
    SourceRef v(obs_get_source_by_name(video_name(*endpoint).c_str()),obs_source_release);
    SourceRef a(obs_get_source_by_name(audio_name(*endpoint).c_str()),obs_source_release);
    if(!v || !a || obs_source_get_monitoring_type(a.get())!=OBS_MONITORING_TYPE_NONE || !matches(v.get(),*endpoint,false) || matches(v.get(),opposite,false))return false;
    printf("ATTACH_NATIVE_FENCE selected=%d\n",int(endpoint->native_fence));
    obs_set_output_source(0,obs_scene_get_source(scene.get()));
    Stats active;
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_video_callback(nullptr,video,&active);obs_add_raw_audio_callback(0,&ac,audio,&active);
    std::this_thread::sleep_for(8s);
    obs_remove_raw_video_callback(video,&active);obs_remove_raw_audio_callback(0,audio,&active);
    bool capture=active.visible>120 && active.changes>30 && active.audible>=20 && !active.invalid &&
                 obs_source_get_width(v.get())==1280 && obs_source_get_height(v.get())==720;
    printf("ATTACH_CAPTURE pass=%d frames=%u visible=%u changes=%u audible=%u invalid=%u\n",int(capture),active.frames.load(),active.visible.load(),active.changes.load(),active.audible.load(),active.invalid.load());
    fflush(stdout);
    const auto deadline=std::chrono::steady_clock::now()+25s;
    while(std::chrono::steady_clock::now()<deadline && (discover() || obs_source_get_width(v.get())!=0))std::this_thread::sleep_for(100ms);
    std::this_thread::sleep_for(2s);
    Stats retired;
    obs_add_raw_video_callback(nullptr,video,&retired);obs_add_raw_audio_callback(0,&ac,audio,&retired);
    std::this_thread::sleep_for(2s);
    obs_remove_raw_video_callback(video,&retired);obs_remove_raw_audio_callback(0,audio,&retired);
    bool retirement=!discover() && !obs_source_get_width(v.get()) && !obs_source_get_height(v.get()) &&
                    retired.frames>30 && !retired.visible && !retired.audible && !retired.invalid;
    printf("ATTACH_RETIRED pass=%d frames=%u visible=%u audible=%u invalid=%u\n",int(retirement),retired.frames.load(),retired.visible.load(),retired.audible.load(),retired.invalid.load());
    obs_set_output_source(0,nullptr);
    // Public scenes are registered with the main canvas in OBS 32.
    // Explicitly remove our own fixture scenes before dropping references.
    obs_sceneitem_remove(obs_scene_find_source(scene.get(),video_name(*endpoint).c_str()));
    obs_sceneitem_remove(obs_scene_find_source(scene.get(),audio_name(*endpoint).c_str()));
    obs_source_remove(obs_scene_get_source(scene.get()));
    obs_source_remove(obs_scene_get_source(other.get()));
    return capture && retirement;
}
int main(int argc,char **argv){
    if(argc!=4)return 2;
    XInitThreads();auto *display=XOpenDisplay(nullptr);if(!display)return 2;
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    if(!obs_startup("en-US",nullptr,nullptr)){XCloseDisplay(display);return 2;}
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;
    v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    bool ok=obs_reset_audio(&a) && obs_reset_video(&v)==OBS_VIDEO_SUCCESS && test(argv);
    // Returns whether the queue performed work, not whether shutdown succeeded.
    while(obs_wait_for_destroy_queue()){}
    obs_shutdown();XCloseDisplay(display);return ok?0:1;
}
