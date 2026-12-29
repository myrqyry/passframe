#include <obs.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %s\n",#x);std::exit(1);} } while(0)
struct Results {
    std::atomic<unsigned> correct[2]{};
    std::atomic<unsigned> wrong[2]{};
};
static void samples(void *data,size_t mix,audio_data *audio) {
    auto &r=*static_cast<Results*>(data);
    const auto *p=reinterpret_cast<const float*>(audio->data[0]);
    double sum=0;
    for(unsigned i=0;i<audio->frames*2;++i) sum+=std::abs(p[i]);
    double mean=sum/(audio->frames*2);
    const double expected=mix==0?.25:.5;
    if(std::abs(mean-expected)<.03) ++r.correct[mix];
    else if(mean>.10 && std::abs(mean-expected)>.09) ++r.wrong[mix];
}
static obs_source_t *source(const char *name,unsigned track) {
    auto *d=obs_data_create(); obs_data_set_string(d,"bus",name);
    auto *s=obs_source_create("appbridge_pcm",name,d,nullptr);
    obs_data_release(d);CHECK(s);
    obs_source_set_audio_mixers(s,1u<<track);
    obs_set_output_source(track,s);
    return s;
}
int main(int argc,char **argv) {
    CHECK(argc==3);
    XInitThreads(); auto *display=XOpenDisplay(nullptr);CHECK(display);
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    CHECK(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info ai{};ai.samples_per_sec=48000;ai.speakers=SPEAKERS_STEREO;CHECK(obs_reset_audio(&ai));
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;v.base_width=v.output_width=320;v.base_height=v.output_height=240;v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;CHECK(obs_reset_video(&v)==OBS_VIDEO_SUCCESS);
    obs_module_t *m=nullptr;CHECK(obs_open_module(&m,"./build/appbridge-pcm.so",".")==MODULE_SUCCESS);CHECK(obs_init_module(m));
    auto *music=source(argv[1],0),*hits=source(argv[2],1);
    Results result;
    audio_convert_info ac{};ac.samples_per_sec=48000;ac.format=AUDIO_FORMAT_FLOAT;ac.speakers=SPEAKERS_STEREO;
    obs_add_raw_audio_callback(0,&ac,samples,&result);
    obs_add_raw_audio_callback(1,&ac,samples,&result);
    puts("READY");fflush(stdout);
    std::this_thread::sleep_for(std::chrono::seconds(5));
    obs_remove_raw_audio_callback(0,samples,&result);
    obs_remove_raw_audio_callback(1,samples,&result);
    printf("BASS->OBS music correct=%u unexpected=%u; hits correct=%u unexpected=%u\n",result.correct[0].load(),result.wrong[0].load(),result.correct[1].load(),result.wrong[1].load());
    obs_set_output_source(0,nullptr);obs_set_output_source(1,nullptr);
    obs_source_release(music);obs_source_release(hits);obs_shutdown();XCloseDisplay(display);
    return result.correct[0]>50 && result.correct[1]>50 && result.wrong[0]<5 && result.wrong[1]<5?0:1;
}
