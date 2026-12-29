#include "appbridge/sender.h"
#include "appbridge/pcm.h"
#include "appbridge/audio_trace.h"
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <chrono>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %s\n",#x);std::abort();}}while(0)
int main() {
    char dir[]="/tmp/appbridge-pcm-test-XXXXXX";
    CHECK(mkdtemp(dir));
    CHECK(setenv("XDG_RUNTIME_DIR",dir,1)==0);
    CHECK(appbridge_pcm_open("test")<0);
    CHECK(appbridge_pcm_open("../escape")<0);
    sockaddr_un addr{};addr.sun_family=AF_UNIX;
    std::string path=std::string(dir)+"/appbridge-test.sock";
    memcpy(addr.sun_path,path.c_str(),path.size()+1);
    auto receiver=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    CHECK(receiver>=0);
    CHECK(bind(receiver,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0);
    auto sender=appbridge_pcm_open("test");CHECK(sender>=0);
    float pcm[512]{};pcm[1]=.25f;
    CHECK(!appbridge_pcm_send(sender,pcm,0,1));
    CHECK(appbridge_pcm_send(sender,pcm,256,1));
    appbridge::Packet packet{};
    auto n=recv(receiver,&packet,sizeof(packet),MSG_DONTWAIT);
    CHECK(n>0 && appbridge::validate(packet,size_t(n)) && packet.samples[1]==.25f);
    timespec clock{};CHECK(clock_gettime(CLOCK_MONOTONIC,&clock)==0);
    uint64_t callback=uint64_t(clock.tv_sec)*1000000000+uint64_t(clock.tv_nsec);
    CHECK(appbridge_pcm_send_rate_traced(sender,pcm,32,callback,48000,callback));
    unsigned char tracebuf[sizeof(appbridge::Packet)+sizeof(appbridge::AudioTraceTrailer)]{};
    n=recv(receiver,tracebuf,sizeof(tracebuf),MSG_DONTWAIT);
    CHECK(n==ssize_t(appbridge::header_size+32*2*sizeof(float)+sizeof(appbridge::AudioTraceTrailer)));
    appbridge::AudioTraceTrailer trailer{};
    std::memcpy(&trailer,tracebuf+n-sizeof(trailer),sizeof(trailer));
    CHECK(clock_gettime(CLOCK_MONOTONIC,&clock)==0);
    CHECK(appbridge::valid_audio_trace(trailer,uint64_t(clock.tv_sec)*1000000000+uint64_t(clock.tv_nsec)));
    CHECK(trailer.callback_ns==callback);
    std::memcpy(&packet,tracebuf,n-sizeof(trailer));
    CHECK(appbridge::validate(packet,size_t(n)-sizeof(trailer)));
    CHECK(!appbridge::validate(packet,size_t(n)));
    // Traced packets preserve the PCM payload; ordinary APB1 doesn't accept suffixes.
    CHECK(packet.frames==32 && packet.samples[1]==.25f);
    // With no reader the bounded kernel queue must refuse new packets, not wait.
    unsigned drops=0;
    auto start=std::chrono::steady_clock::now();
    for(unsigned i=0;i<4096;++i) drops+=!appbridge_pcm_send(sender,pcm,256,i+2);
    CHECK(drops>0);
    CHECK(std::chrono::steady_clock::now()-start<std::chrono::seconds(2));
    close(receiver);unlink(path.c_str());
    CHECK(!appbridge_pcm_send(sender,pcm,256,5000));
    appbridge_pcm_close(sender);rmdir(dir);
    puts("PCM sender: valid datagram, queue saturation and disconnect passed");
}
