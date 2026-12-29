#pragma once
#include "pcm.h"
#include <cmath>
namespace appbridge {
// Receive-side freshness policy, no extra buffering or clock rewriting.
// v1/v2 producers estimate generation time, not a hardware sample position.
class PcmRecovery {
public:
    struct Stats { uint64_t stale=0, recoveries=0, invalid=0, malformed=0, order=0, future=0, nonfinite=0; };
    static constexpr uint64_t max_age_ns=50000000, gap_ns=12000000;
    const Stats &stats() const noexcept {return counts;}
    bool accept(Packet &p,size_t bytes,uint64_t now) noexcept {
        if(!validate(p,bytes)){++counts.invalid;++counts.malformed;return false;}
        if(p.timestamp_ns<=last){++counts.invalid;++counts.order;return false;}
        if(p.timestamp_ns>now && p.timestamp_ns-now>100000000){
            ++counts.invalid;++counts.future;return false;
        }
        for(unsigned i=0;i<p.frames*channels;++i)
            if(!std::isfinite(p.samples[i])){++counts.invalid;++counts.nonfinite;return false;}
        const unsigned hz=sample_rate(p);
        const uint64_t duration=uint64_t(p.frames)*1000000000ull/hz;
        if(p.timestamp_ns<=now && now-p.timestamp_ns>duration+max_age_ns){
            ++counts.stale;pending=true;return false;
        }
        const bool gap=last && p.timestamp_ns>end && p.timestamp_ns-end>gap_ns;
        if(pending || gap || (last && hz!=previous_rate)){
            ++counts.recoveries;fade_total=(hz+250)/500;fade_position=0;pending=false;
        }
        // Apply only on resumed capture, never the application's mixer.
        // Preserve packet timing and count. No extra lookahead or latency.
        for(unsigned i=0;i<p.frames && fade_position<fade_total;++i,++fade_position){
            const float gain=float(.5-.5*std::cos(3.14159265358979323846*fade_position/(fade_total-1)));
            for(unsigned ch=0;ch<channels;++ch)p.samples[i*channels+ch]*=gain;
        }
        last=p.timestamp_ns;end=last+duration;previous_rate=hz;
        return true;
    }
private:
    uint64_t last=0,end=0;
    unsigned previous_rate=0,fade_total=0,fade_position=0;
    bool pending=false;
    Stats counts{};
};
}
