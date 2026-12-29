#include "appbridge/pcm_recovery.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();}}while(0)
int main(){
 using namespace appbridge;
 constexpr uint64_t t=1000000000;
 float data[512];for(auto &v:data)v=.5f;
 Packet p{}; PcmRecovery r;
 auto feed=[&](unsigned frames,uint64_t ts,uint64_t now,unsigned rate=48000){
   auto n=encode_rate(p,data,frames,ts,rate);
   return r.accept(p,n,now);
 };
 CHECK(feed(256,t,t));CHECK(p.samples[0]==.5f);
 CHECK(feed(256,t+5333333,t+5333333));CHECK(p.samples[0]==.5f);
 CHECK(!feed(256,t+10666666,t+100000000)); // expired
 CHECK(!feed(256,t+5333333,t+100000000)); // duplicate
 CHECK(feed(32,t+100000000,t+100000000));
 CHECK(p.samples[0]==0 && p.samples[62]>.1f && p.samples[62]<.2f);
 CHECK(feed(64,t+100666666,t+100666666));
 CHECK(p.samples[0]>.1f && p.samples[126]==.5f);
 CHECK(feed(256,t+102000000,t+102000000));CHECK(p.samples[0]==.5f);
 CHECK(r.stats().stale==1 && r.stats().recoveries==1);
 CHECK(feed(256,t+200000000,t+200000000,44100));
 CHECK(p.samples[0]==0 && p.samples[174]==.5f && p.samples[175]==.5f);
 CHECK(r.stats().recoveries==2);
 CHECK(!feed(256,t+400000000,t+200000000)); // future
 CHECK(r.stats().recoveries==2);
 // Small callback jitter is not a discontinuity and must not reshape audio.
 CHECK(feed(256,t+207000000,t+207000000,44100));CHECK(p.samples[0]==.5f);
 // A packet with only its first sample aged >50ms is still useful when
 // the end of the block is within the budget. Invalid packets never arm fades.
 PcmRecovery boundary;
 CHECK(boundary.accept(p,encode_rate(p,data,256,t,48000),t+55000000));
 CHECK(p.samples[0]==.5f);
 CHECK(!boundary.accept(p,encode_rate(p,data,256,t+6000000,48000),t+62000000));
 CHECK(boundary.stats().stale==1);
 auto count=encode_rate(p,data,256,t+63000000,48000);
 p.samples[7]=std::numeric_limits<float>::quiet_NaN();
 CHECK(!boundary.accept(p,count,t+63000000));
 CHECK(boundary.stats().invalid==1);
 CHECK(boundary.accept(p,encode_rate(p,data,256,t+64000000,48000),t+64000000));
 CHECK(p.samples[0]==0 && p.samples[190]==.5f);
 CHECK(r.stats().order==1 && r.stats().future==1);
 CHECK(boundary.stats().nonfinite==1);
 CHECK(!boundary.accept(p,1,t+65000000));
 CHECK(boundary.stats().malformed==1);
 CHECK(boundary.stats().invalid==boundary.stats().nonfinite+boundary.stats().malformed+boundary.stats().future+boundary.stats().order);
 puts("PCM freshness, discontinuity and bounded stereo fade passed");
}
