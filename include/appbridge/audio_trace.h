#pragma once
#include "pcm.h"
#include <algorithm>
#include <array>
#include <cmath>
namespace appbridge {
// Explicit diagnostic-only suffix. Ordinary APB1 packets and APIs stay unchanged.
constexpr uint32_t audio_trace_magic=0x31545441; // ATT1
struct AudioTraceTrailer {
    uint32_t magic,reserved;
    uint64_t callback_ns,send_ns;
};
static_assert(sizeof(AudioTraceTrailer)==24);
inline bool valid_audio_trace(const AudioTraceTrailer &t,uint64_t receipt) noexcept {
    return t.magic==audio_trace_magic && !t.reserved && t.callback_ns &&
        t.callback_ns<=t.send_ns && t.send_ns<=receipt;
}
struct ToneEvent {uint64_t sample_ns,packet_ns,observed_ns;};
// Only for original isolated 1700 Hz test samples. Ten-ms nonoverlapping
// windows, no allocations, preserve threshold sample and observation separately.
struct ToneProbe {
    std::array<ToneEvent,256> events{};
    unsigned count=0,overflow=0;
    void feed(const float *data,unsigned frames,unsigned stride,unsigned rate,uint64_t ts,uint64_t observed) noexcept {
        if(!data || (rate!=44100 && rate!=48000))return;
        if(rate!=hz || (end && (ts>end?ts-end:end-ts)>12000000)){
            reset();active=false;hz=rate;
            coeff=2*std::cos(2*3.14159265358979323846*1700/rate);
        }
        for(unsigned i=0;i<frames;++i){
            double x=data[i*stride],z=x+coeff*z1-z2;
            z2=z1;z1=z;energy+=x*x;
            if(!candidate.sample_ns && std::abs(x)>.005)
                candidate={ts+uint64_t(i)*1000000000/rate,ts,observed};
            if(++used==rate/100){
                double power=z1*z1+z2*z2-coeff*z1*z2;
                bool hit=candidate.sample_ns && energy>1e-6 && power>.12*used*energy;
                if(hit && !active){
                    if(count<events.size())events[count++]=candidate;else ++overflow;
                }
                active=hit;reset();
            }
        }
        end=ts+uint64_t(frames)*1000000000/rate;
    }
private:
    unsigned hz=0,used=0;uint64_t end=0;
    double coeff=0,z1=0,z2=0,energy=0;
    bool active=false;ToneEvent candidate{};
    void reset() noexcept {used=0;z1=z2=energy=0;candidate={};}
};
}
