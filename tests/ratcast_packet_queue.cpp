#include "appbridge/ratcast_packet_queue.h"
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
using appbridge::ratcast::PacketQueue;
using appbridge::ratcast::PushResult;
int main(){
    PacketQueue<unsigned,2> q;
    auto push=[&](unsigned n){return q.push([&](unsigned& v){v=n;});};
    CHECK(push(1)==PushResult::ok);
    // A consumer holding a slot must not prevent writing the other slot.
    CHECK(q.pop([&](const unsigned& v){
        CHECK(v==1);CHECK(push(2)==PushResult::ok);
        CHECK(push(3)==PushResult::full);CHECK(v==1);
    }));
    CHECK(push(3)==PushResult::ok);
    CHECK(q.pop([](unsigned v){CHECK(v==2);}));
    CHECK(q.pop([](unsigned v){CHECK(v==3);}));
    CHECK(!q.pop([](unsigned){CHECK(false);}));
    // Closing during an in-flight producer copy must not lose that packet.
    CHECK(q.push([&](unsigned& v){CHECK(push(99)==PushResult::busy);q.close();CHECK(!q.drained());v=4;})==PushResult::ok);
    CHECK(push(5)==PushResult::closed);
    CHECK(!q.drained());
    CHECK(q.pop([](unsigned v){CHECK(v==4);}));
    CHECK(q.drained());
    PacketQueue<unsigned,64> concurrent;
    constexpr unsigned count=200000;
    std::thread producer([&]{
        for(unsigned i=0;i<count;++i){
            PushResult result;
            do{
                result=concurrent.push([&](unsigned& v){v=i;});
                if(result==PushResult::full)std::this_thread::yield();
            }while(result==PushResult::full);
            CHECK(result==PushResult::ok);
        }
        concurrent.close();
    });
    unsigned received=0;
    while(!concurrent.drained()){
        if(!concurrent.pop([&](unsigned v){CHECK(v==received);++received;}))std::this_thread::yield();
    }
    producer.join();CHECK(received==count);
    printf("RATCAST_QUEUE ordered=%u close_drain=1 independent_slots=1\n",received);
}
