#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <cstring>
#include <string>
#include "../play-view-obs/mutter_control.hpp"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %s\n",#x);return 1;}}while(0)
struct Sample {
    std::atomic<unsigned> frames{0},colors{0},changes{0},visible{0};
    unsigned last=0;
};
static void sample(void *p,video_data *v){
    auto &s=*static_cast<Sample*>(p);
    ++s.frames;
    const auto *px=v->data[0]+90*v->linesize[0]+160*4;
    if(px[0]>24 || px[1]>24 || px[2]>24)++s.visible;
    const int expected[4][3]={{51,26,204},{51,204,26},{204,26,51},{26,204,230}};
    for(unsigned k=0;k<4;k++){
        bool match=true;
        for(unsigned i=0;i<3;i++)if(std::abs(int(px[i])-expected[k][i])>20)match=false;
        if(match){s.colors.fetch_or(1u<<k);if(s.last && s.last!=k+1)++s.changes;s.last=k+1;break;}
    }
}
static bool click(obs_source_t *s,const char *name){
    auto *props=obs_source_properties(s);
    if(!props)return false;
    auto *button=obs_properties_get(props,name);
    if(button)obs_property_button_clicked(button,s);
    obs_properties_destroy(props);
    return button!=nullptr;
}
static bool request(obs_source_t *s,const char *name){
    calldata_t data;calldata_init(&data);
    const bool ok=proc_handler_call(obs_source_get_proc_handler(s),name,&data);
    calldata_free(&data);return ok;
}
static std::string status(obs_source_t *s){
    calldata_t data;calldata_init(&data);
    auto *handler=obs_source_get_proc_handler(s);
    std::string result;
    if(proc_handler_call(handler,"monitor_status",&data)){
        const auto *value=calldata_string(&data,"state");
        if(value)result=value;
    }
    calldata_free(&data);return result;
}
static bool wait_status(obs_source_t *s,const char *expected,int seconds=6){
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
    do{
        if(status(s)==expected)return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }while(std::chrono::steady_clock::now()<deadline);
    fprintf(stderr,"Expected %s, got %s\n",expected,status(s).c_str());return false;
}
struct Runtime {
    Display *display=nullptr;
    obs_source_t *source=nullptr;
    obs_scene_t *scene=nullptr;
    bool started=false;
    void shutdown(){
        if(source){
            obs_set_output_source(0,nullptr);
            if(scene){
                auto *item=obs_scene_find_source(scene,obs_source_get_name(source));
                if(item)obs_sceneitem_remove(item);
            }
            obs_source_remove(source);obs_source_release(source);
            source=nullptr;
            while(obs_wait_for_destroy_queue()){}
        }
        if(scene){
            obs_source_remove(obs_scene_get_source(scene));obs_scene_release(scene);scene=nullptr;
            while(obs_wait_for_destroy_queue()){}
        }
        if(started){obs_shutdown();started=false;}
        if(display){XCloseDisplay(display);display=nullptr;}
    }
    ~Runtime(){shutdown();}
};
int main(int argc,char **argv){
    CHECK(argc==2 || argc==3);
    const bool remove=argc==3 && !strcmp(argv[2],"--destroy");
    const bool repeat=argc==3 && !strcmp(argv[2],"--repeat");
    const bool lost=argc==3 && !strcmp(argv[2],"--lost");
    const bool unsupported=argc==3 && !strcmp(argv[2],"--unsupported");
    CHECK(argc==2 || remove || unsupported || repeat || lost);
    Runtime runtime;
    XInitThreads();runtime.display=XOpenDisplay(nullptr);CHECK(runtime.display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(runtime.display);
    CHECK(obs_startup("en-US",nullptr,nullptr));runtime.started=true;
    obs_audio_info a{};a.samples_per_sec=48000;a.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&a));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;
    v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,argv[1],".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    using namespace appbridge::mutter;
    runtime.scene=obs_scene_create("Qualification scene");CHECK(runtime.scene);
    // An unrelated source with the reserved name must not be adopted.
    {
        appbridge::play::SourceRef unrelated(obs_source_create(source_id,source_name,nullptr,nullptr),obs_source_release);
        CHECK(unrelated && !find_managed().source);
        CHECK(attach_managed(runtime.scene)==Result::conflict);
        CHECK(!obs_scene_find_source(runtime.scene,source_name));
        obs_source_remove(unrelated.get());
    }
    CHECK(attach_managed(runtime.scene)==Result::added);
    CHECK(attach_managed(runtime.scene)==Result::already);
    auto owned=find_managed();CHECK(owned.source && !owned.conflict);
    auto *s=owned.source.release();runtime.source=s;
    CHECK(read_status(s).state=="idle");
    obs_source_set_name(s,"Renamed managed monitor");
    CHECK(find_managed().source.get()==s);
    CHECK(attach_managed(runtime.scene)==Result::already);
    puts("MANAGED_ATTACH_PASS");
    obs_set_output_source(0,s);
    Sample initial;obs_add_raw_video_callback(nullptr,sample,&initial);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    obs_remove_raw_video_callback(sample,&initial);
    CHECK(obs_source_get_width(s)==0 && initial.frames>10 && initial.visible==0);
    CHECK(status(s)=="idle");
    puts("SOURCE_IDLE_PASS");fflush(stdout);
    for(int cycle=0;cycle<(repeat?2:1);++cycle){
    CHECK(cycle?command(s,"monitor_start"):click(s,"start"));
    CHECK(request(s,"monitor_start")); // Repeated request must not create another monitor.
    if(unsupported){
        CHECK(wait_status(s,"failed"));
        CHECK(obs_source_get_width(s)==0);
        puts("SOURCE_UNSUPPORTED_PASS");
    }else{
        Sample active;obs_add_raw_video_callback(nullptr,sample,&active);
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(14);
        while((active.colors!=15 || active.changes<30) && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        obs_remove_raw_video_callback(sample,&active);
        printf("SOURCE_ACTIVE colors=%u changes=%u frames=%u visible=%u\n",active.colors.load(),active.changes.load(),active.frames.load(),active.visible.load());fflush(stdout);
        CHECK(active.colors==15 && active.changes>=30 && obs_source_get_width(s)==1280 && obs_source_get_height(s)==720);
        CHECK(status(s)=="active");
        if(lost){
            puts("SOURCE_LOSS_READY");fflush(stdout);
            CHECK(wait_status(s,"failed",10));
            CHECK(obs_source_get_width(s)==0);
            Sample retired;obs_add_raw_video_callback(nullptr,sample,&retired);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            obs_remove_raw_video_callback(sample,&retired);
            CHECK(retired.frames>10 && !retired.visible);
            puts("SOURCE_LOSS_BLACK_PASS");
        }else if(!remove){
            CHECK(cycle?command(s,"monitor_stop"):click(s,"stop"));
            deadline=std::chrono::steady_clock::now()+std::chrono::seconds(6);
            while(obs_source_get_width(s) && std::chrono::steady_clock::now()<deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            CHECK(obs_source_get_width(s)==0);
            CHECK(wait_status(s,"idle"));
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            Sample retired;obs_add_raw_video_callback(nullptr,sample,&retired);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            obs_remove_raw_video_callback(sample,&retired);
            CHECK(retired.frames>10 && !retired.visible);
            printf("SOURCE_STOP_BLACK_PASS cycle=%d\n",cycle+1);fflush(stdout);
        }
    }
    }
    runtime.shutdown();
    puts("SOURCE_DESTROY_PASS");return 0;
}
