#include "appbridge/ratcast_playout.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
using namespace appbridge::ratcast;
struct Frame {uint64_t stamp; unsigned id;};
int main(){
    Timeline<Frame> q(2,3);
    CHECK(q.empty());
    CHECK(q.size(true)==0 && q.size(false)==0);
    CHECK(q.push(true,{300,1}));
    CHECK(q.push(true,{400,2}));
    CHECK(!q.push(true,{500,3}));
    CHECK(q.size(true)==2 && q.size(false)==0);
    // Audio can enter even when the video queue is at its cap.
    CHECK(q.push(false,{100,4}));
    CHECK(q.push(false,{300,5}));
    CHECK(q.next()->id==4);
    CHECK(q.take().id==4);
    CHECK(q.next()->id==1); // video wins equal timestamps
    CHECK(q.take().id==1);
    CHECK(q.push(true,{500,3}));
    CHECK(q.take().id==5);
    CHECK(q.take().id==2);
    CHECK(q.take().id==3);
    CHECK(q.empty() && !q.next());
    CHECK(q.peak(true)==2 && q.peak(false)==2);
    CHECK(q.push(false,{600,6}));
    CHECK(q.push(false,{700,7}));
    CHECK(q.push(false,{800,8}));
    CHECK(!q.push(false,{900,9}));
    CHECK(q.push(true,{650,10}));
    CHECK(q.take().id==6 && q.take().id==10);
    CHECK(q.take().id==7 && q.take().id==8);
    CHECK(q.empty());
}
