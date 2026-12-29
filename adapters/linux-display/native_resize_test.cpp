// One isolated libobs source, three negotiated modes, no profile changes.
#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <fstream>
#include <string>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL: %s\n",#x);std::exit(1);}}while(0)
static void frame(void *data,video_data *v){
    auto *n=static_cast<std::atomic<unsigned>*>(data);
    const auto *p=v->data[0]+90*v->linesize[0]+160*4;
    if(p[0]>24||p[1]>24||p[2]>24)++*n;
}
int main(int argc,char **argv){
    std::setvbuf(stdout,nullptr,_IOLBF,0);CHECK(argc==4);
    XInitThreads();auto *d=XOpenDisplay(nullptr);CHECK(d);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(d);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;
    v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,argv[1],".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    auto *s=obs_data_create();obs_data_set_string(s,"serial",argv[2]);obs_data_set_bool(s,"diagnostic_vulkan",true);obs_data_set_bool(s,"diagnostic_native_fence",true);
    auto *source=obs_source_create("appbridge_virtual_display","Resize fixture",s,nullptr);obs_data_release(s);CHECK(source);
    auto *weak=obs_source_get_weak_source(source);obs_set_output_source(0,source);
    std::atomic<unsigned> visible{0};obs_add_raw_video_callback(nullptr,frame,&visible);
    for(unsigned i=1;i<=3;++i){
        unsigned w=i==2?960:1280,h=i==2?540:720;
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        bool seen=false;
        while(std::chrono::steady_clock::now()<deadline){
            if(obs_source_get_width(source)==w&&obs_source_get_height(source)==h){
                unsigned before=visible.load();
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                if(obs_source_get_width(source)==w&&obs_source_get_height(source)==h&&visible.load()>before+3){seen=true;break;}
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(seen);std::printf("RESIZE_VISIBLE %u %u %u\n",i,w,h);
        // Controller waits for both visible and held before resizing.
    }
    // Wait for the controller to observe the final held output.
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    while(!std::ifstream(argv[3]).good()&&std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(std::ifstream(argv[3]).good());
    obs_remove_raw_video_callback(frame,&visible);obs_set_output_source(0,nullptr);obs_source_release(source);
    obs_wait_for_destroy_queue();CHECK(obs_weak_source_expired(weak));obs_weak_source_release(weak);
    std::puts("RESIZE_SOURCE_RETIRED");obs_shutdown();XCloseDisplay(d);return 0;
}
