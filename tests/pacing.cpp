#include "appbridge/pacing.h"
#include "appbridge/display_delay.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();} } while(0)
int main(){
    using namespace appbridge::pacing;
    constexpr uint64_t epoch=1000000000;
    CHECK(resume_frame(epoch,256,epoch+ns(256)+1000000)==256);
    CHECK(resume_frame(epoch,256,epoch+ns(256)+20000000)==256);
    auto next=resume_frame(epoch,256,epoch+ns(256)+75000000);
    CHECK(next>256 && next%block==0);
    CHECK(epoch+ns(next)>=epoch+ns(256)+75000000);
    CHECK(ns(next)-ns(next-block)<6000000);
    CHECK(epoch+ns(next-block)<epoch+ns(256)+75000000);
    CHECK(resume_frame(epoch,256,epoch-1)==256);
    CHECK(!overlaps(100,200,200,300));
    CHECK(overlaps(100,201,200,300));
    CHECK(overlaps(200,300,100,201));
    // Four 256-frame callbacks may arrive almost together once per
    // 1024-frame graph cycle. Generated samples must remain contiguous.
    SampleClock clock;
    CHECK(clock.next(epoch,256)==epoch);
    CHECK(clock.next(epoch+10000,256)==epoch+ns(256));
    CHECK(clock.next(epoch+20000,256)==epoch+ns(512));
    CHECK(clock.next(epoch+30000,256)==epoch+ns(768));
    CHECK(clock.next(epoch+ns(1024),1024)==epoch+ns(1024));
    CHECK(clock.next(epoch+ns(3072),256)==epoch+ns(2048));
    constexpr unsigned expected[8]={0,80,80,0,80,0,0,80};
    for(unsigned i=0;i<8;++i){
        CHECK(appbridge::display_delay::offset(i,750000000,false)==750000000);
        CHECK(appbridge::display_delay::offset(i,750000000,true)==uint64_t(expected[i])*1000000);
    }
    puts("Pacing recovery skips expired blocks without replay");
}
