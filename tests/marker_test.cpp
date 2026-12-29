#include "appbridge/marker.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();}}while(0)
int main(){
    using namespace appbridge::marker;
    for(unsigned id=1;id<=8;++id){
        auto bits=visual_code(id);
        CHECK(visual_id(bits)==id);
        for(unsigned i=0;i<8;++i) CHECK(!visual_id(bits^(1u<<i)));
        std::array<float,window> x{};
        for(unsigned i=0;i<window;++i) x[i]=wave(id,i+113);
        CHECK(audio_id(x.data())==id);
        for(auto &v:x)v*=.2f;
        CHECK(audio_id(x.data())==id);
    }
    std::array<float,window> x{};
    CHECK(!audio_id(x.data()));
    for(unsigned i=0;i<window;++i)x[i]=.08f*std::sin(2*pi*440*i/rate);
    CHECK(!audio_id(x.data()));
    for(unsigned i=0;i<window;++i)x[i]=.06f*(std::sin(2*pi*600*i/rate)+std::sin(2*pi*1800*i/rate));
    CHECK(!audio_id(x.data())); // invalid complementary frequency pair
    puts("Marker identity, single-bit corruption and audio rejection passed");
}
