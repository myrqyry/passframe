#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <thread>
#include <cstdio>
#include "reuse.hpp"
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
static bool media(const char *label){
    Stats s;
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_video_callback(nullptr,video,&s);obs_add_raw_audio_callback(0,&ac,audio,&s);
    std::this_thread::sleep_for(6s);
    obs_remove_raw_video_callback(video,&s);obs_remove_raw_audio_callback(0,audio,&s);
    bool ok=s.visible>120 && s.changes>30 && s.audible>=20 && !s.invalid;
    printf("REUSE_MEDIA %s pass=%d visible=%u changes=%u audible=%u invalid=%u\n",label,int(ok),s.visible.load(),s.changes.load(),s.audible.load(),s.invalid.load());
    fflush(stdout);return ok;
}
static bool load(const char *p,const char *r){
    obs_module_t *m=nullptr;return obs_open_module(&m,p,r)==MODULE_SUCCESS && obs_init_module(m);
}
static bool test(char **argv){
    using SceneRef=std::unique_ptr<obs_scene_t,decltype(&obs_scene_release)>;
    auto first=discover();if(!first || !load(argv[1],".") || !load(argv[2],argv[3]))return false;
    SceneRef scene(obs_scene_create("Reuse qualification"),obs_scene_release);
    auto r=attach_reusable(scene.get(),*first);
    auto *outer=obs_scene_find_source(scene.get(),managed_name);
    if(r!=Attach::added || !outer || attach_reusable(scene.get(),*first)!=Attach::already)return false;
    auto opposite=*first;opposite.native_fence=!opposite.native_fence;
    if(attach_reusable(scene.get(),opposite)!=Attach::conflict)return false;
    vec2 pos;vec2_set(&pos,23,37);obs_sceneitem_set_pos(outer,&pos);
    auto *nested=obs_scene_from_source(obs_sceneitem_get_source(outer));
    auto *v=obs_scene_find_source(nested,video_name(*first).c_str());
    if(!v)return false;
    obs_set_output_source(0,obs_scene_get_source(scene.get()));
    auto wait_video=[](obs_source_t *s,unsigned w){
        for(int i=0;i<100;++i){if(obs_source_get_width(s)==w)return true;std::this_thread::sleep_for(100ms);}return false;
    };
    bool active=wait_video(obs_sceneitem_get_source(v),1280);
    printf("REUSE_FIRST active=%d\n",int(active));fflush(stdout);
    std::this_thread::sleep_for(5s);
    if(!active || !media("first"))return false;
    std::optional<Endpoint> next;
    for(int i=0;i<450;++i){
        auto d=discover();if(d && d->sink!=first->sink){next=d;break;}
        std::this_thread::sleep_for(100ms);
    }
    if(!next)return false;
    bool refreshed=attach_reusable(scene.get(),*next)==Attach::refreshed;
    auto *same=obs_scene_find_source(scene.get(),managed_name);
    vec2 after{};if(same)obs_sceneitem_get_pos(same,&after);
    auto *newv=obs_scene_find_source(nested,video_name(*next).c_str());
    bool ok=refreshed && same==outer && after.x==23 && after.y==37 && newv &&
        !obs_scene_find_source(nested,video_name(*first).c_str()) &&
        !obs_scene_find_source(nested,audio_name(*first).c_str()) &&
        obs_scene_find_source(nested,audio_name(*next).c_str()) &&
        wait_video(obs_sceneitem_get_source(newv),1280) &&
        attach_reusable(scene.get(),*next)==Attach::already;
    std::this_thread::sleep_for(5s);
    ok=ok && media("second");
    printf("REUSE_SECOND pass=%d refreshed=%d same_item=%d position=%g,%g\n",int(ok),int(refreshed),int(same==outer),after.x,after.y);fflush(stdout);
    obs_set_output_source(0,nullptr);
    obs_sceneitem_remove(outer);obs_source_remove(obs_scene_get_source(scene.get()));
    SourceRef managed(obs_get_source_by_name(managed_name),obs_source_release);
    if(managed)obs_source_remove(managed.get());
    return ok;
}
int main(int argc,char **argv){
    if(argc!=4)return 2;
    XInitThreads();auto *d=XOpenDisplay(nullptr);if(!d)return 2;
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(d);
    if(!obs_startup("en-US",nullptr,nullptr))return 2;
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    bool ok=obs_reset_audio(&a)&&obs_reset_video(&v)==OBS_VIDEO_SUCCESS&&test(argv);
    while(obs_wait_for_destroy_queue()){}
    obs_shutdown();XCloseDisplay(d);return ok?0:1;
}
