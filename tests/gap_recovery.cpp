#include "appbridge/gap_recovery.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
int main(){
    constexpr uint64_t t=10000000000ULL;
    ab_gap_state s{};
    auto a=ab_gap_plan(&s,t,128,48000,1,true,false);
    CHECK(a.kind==AB_GAP_PASS && a.frames==0);
    auto b=ab_gap_plan(&s,t+5333333,128,48000,1,true,false);
    CHECK(b.kind==AB_GAP_SILENCE && b.frames==128 && b.timestamp==t+2666666);
    auto c=ab_gap_plan(&s,t+5333333,128,48000,1,true,true);
    CHECK(c.kind==AB_GAP_DUPLICATE_EMPTY);
    auto e=ab_gap_plan(&s,t+8000000,128,48000,1,true,false);
    CHECK(e.kind==AB_GAP_PASS);
    auto f=ab_gap_plan(&s,t+100000000,128,48000,1,true,false);
    CHECK(f.kind==AB_GAP_RESET);
    auto g=ab_gap_plan(&s,t+105333333,128,48000,2,true,false);
    CHECK(g.kind==AB_GAP_RESET);
    auto h=ab_gap_plan(&s,t+108000000,128,48000,2,false,false);
    CHECK(h.kind==AB_GAP_RESET && !s.valid);
    CHECK(ab_gap_plan(&s,t+110666666,128,48000,2,true,false).kind==AB_GAP_PASS);
    CHECK(ab_gap_plan(&s,t+110666666,128,48000,2,true,false).kind==AB_GAP_RESET);
    ab_gap_state x{};
    ab_gap_plan(&x,t,128,48000,1,true,false);
    CHECK(ab_gap_plan(&x,t+4000000,128,48000,1,true,false).kind==AB_GAP_SILENCE);
    ab_gap_state y{};
    ab_gap_plan(&y,t,128,48000,1,true,false);
    CHECK(ab_gap_plan(&y,t+4005000,128,48000,1,true,false).kind==AB_GAP_RESET);
}
