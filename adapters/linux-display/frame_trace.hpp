#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <util/platform.h>
// Separate worker and graphics-thread arrays. No allocation, mutex or
// I/O in the callbacks; dump after worker join and source retirement.
struct FrameTrace {
    struct In {uint64_t id;int64_t seq,pts;uint64_t arrival;};
    struct Copy {uint64_t id,start,converted,locked,submitted;};
    struct Publish {uint64_t id,stamp;};
    struct Render {uint64_t id,frame,wall;};
    std::array<In,8192> in{};
    std::array<Copy,8192> copy{};
    std::array<Publish,8192> pub{};
    std::array<Render,8192> render{};
    unsigned ni=0,nc=0,np=0,nr=0,worker_overflow=0,render_overflow=0;
    uint64_t latest=0,pending=0,front=0;
    template<class T,size_t N> static void add(std::array<T,N>& a,unsigned& n,unsigned& overflow,T r){
        if(n<N)a[n++]=r;else ++overflow;
    }
    static uint64_t now(){return os_gettime_ns();}
    void arrival(int64_t seq,int64_t pts){
        ++latest;add(in,ni,worker_overflow,In{latest,seq,pts,now()});
    }
    void submitted(uint64_t id,uint64_t start,uint64_t converted,uint64_t locked){
        pending=id;add(copy,nc,worker_overflow,Copy{pending,start,converted,locked,now()});
    }
    void published(){
        front=pending;add(pub,np,worker_overflow,Publish{front,now()});
    }
    void drawn(){
        if(front)add(render,nr,render_overflow,Render{front,obs_get_video_frame_time(),now()});
    }
    void dump() const {
        for(unsigned i=0;i<ni;++i){auto &r=in[i];printf("FRAME_IN %llu %lld %lld %llu\n",(unsigned long long)r.id,(long long)r.seq,(long long)r.pts,(unsigned long long)r.arrival);}
        for(unsigned i=0;i<nc;++i){auto &r=copy[i];printf("FRAME_COPY %llu %llu %llu %llu %llu\n",(unsigned long long)r.id,(unsigned long long)r.start,(unsigned long long)r.converted,(unsigned long long)r.locked,(unsigned long long)r.submitted);}
        for(unsigned i=0;i<np;++i){auto &r=pub[i];printf("FRAME_PUBLISH %llu %llu\n",(unsigned long long)r.id,(unsigned long long)r.stamp);}
        for(unsigned i=0;i<nr;++i){auto &r=render[i];printf("FRAME_RENDER %llu %llu %llu\n",(unsigned long long)r.id,(unsigned long long)r.frame,(unsigned long long)r.wall);}
        printf("FRAME_TRACE_END %u %u %u %u %u\n",ni,nc,np,nr,worker_overflow+render_overflow);
    }
};
