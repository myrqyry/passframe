#include "appbridge/queue_clock.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
int main(){
    constexpr uint64_t t=10000000000ULL;
    auto a=ab_queue_stamp(t+1000000,t,128,48000);
    auto b=ab_queue_stamp(t+40000000,t,128,48000);
    CHECK(a.valid && b.valid && a.timestamp==b.timestamp);
    CHECK(a.timestamp==t-2666666);
    auto c=ab_queue_stamp(t+60000000,t+8000000,128,48000);
    CHECK(c.valid && c.timestamp-a.timestamp==8000000);
    CHECK(!ab_queue_stamp(t,0,128,48000).valid);
    CHECK(!ab_queue_stamp(t,t+3000000,128,48000).valid);
    CHECK(!ab_queue_stamp(t,t-251000000,128,48000).valid);
    CHECK(!ab_queue_stamp(t,t,0,48000).valid);
    CHECK(!ab_queue_stamp(t,t,128,0).valid);
    CHECK(!ab_queue_stamp(t,t,48000,48000).valid);
    CHECK(!ab_queue_stamp(100,90,128,48000).valid);
}
