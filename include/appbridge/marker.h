#pragma once
#include <array>
#include <cmath>
#include <cstdint>
namespace appbridge::marker {
// Original calibration-only marker, deliberately small fixed ID space.
// Paired complementary nibble and two independent frequency indices.
constexpr unsigned rate=48000,window=960;
constexpr double pi=3.14159265358979323846;
inline unsigned visual_code(unsigned id){return id>=1 && id<=8 ? id|((15-id)<<4):0;}
inline unsigned visual_id(unsigned code){
    unsigned id=code&15;
    return code<=255 && id>=1 && id<=8 && (code>>4)==15-id?id:0;
}
inline double low(unsigned id){return 600+100*(id-1);}
inline double high(unsigned id){return 1800+100*(8-id);}
inline float wave(unsigned id,uint64_t sample){
    return id>=1 && id<=8 ? float(.04*(std::sin(2*pi*low(id)*sample/rate)+std::sin(2*pi*high(id)*sample/rate))):0.f;
}
inline double power(const float *samples,double freq){
    double c=2*std::cos(2*pi*freq/rate),s1=0,s2=0;
    for(unsigned i=0;i<window;++i){double s=samples[i]+c*s1-s2;s2=s1;s1=s;}
    return s1*s1+s2*s2-c*s1*s2;
}
inline unsigned audio_id(const float *samples){
    double energy=0;
    for(unsigned i=0;i<window;++i){if(!std::isfinite(samples[i]))return 0;energy+=double(samples[i])*samples[i];}
    if(energy<1e-6)return 0;
    unsigned lo=0,hi=0;double lp=0,hp=0,ls=0,hs=0;
    for(unsigned id=1;id<=8;++id){
        double p=power(samples,low(id)),q=power(samples,high(id));
        if(p>lp){ls=lp;lp=p;lo=id;}else if(p>ls)ls=p;
        if(q>hp){hs=hp;hp=q;hi=id;}else if(q>hs)hs=q;
    }
    return lo && lo==hi && lp>4*ls && hp>4*hs && lp>hp*.2 && hp>lp*.2
        && lp+hp>.35*window*energy?lo:0;
}
}
