#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <thread>
#include <time.h>
#include <array>
#include <string_view>
#include <cstdint>
#include <cerrno>
#include "appbridge/sender.h"
#include "appbridge/marker.h"
#include "appbridge/display_audio_trace.h"
#include "appbridge/pacing.h"
#include "appbridge/display_delay.h"
static int bridge=-1;
static std::atomic<bool> pulse{false};
// Diagnostic-only non-periodic pulses, with preallocated source markers.
static constexpr std::array<unsigned,8> events{3500,4600,6000,6900,8500,9800,11200,12600};
static bool calibrating=false,encoded=false,display_gap_challenge=false;
static uint64_t epoch=0, delay_ns=0;
static bool interleaved_delay=false;
static uint64_t event_delay(unsigned i){return appbridge::display_delay::offset(i,delay_ns,interleaved_delay);}
static std::array<uint64_t,events.size()> video_marks{}, audio_marks{};
static uint64_t monotonic_ns(){
    timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
    return uint64_t(now.tv_sec)*1000000000ull+now.tv_nsec;
}
static int event_at(uint64_t ts,bool audio){
    for(unsigned i=0;i<events.size();++i){
        const auto start=epoch+uint64_t(events[i])*1000000+(audio?event_delay(i):0);
        if(ts>=start && ts-start<200000000)return int(i);
    }
    return -1;
}
static bool render_audio(float *samples, int len, uint64_t first) {
    static double phase=0;
    for(int i=0;i<len/int(sizeof(float));++i) {
        uint64_t ts=first+uint64_t(i)*1000000000ull/48000;
        int event=calibrating?event_at(ts,true):-1;
        samples[i]=(calibrating?event>=0:pulse.load(std::memory_order_relaxed))?0.08f*std::sin(phase):0.f;
        if(encoded && event>=0) samples[i]=appbridge::marker::wave(event+1,((ts-epoch-event_delay(unsigned(event)))*48000+500000000)/1000000000);
        // Diagnostic-only positive control: silence 48 ms inside marker 2.
        if(display_gap_challenge && event==1 && ts>=epoch+delay_ns+4680000000ull && ts<epoch+delay_ns+4728000000ull)
            samples[i]=0;
        if(event>=0 && !audio_marks[event] && std::abs(samples[i])>.02f) audio_marks[event]=ts;
        phase+=2*3.141592653589793*440/48000;
        if(phase>2*3.141592653589793) phase-=2*3.141592653589793;
    }
    if(bridge>=0 && len/int(sizeof(float))<=256) {
        float stereo[512];
        for(int i=0;i<len/int(sizeof(float));++i) stereo[2*i]=stereo[2*i+1]=samples[i];
        return appbridge_pcm_send(bridge,stereo,len/sizeof(float),calibrating?first:monotonic_ns());
    }
    return true;
}
static DisplayAudioTrace producer_trace;
static appbridge::pacing::SampleClock sample_clock;
static bool display_sample_clock=false;
static void audio(void*, Uint8 *out, int len) {
    const auto now=monotonic_ns();
    const auto frames=unsigned(len/sizeof(float));
    const auto first=display_sample_clock?sample_clock.next(now,frames):now;
    render_audio(reinterpret_cast<float*>(out),len,first);
    producer_trace.feed(reinterpret_cast<float*>(out),frames,1,first,now);
}
int main() {
    if(auto *bus=getenv("APPBRIDGE_PCM_BUS")) {bridge=appbridge_pcm_open(bus);if(bridge<0) return 5;}
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO)) {fprintf(stderr,"%s\n",SDL_GetError());return 1;}
    const bool display_fixture=getenv("APPBRIDGE_DISPLAY_MARKERS")!=nullptr;
    auto *w=SDL_CreateWindow("AppBridge fixture",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,display_fixture?1280:320,display_fixture?720:240,SDL_WINDOW_OPENGL);
    if(!w) return 2;
    auto ctx=SDL_GL_CreateContext(w); if(!ctx) return 3;
    SDL_GL_SetSwapInterval(0);
    const bool bench=getenv("APPBRIDGE_DISPLAY_BENCHMARK")!=nullptr;
    producer_trace.enabled=getenv("APPBRIDGE_DISPLAY_AUDIO_TRACE")!=nullptr;
    display_gap_challenge=bench && producer_trace.enabled && getenv("APPBRIDGE_DISPLAY_GAP_CHALLENGE")!=nullptr;
    struct Swap {uint64_t begin,end;};
    std::array<Swap,4096> swaps{};
    unsigned swap_count=0;
    bool swap_overflow=false;
    if(bench)fprintf(stderr,"BENCH_RENDERER %s\n",reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    SDL_AudioSpec spec{}; spec.freq=48000; spec.format=AUDIO_F32SYS; spec.channels=1; spec.samples=256; spec.callback=audio;
    if(bench && bridge<0){
        if(const char *v=getenv("APPBRIDGE_DISPLAY_AUDIO_SAMPLES")){
            const std::string_view value(v);
            if(value=="256")spec.samples=256;
            else if(value=="512")spec.samples=512;
            else if(value=="1024")spec.samples=1024;
            else return 4;
        }
    }
    const char *device=display_fixture?getenv("APPBRIDGE_DISPLAY_AUDIO_DEVICE"):nullptr;
    if(device){
        bool found=false;
        for(int i=0;i<SDL_GetNumAudioDevices(0);++i){
            const char *name=SDL_GetAudioDeviceName(i,0);
            if(name && std::string_view(name)==device)found=true;
            fprintf(stderr,"SDL_AUDIO_DEVICE %s\n",name?name:"(null)");
        }
        if(!found){fprintf(stderr,"Requested private audio device not found\n");return 4;}
    }
    auto dev=SDL_OpenAudioDevice(device,0,&spec,nullptr,0); if(!dev) {fprintf(stderr,"%s\n",SDL_GetError());return 4;}
    if(bench)fprintf(stderr,"BENCH_AUDIO_SAMPLES %u\n",unsigned(spec.samples));
    if(auto *delay=getenv("APPBRIDGE_CALIBRATION_DELAY_MS")) {
        interleaved_delay=std::string_view(delay)=="interleaved";
        if(interleaved_delay && (!display_fixture || bridge>=0 || !getenv("APPBRIDGE_TEST_MIXED_MARKERS") || !getenv("APPBRIDGE_ENCODED_MARKERS") || display_gap_challenge))return 6;
        char *end=nullptr; long n=interleaved_delay?0:strtol(delay,&end,10);
        if((!interleaved_delay && (end==delay || *end || n<0 || n>750)) || (bridge<0 && !getenv("APPBRIDGE_TEST_MIXED_MARKERS"))) return 6;
        calibrating=true;encoded=getenv("APPBRIDGE_ENCODED_MARKERS")!=nullptr;delay_ns=uint64_t(n)*1000000;
    }
    display_sample_clock=display_fixture && calibrating && bridge<0;
    if(display_sample_clock)fprintf(stderr,"DISPLAY_SOURCE_CLOCK nominal_samples\n");
    epoch=monotonic_ns();
    std::atomic<bool> done{false};
    struct Gap {uint64_t begin,end;bool unsafe;int reason;};
    std::array<Gap,64> gaps{};
    unsigned gap_count=0, unsafe_count=0;
    uint64_t skipped=0;
    auto record_gap=[&](uint64_t begin,uint64_t end,int reason){
        using namespace appbridge::pacing;
        if(end<=begin || gap_count==gaps.size() || end-begin>rate/4 || skipped+end-begin>rate/2)return false;
        bool unsafe=false;
        // Exclude discontinuities within 250 ms of either stream's marker,
        // including the complete marker duration and subsequent settling.
        for(auto event:events)for(auto delay:{uint64_t(0),delay_ns}){
            const auto start=uint64_t(event)*1000000+delay;
            unsafe |= overlaps(ns(begin),ns(end),start-250000000,start+450000000);
        }
        gaps[gap_count++]={begin,end,unsafe,reason};
        skipped+=end-begin;unsafe_count+=unsafe;
        return true;
    };
    int audio_failure=0;
    uint64_t failure_frame=0,failure_late_ns=0;
    std::thread paced;
    // Opt-in deterministic test stall. No production thread is suspended.
    unsigned stall_ms=0;
    if(const char *value=getenv("APPBRIDGE_TEST_STALL_AT_MS")){
        char *end=nullptr;long n=strtol(value,&end,10);
        if(!calibrating || end==value || *end || n<1000 || n>13000)return 6;
        stall_ms=unsigned(n);
    }
    if(calibrating && bridge>=0){
        paced=std::thread([&]{
            std::array<float,256> samples{};
            using namespace appbridge::pacing;
            bool injected=false;
            for(uint64_t frame=0;!done.load();){
                uint64_t ts=epoch+ns(frame);
                timespec wake{time_t(ts/1000000000ull),long(ts%1000000000ull)};
                int rc;
                do {rc=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&wake,nullptr);} while(rc==EINTR);
                if(done.load())break;
                if(stall_ms && !injected && ns(frame)>=uint64_t(stall_ms)*1000000){
                    injected=true;
                    std::this_thread::sleep_for(std::chrono::milliseconds(75));
                }
                const uint64_t now=monotonic_ns();
                if(rc){audio_failure=1;failure_frame=frame;break;}
                auto next=resume_frame(epoch,frame,now);
                if(next!=frame){
                    if(!record_gap(frame,next,2)){
                        audio_failure=2;failure_frame=frame;failure_late_ns=now-ts;break;
                    }
                    frame=next;continue;
                }
                if(!render_audio(samples.data(),sizeof(samples),ts)){
                    if(!record_gap(frame,frame+block,3)){
                        audio_failure=3;failure_frame=frame;break;
                    }
                }
                frame+=block;
            }
        });
    }else SDL_PauseAudioDevice(dev,0);
    auto start=std::chrono::steady_clock::now();
    for (;;) {
        auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        if(ms>=(calibrating?(display_fixture?21000:14500):7000)) break;
        int event=calibrating?event_at(monotonic_ns(),false):-1;
        bool active=calibrating?event>=0:bool((ms/500)%2);
        pulse.store(active,std::memory_order_relaxed);
        glClearColor(active?1.f:0.f,active?0.f:1.f,0.f,1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        if(encoded && event>=0){
            int dw=320,dh=240;
            if(display_fixture)SDL_GL_GetDrawableSize(w,&dw,&dh);
            glEnable(GL_SCISSOR_TEST);
            unsigned code=appbridge::marker::visual_code(event+1);
            for(unsigned i=0;i<8;++i){
                float level=(code&(1u<<i))?1.f:0.f;
                glScissor((20+i*35)*dw/320,0,30*dw/320,dh);
                glClearColor(level,level,level,1);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            // Preserve red center for the existing generic capture health check.
            glScissor(150*dw/320,100*dh/240,20*dw/320,40*dh/240);glClearColor(1,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
            glDisable(GL_SCISSOR_TEST);
        }
        uint64_t swap=monotonic_ns();
        SDL_GL_SwapWindow(w);
        if(bench && ms>=4500 && ms<13500){
            if(swap_count<swaps.size())swaps[swap_count++]={swap,monotonic_ns()};
            else swap_overflow=true;
        }
        if(event>=0 && !video_marks[event]) video_marks[event]=swap;
        SDL_PumpEvents(); std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    if(bench){
        for(unsigned i=0;i<swap_count;++i)
            printf("BENCH_SWAP %llu %llu\n",(unsigned long long)swaps[i].begin,(unsigned long long)swaps[i].end);
    }
    done=true;if(paced.joinable())paced.join();
    SDL_CloseAudioDevice(dev);
    producer_trace.dump("producer");
    if(calibrating) {
        for(unsigned i=0;i<gap_count;++i){
            const auto &g=gaps[i];
            printf("PCM_GAP %llu %llu %d %d\n",(unsigned long long)g.begin,(unsigned long long)g.end,int(g.unsafe),g.reason);
        }
        printf("PCM_RECOVERY gaps=%u skipped_frames=%llu unsafe=%u\n",gap_count,(unsigned long long)skipped,unsafe_count);
        if(interleaved_delay)for(unsigned i=0;i<events.size();++i)printf("SOURCE_DELAY %u %llu\n",i+1,(unsigned long long)(event_delay(i)/1000000));
        for(unsigned i=0;i<events.size();++i)
            printf("SOURCE_EVENT %u %llu %llu\n",i+1,(unsigned long long)video_marks[i],(unsigned long long)audio_marks[i]);
    }
    appbridge_pcm_close(bridge); SDL_GL_DeleteContext(ctx);SDL_DestroyWindow(w);SDL_Quit();
    if(bench && swap_overflow){fprintf(stderr,"Swap trace overflow\n");return 8;}
    if(audio_failure){fprintf(stderr,"Paced PCM failure: reason=%d frame=%llu late_ns=%llu (1=sleep, 2=deadline, 3=send)\n",audio_failure,(unsigned long long)failure_frame,(unsigned long long)failure_late_ns);return 7;}
}
