#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <util/platform.h>
#include "appbridge/sender.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);std::exit(1);}}while(0)
struct Results {
    std::atomic<unsigned> normal{0},stale{0},fade{0},resumed{0};
};
static void callback(void *opaque,obs_source_t*,const audio_data *a,bool){
    auto &r=*static_cast<Results*>(opaque);
    if(a->frames!=256 || !a->data[0])return;
    const float *p=reinterpret_cast<const float*>(a->data[0]);
    if(p[255]>.8f)++r.stale;
    if(std::abs(p[0]-.25f)<.001f && std::abs(p[255]-.25f)<.001f)++r.normal;
    if(std::abs(p[0])<.001f && std::abs(p[255]-.5f)<.001f && p[48]>.15f && p[48]<.35f)++r.fade;
    if(std::abs(p[0]-.5f)<.001f && std::abs(p[255]-.5f)<.001f)++r.resumed;
}
int main(){
    XInitThreads();auto *display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&ai));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;v.base_width=v.output_width=320;v.base_height=v.output_height=240;v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,"./build/appbridge-pcm.so",".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    auto *settings=obs_data_create();obs_data_set_string(settings,"bus","recovery-test");
    auto *source=obs_source_create("appbridge_pcm","recovery-test",settings,nullptr);obs_data_release(settings);CHECK(source);
    Results result;
    obs_source_add_audio_capture_callback(source,callback,&result);
    int fd=appbridge_pcm_open("recovery-test");CHECK(fd>=0);
    auto send=[&](float value,uint64_t time){
        float pcm[512];for(auto &x:pcm)x=value;
        CHECK(appbridge_pcm_send(fd,pcm,256,time));
    };
    const auto initial=os_gettime_ns();
    send(.25f,initial);
    std::this_thread::sleep_for(std::chrono::milliseconds(130));
    const auto now=os_gettime_ns();
    // Old audio is newer than the last accepted packet but outside freshness budget.
    send(.9f,now-90000000);
    send(.9f,now-80000000);
    send(.5f,now);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    send(.5f,now+5333333);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    appbridge_pcm_close(fd);
    obs_source_remove_audio_capture_callback(source,callback,&result);
    printf("RECOVERY_OBS normal=%u stale=%u fade=%u resumed=%u\n",result.normal.load(),result.stale.load(),result.fade.load(),result.resumed.load());
    obs_source_release(source);obs_shutdown();XCloseDisplay(display);
    return result.normal==1 && result.stale==0 && result.fade==1 && result.resumed==1?0:1;
}
