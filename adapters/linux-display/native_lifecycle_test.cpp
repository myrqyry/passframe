// Private libobs receiver; no live OBS profiles or scenes.
#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <string>
#include <linux/sync_file.h>
#include <sys/ioctl.h>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL: %s\n",#x);std::exit(1);}}while(0)
static unsigned sync_fds(){
    unsigned n=0;
    for(const auto &p:std::filesystem::directory_iterator("/proc/self/fd")){
        std::error_code ec;
        auto target=std::filesystem::read_symlink(p.path(),ec).string();
        if(!ec&&target.find("sync_file")!=std::string::npos){
            ++n;
            sync_file_info info{};
            const int fd=std::stoi(p.path().filename().string());
            if(ioctl(fd,SYNC_IOC_FILE_INFO,&info)==0)
                std::printf("SYNC_FD %d %s status=%d fences=%u\n",fd,info.name,info.status,info.num_fences);
            else std::printf("SYNC_FD %d %s query_failed\n",fd,target.c_str());
        }
    }
    return n;
}
static void frame(void *data,video_data *v){
    auto *n=static_cast<std::atomic<unsigned>*>(data);
    const auto *p=v->data[0]+90*v->linesize[0]+160*4;
    if(p[0]>24||p[1]>24||p[2]>24)++*n;
}
int main(int argc,char **argv){
    std::setvbuf(stdout,nullptr,_IOLBF,0);
    CHECK(argc==6);
    const unsigned w=std::stoul(argv[3]),h=std::stoul(argv[4]),cycles=std::stoul(argv[5]);
    CHECK(cycles>0&&cycles<=8);
    XInitThreads();auto *display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=w;v.base_height=h;v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;
    v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,argv[1],".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    for(unsigned i=1;i<=cycles;++i){
        const unsigned before=sync_fds();
        std::printf("LIFECYCLE_BEGIN %u\n",i);
        auto *settings=obs_data_create();obs_data_set_string(settings,"serial",argv[2]);
        obs_data_set_bool(settings,"diagnostic_vulkan",true);obs_data_set_bool(settings,"diagnostic_native_fence",true);
        auto *source=obs_source_create("appbridge_virtual_display","Lifecycle fixture",settings,nullptr);
        obs_data_release(settings);CHECK(source);
        auto *weak=obs_source_get_weak_source(source);
        std::atomic<unsigned> visible{0};obs_set_output_source(0,source);
        obs_add_raw_video_callback(nullptr,frame,&visible);
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(visible.load()<60&&std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        obs_remove_raw_video_callback(frame,&visible);
        unsigned actual_w=obs_source_get_width(source),actual_h=obs_source_get_height(source);
        obs_set_output_source(0,nullptr);obs_source_release(source);
        obs_wait_for_destroy_queue();CHECK(obs_weak_source_expired(weak));obs_weak_source_release(weak);
        const int delta=int(sync_fds())-int(before);
        std::printf("LIFECYCLE_END %u %u %u %u %d\n",i,actual_w,actual_h,visible.load(),delta);
        CHECK(actual_w==w&&actual_h==h&&visible>=15);
    }
    obs_shutdown();XCloseDisplay(display);return 0;
}
