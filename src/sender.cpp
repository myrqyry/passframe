#include "appbridge/sender.h"
#include "socket_path.hpp"
#include "appbridge/frame.h"
#include "appbridge/audio_trace.h"
#include <time.h>
#include <sys/socket.h>
extern "C" int appbridge_pcm_open(const char *bus) {
    sockaddr_un addr{};
    if(!bus || std::string_view(bus)=="frame-v1" || !appbridge::socket_address(bus,addr)) return -1;
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0) return -1;
    if(connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))<0) {close(fd);return -1;}
    return fd;
}
extern "C" void appbridge_pcm_close(int fd) {if(fd>=0) close(fd);}
extern "C" int appbridge_pcm_send(int fd,const float *samples,uint32_t frames,uint64_t ns) {
    return appbridge_pcm_send_rate(fd,samples,frames,ns,appbridge::rate);
}
extern "C" int appbridge_pcm_send_rate(int fd,const float *samples,uint32_t frames,uint64_t ns,uint32_t hz) {
    appbridge::Packet p;
    auto size=appbridge::encode_rate(p,samples,frames,ns,hz);
    return fd>=0 && size && send(fd,&p,size,MSG_DONTWAIT|MSG_NOSIGNAL)==ssize_t(size);
}

extern "C" int appbridge_pcm_send_rate_traced(int fd,const float *samples,uint32_t frames,uint64_t ns,uint32_t hz,uint64_t callback_ns) {
    appbridge::Packet p;
    auto size=appbridge::encode_rate(p,samples,frames,ns,hz);
    if(fd<0 || !size || !callback_ns)return 0;
    timespec now{};
    if(clock_gettime(CLOCK_MONOTONIC,&now)!=0)return 0;
    appbridge::AudioTraceTrailer t{appbridge::audio_trace_magic,0,callback_ns,
        uint64_t(now.tv_sec)*1000000000+uint64_t(now.tv_nsec)};
    if(callback_ns>t.send_ns)return 0;
    iovec iov[]={{&p,size},{&t,sizeof(t)}};
    msghdr msg{};msg.msg_iov=iov;msg.msg_iovlen=2;
    return sendmsg(fd,&msg,MSG_DONTWAIT|MSG_NOSIGNAL)==ssize_t(size+sizeof(t));
}
extern "C" int appbridge_frame_open(void) {
    // Distinct reserved telemetry endpoint; never route these packets to a PCM source.
    sockaddr_un addr{};
    if(!appbridge::socket_address("frame-v1",addr)) return -1;
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0) return -1;
    if(connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))<0) {close(fd);return -1;}
    return fd;
}
extern "C" int appbridge_frame_send(int fd,uint64_t sequence,uint64_t draw_ns,uint64_t swap_ns,uint64_t done_ns) {
    appbridge::FramePacket p{appbridge::frame_magic,1,sequence,draw_ns,swap_ns,done_ns};
    return fd>=0 && appbridge::valid_frame(p,sizeof(p))
        && send(fd,&p,sizeof(p),MSG_DONTWAIT|MSG_NOSIGNAL)==ssize_t(sizeof(p));
}
