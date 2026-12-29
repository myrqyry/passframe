#pragma once
#include <cstdint>
namespace appbridge::pacing {
constexpr uint64_t rate=48000,block=256,limit_ns=20000000;
constexpr uint64_t ns(uint64_t frame) noexcept {
    return frame/rate*1000000000ull+(frame%rate)*1000000000ull/rate;
}
// Nominal generated-sample clock for diagnostics. Callback arrival is
// not a playback clock; retain its observation separately.
struct SampleClock {
    uint64_t anchor=0,frames=0;
    bool started=false;
    uint64_t next(uint64_t observed,uint64_t count) noexcept {
        if(!started){anchor=observed;started=true;}
        const auto stamp=anchor+ns(frames);
        frames+=count;
        return stamp;
    }
};
// Select the next block boundary at or after now; never resend expired blocks.
constexpr uint64_t resume_frame(uint64_t epoch,uint64_t frame,uint64_t now) noexcept {
    if(now<epoch || now-epoch<=ns(frame) || now-epoch-ns(frame)<=limit_ns)return frame;
    const auto elapsed=now-epoch;
    const auto samples=elapsed/1000000000ull*rate+((elapsed%1000000000ull)*rate+999999999ull)/1000000000ull;
    return (samples+block-1)/block*block;
}
constexpr bool overlaps(uint64_t a,uint64_t b,uint64_t c,uint64_t d) noexcept {
    return a<d && c<b;
}
}
