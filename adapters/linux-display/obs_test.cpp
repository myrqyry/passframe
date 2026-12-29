#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"FAIL: %s\n",#x); std::exit(1); } } while(0)
struct Samples {
    std::atomic<unsigned> frames{0}, nonblack{0}, changes{0};
    uint64_t previous=0;
};
static void frame(void *data, video_data *v) {
    auto &s=*static_cast<Samples *>(data);
    uint64_t hash=1469598103934665603ull; bool visible=false;
    for(unsigned y=10;y<180;y+=10) for(unsigned x=10;x<320;x+=10){
        const auto *p=v->data[0]+y*v->linesize[0]+x*4;
        for(unsigned c=0;c<3;++c){hash=(hash^p[c])*1099511628211ull;visible|=p[c]>24;}
    }
    ++s.frames;
    if(visible){++s.nonblack;if(s.previous && s.previous!=hash)++s.changes;s.previous=hash;}
}
int main(int argc,char **argv){
    CHECK(argc==3 || argc==4);
    const bool missing=argc==4 && std::strcmp(argv[3],"--expect-missing")==0;
    const bool force=argc==4 && (missing || std::strcmp(argv[3],"--probe-linear")==0);
    const bool vulkan=argc==4 && std::strcmp(argv[3],"--probe-vulkan")==0;
    CHECK(argc==3 || force || vulkan);
    CHECK(access(argv[1],R_OK)==0);
    XInitThreads();auto *display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;
    v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;
    v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,argv[1],".")==MODULE_SUCCESS);
    CHECK(obs_init_module(m));
    auto *settings=obs_data_create();obs_data_set_string(settings,"serial",argv[2]);
    obs_data_set_bool(settings,"diagnostic_force_linear",force);
    obs_data_set_bool(settings,"diagnostic_vulkan",vulkan);
    auto *source=obs_source_create("appbridge_virtual_display","Virtual display test",settings,nullptr);
    obs_data_release(settings);CHECK(source);
    obs_set_output_source(0,source);Samples s;
    obs_add_raw_video_callback(nullptr,frame,&s);
    std::this_thread::sleep_for(std::chrono::seconds(missing?2:7));
    obs_remove_raw_video_callback(frame,&s);
    auto w=obs_source_get_width(source),h=obs_source_get_height(source);
    std::printf("DISPLAY_OBS frames=%u nonblack=%u changes=%u source=%ux%u\n",s.frames.load(),s.nonblack.load(),s.changes.load(),w,h);
    bool pass=missing?(w==0 && h==0 && s.frames>30 && s.nonblack==0):
        (w==1280 && h==720 && s.nonblack>120 && s.changes>30);
    obs_set_output_source(0,nullptr);obs_source_release(source);
    obs_shutdown();XCloseDisplay(display);
    return pass?0:1;
}
