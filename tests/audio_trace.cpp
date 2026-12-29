#include "appbridge/audio_trace.h"
#include <cstdlib>
#include <cstdio>
#include <cmath>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();}}while(0)
int main(){
    using namespace appbridge;
    constexpr uint64_t base=1000000000;
    for(unsigned hz:{44100u,48000u}){
        ToneProbe p;
        float pcm[512]{};
        for(unsigned pos=0;pos<hz/2;pos+=256){
            unsigned n=std::min(256u,hz/2-pos);
            for(unsigned i=0;i<n;++i){
                unsigned f=pos+i;
                float v=(f>=hz/10 && f<hz/10+hz*35/1000) || (f>=hz/4 && f<hz/4+hz*35/1000)
                    ?.2f*std::sin(2*3.141592653589793*1700*f/hz):0.f;
                pcm[i*2]=pcm[i*2+1]=v;
            }
            uint64_t ts=base+uint64_t(pos)*1000000000/hz;
            p.feed(pcm,n,2,hz,ts,ts+1000000);
        }
        CHECK(p.count==2 && !p.overflow);
        CHECK(std::llabs((long long)p.events[0].sample_ns-(long long)(base+100000000))<10000000);
        CHECK(std::llabs((long long)p.events[1].sample_ns-(long long)(base+250000000))<10000000);
        CHECK(p.events[0].observed_ns>=p.events[0].packet_ns);
    }
    Packet p{};float data[512]{};
    auto n=encode_rate(p,data,32,base,48000);
    AudioTraceTrailer t{audio_trace_magic,0,base-100,base};
    CHECK(valid_audio_trace(t,base+10));
    CHECK(!valid_audio_trace(t,base-10));
    CHECK(validate(p,n));
    CHECK(!validate(p,n+sizeof(t)));
    puts("Tone onset and diagnostic trailer validation passed");
}
