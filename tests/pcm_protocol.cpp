#include "appbridge/pcm.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
int main() {
    using namespace appbridge;
    Packet p{};
    float data[4]={.25f,-.25f,.5f,-.5f};
    CHECK(encode(p,data,2,123456789)==header_size+sizeof(data));
    CHECK(validate(p,header_size+sizeof(data)));
    CHECK(p.frames==2 && p.timestamp_ns==123456789 && p.samples[3]==-.5f);
    CHECK(!validate(p,header_size+sizeof(data)-1));
    CHECK(!validate(p,header_size+sizeof(data)+1));
    CHECK(encode_rate(p,data,2,123456789,44100)==header_size+sizeof(data));
    CHECK(validate(p,header_size+sizeof(data)));
    CHECK(sample_rate(p)==44100);
    CHECK(!encode_rate(p,data,2,123456789,32000));
    p.version=99;
    CHECK(!validate(p,header_size+sizeof(data)));
    CHECK(!encode(p,data,0,1));
    CHECK(!encode(p,data,max_frames+1,1));
    CHECK(!encode(p,data,2,0));
    CHECK(!valid_bus("../x"));
    CHECK(!valid_bus(""));
    CHECK(valid_bus("hitsounds-2"));
    CHECK(!valid_bus("bad name"));
    CHECK(!valid_bus("abcdefghijklmnopqrstuvwxyz1234567890"));
    CHECK(!timestamp_ok(100,100,100));
    CHECK(timestamp_ok(1000,1000,900));
    CHECK(!timestamp_ok(1,1000000000,0));
    CHECK(!timestamp_ok(200000000,1,0));
    puts("PCM protocol passed");
}
