#include <obs-module.h>
#include <util/platform.h>
#include "pcm_endpoint.hpp"
#include "appbridge/pcm_recovery.h"
#include "appbridge/audio_trace.h"
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <cmath>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <new>
OBS_DECLARE_MODULE()
namespace {
struct Source {
    obs_source_t *source;
    appbridge::PcmEndpoint endpoint;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::string bus;
    void shutdown() {
        stop.store(true);
        if(worker.joinable()) worker.join();
        endpoint.close();
    }
    ~Source(){shutdown();}
    void run() {
        appbridge::PcmRecovery recovery;
        const bool trace=getenv("APPBRIDGE_TEST_AUDIO_TRACE") && std::string_view(getenv("APPBRIDGE_TEST_AUDIO_TRACE"))=="1";
        struct TraceRow {uint64_t sample,callback,send,receipt;unsigned frames,rate;};
        std::vector<TraceRow> rows;
        constexpr size_t trace_limit=32768;
        unsigned trace_missing=0,trace_overflow=0;
        appbridge::ToneProbe tone;
        if(trace)rows.reserve(trace_limit);
        const int fd=endpoint.fd();
        pollfd pfd{fd,POLLIN,0};
        while(!stop.load()) {
            if(poll(&pfd,1,20)<=0) continue;
            struct Wire {appbridge::Packet packet;appbridge::AudioTraceTrailer suffix;};
            Wire wire{};
            auto &packet=wire.packet;
            auto bytes=recv(fd,&wire,trace?sizeof(wire):sizeof(packet),MSG_TRUNC|MSG_DONTWAIT);
            if(bytes<0)continue;
            const uint64_t received=os_gettime_ns();
            appbridge::AudioTraceTrailer stamp{};
            bool traced=false;
            if(trace && size_t(bytes)<=sizeof(wire) && size_t(bytes)>sizeof(stamp) &&
               appbridge::validate(packet,size_t(bytes)-sizeof(stamp))){
                std::memcpy(&stamp,reinterpret_cast<const unsigned char*>(&wire)+bytes-sizeof(stamp),sizeof(stamp));
                if(appbridge::valid_audio_trace(stamp,received)){
                    bytes-=sizeof(stamp);traced=true;
                }
            }
            if(!recovery.accept(packet,size_t(bytes),received))continue;
            if(trace){
                if(!traced)++trace_missing;
                else if(rows.size()<trace_limit)rows.push_back({packet.timestamp_ns,stamp.callback_ns,stamp.send_ns,received,packet.frames,appbridge::sample_rate(packet)});
                else ++trace_overflow;
                if(bus=="effects")tone.feed(packet.samples,packet.frames,2,appbridge::sample_rate(packet),packet.timestamp_ns,received);
            }
            obs_source_audio audio{};
            audio.data[0]=reinterpret_cast<const uint8_t*>(packet.samples);
            audio.frames=packet.frames; audio.speakers=SPEAKERS_STEREO;
            audio.format=AUDIO_FORMAT_FLOAT; audio.samples_per_sec=appbridge::sample_rate(packet);
            audio.timestamp=packet.timestamp_ns;
            obs_source_output_audio(source,&audio);
        }
        if(trace){
            for(const auto &r:rows)
                printf("AUDIO_PACKET %s %llu %llu %llu %llu %u %u\n",bus.c_str(),(unsigned long long)r.sample,
                    (unsigned long long)r.callback,(unsigned long long)r.send,(unsigned long long)r.receipt,r.frames,r.rate);
            for(unsigned i=0;i<tone.count;++i){const auto &e=tone.events[i];
                printf("AUDIO_ONSET input %llu %llu %llu\n",(unsigned long long)e.sample_ns,(unsigned long long)e.packet_ns,(unsigned long long)e.observed_ns);}
            printf("AUDIO_TRACE_SUMMARY %s %zu %u %u %u\n",bus.c_str(),rows.size(),trace_missing,trace_overflow,tone.overflow);
        }
        const auto &stats=recovery.stats();
        if(stats.stale || stats.recoveries || stats.invalid)
            blog(LOG_INFO,"[appbridge] PCM recovery bus=%s stale=%llu gaps=%llu invalid=%llu malformed=%llu order=%llu future=%llu nonfinite=%llu",bus.c_str(),
                (unsigned long long)stats.stale,(unsigned long long)stats.recoveries,(unsigned long long)stats.invalid,
                (unsigned long long)stats.malformed,(unsigned long long)stats.order,
                (unsigned long long)stats.future,(unsigned long long)stats.nonfinite);
    }
    bool start(const char *bus) {
        if(!endpoint.open(bus)) return false;
        stop.store(false);
        try {worker=std::thread([this]{run();});}
        catch(...) {shutdown();return false;}
        return true;
    }
};
const char *name(void*) {return "AppBridge PCM Audio";}
void *create(obs_data_t *settings,obs_source_t *obs) {
    auto *s=new(std::nothrow) Source;
    if(!s) return nullptr;
    s->source=obs;
    s->bus=obs_data_get_string(settings,"bus");
    if(!s->start(s->bus.c_str()))
        blog(LOG_ERROR,"[appbridge] Cannot bind PCM bus; use a unique valid bus in a private runtime directory");
    return s;
}
void update(void *opaque,obs_data_t *settings) {
    auto *s=static_cast<Source*>(opaque);
    std::string next=obs_data_get_string(settings,"bus");
    if(next==s->bus && s->endpoint.fd()>=0) return;
    s->shutdown();s->bus=next;
    if(!s->start(s->bus.c_str())) blog(LOG_ERROR,"[appbridge] Cannot bind PCM bus %s",s->bus.c_str());
}
void destroy(void *opaque) {delete static_cast<Source*>(opaque);}
void defaults(obs_data_t *settings){obs_data_set_default_string(settings,"bus","main");}
obs_properties_t *properties(void*) {
    auto *p=obs_properties_create();
    obs_properties_add_text(p,"bus","Bus name",OBS_TEXT_DEFAULT);
    return p;
}
}
bool obs_module_load() {
    obs_source_info i{};
    i.id="appbridge_pcm";i.type=OBS_SOURCE_TYPE_INPUT;i.output_flags=OBS_SOURCE_AUDIO;
    i.get_name=name;i.create=create;i.destroy=destroy;i.get_defaults=defaults;i.get_properties=properties;i.update=update;
    obs_register_source(&i);return true;
}
