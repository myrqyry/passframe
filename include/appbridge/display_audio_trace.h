#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
// Diagnostic-only single-writer trace. No allocation, I/O or locking on callbacks.
struct DisplayAudioTrace {
    struct Block {uint64_t ts, observed; unsigned frames, zeros; float peak;};
    std::array<Block,8192> blocks{};
    unsigned count=0, overflow=0;
    bool enabled=false;
    void feed(const float *p,unsigned frames,unsigned stride,uint64_t ts,uint64_t observed) noexcept {
        if(!enabled || !p || !frames)return;
        if(count==blocks.size()){++overflow;return;}
        unsigned zeros=0;float peak=0;
        for(unsigned i=0;i<frames;++i){
            const float x=p[i*stride];zeros+=x==0;
            if(std::abs(x)>peak)peak=std::abs(x);
        }
        blocks[count++]={ts,observed,frames,zeros,peak};
    }
    void dump(const char *tag) const {
        if(!enabled)return;
        for(unsigned i=0;i<count;++i){
            const auto &b=blocks[i];
            printf("DISPLAY_AUDIO_BLOCK %s %llu %llu %u %u %.8g\n",tag,
                (unsigned long long)b.ts,(unsigned long long)b.observed,b.frames,b.zeros,double(b.peak));
        }
        printf("DISPLAY_AUDIO_TRACE %s %u %u\n",tag,count,overflow);
    }
};
