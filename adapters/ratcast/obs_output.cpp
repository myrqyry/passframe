// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit experimental loopback output. No discovery or public bind.
#include <obs-module.h>
#include "appbridge/ratcast_packet_queue.h"
#include <cstdlib>
#include <ratcast/ratcast.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}
#include <algorithm>
#include <array>
#include <new>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
namespace {
using namespace std::chrono_literals;
constexpr size_t slots=64, max_packet=128*1024;
struct Packet {
    std::array<uint8_t,max_packet> data;
    size_t size=0;
    uint64_t sequence=0;
    int64_t pts=0,dts=0,sys_dts_us=0;
    AVRational timebase{};
    bool video=false,key=false;
};
struct Session {
    appbridge::ratcast::PacketQueue<Packet,slots> queue;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> failed{false},stop{false},ready{false},armed{false};
    std::atomic<uint64_t> bytes{0}, submitted{0};
    std::atomic<bool> peer_left{false};
    bool keep_available=false;
    std::atomic<int> dropped{0};
    std::atomic<const char*> failure_reason{nullptr};
    std::vector<uint8_t> vextra,aextra;
    unsigned width=0,height=0;
    ratcast_t media=nullptr;
    uint64_t number=0;
    void fail(const char* reason){
        const char* expected=nullptr;failure_reason.compare_exchange_strong(expected,reason);
        failed=true;
    }
    void enqueue(const encoder_packet* p){
        if(stop||failed)return;
        if(!p || !p->data || !p->size || p->size>max_packet ||
           p->timebase_num<=0 || p->timebase_den<=0 ||
           (p->type!=OBS_ENCODER_VIDEO && p->type!=OBS_ENCODER_AUDIO) ||
           (p->type==OBS_ENCODER_AUDIO && p->track_idx!=0)){
            ++dropped;fail("invalid encoded packet");return;
        }
        // OBS serializes encoded A/V callbacks under its interleaver lock.
        // A worker copying a different slot cannot cause a false overflow.
        using appbridge::ratcast::PushResult;
        const auto result=queue.push([&](Packet& q){
            std::memcpy(q.data.data(),p->data,p->size);q.size=p->size;
            q.sequence=++submitted;q.pts=p->pts;q.dts=p->dts;q.sys_dts_us=p->sys_dts_usec;q.timebase={p->timebase_num,p->timebase_den};
            q.video=p->type==OBS_ENCODER_VIDEO;q.key=p->keyframe;
        });
        if(result==PushResult::full){++dropped;fail("encoded packet queue full");}
        else if(result==PushResult::busy){++dropped;fail("concurrent encoded packet producer");}
    }
    bool pop(Packet& p){
        const auto deadline=std::chrono::steady_clock::now()+20ms;
        do{
            if(failed)return false;
            if(queue.pop([&](const Packet& q){
                p.size=q.size;p.sequence=q.sequence;p.pts=q.pts;p.dts=q.dts;p.sys_dts_us=q.sys_dts_us;p.timebase=q.timebase;p.video=q.video;p.key=q.key;
                std::memcpy(p.data.data(),q.data.data(),q.size);
            }))return true;
            if(queue.drained())return false;
            // Poll on the worker only; the encoder callback never waits or
            // touches a condition variable. Avoid a lost wakeup on close.
            std::this_thread::sleep_for(1ms);
        }while(std::chrono::steady_clock::now()<deadline);
        return false;
    }
    static void disconnected(void* p,const char*,rats_close_reason_t){
        static_cast<Session*>(p)->peer_left=true;
    }
    static int write(void* p,uint8_t* data,int size){
        auto& self=*static_cast<Session*>(p);
        if(self.failed||size<=0||size%188)return AVERROR(EIO);
        for(int pos=0;pos<size;){
            int n=std::min<int>(RATCAST_DATA_FRAME_SIZE,size-pos);
            ratcast_frame_t frame{};frame.stream=1;frame.number=self.number++;
            frame.capture_time_us=ratcast_now_us();frame.keyframe=1;frame.data=data+pos;frame.size=n;
            if(ratcast_send_frame(self.media,&frame)!=RATCAST_OK){self.fail("Ratcast frame send failed");return AVERROR(EIO);}
            self.bytes+=n;pos+=n;
        }
        return size;
    }
};
struct Mux {
    AVFormatContext* fmt=nullptr;
    AVIOContext* io=nullptr;
    AVPacket* packet=av_packet_alloc();
    AVStream* video=nullptr;
    AVStream* audio=nullptr;
    bool started=false;
    ~Mux(){
        av_packet_free(&packet);avformat_free_context(fmt);
        if(io){av_freep(&io->buffer);avio_context_free(&io);}
    }
    static bool extra(AVCodecParameters* p,const std::vector<uint8_t>& bytes){
        if(bytes.empty()||bytes.size()>65536)return false;
        p->extradata=static_cast<uint8_t*>(av_mallocz(bytes.size()+AV_INPUT_BUFFER_PADDING_SIZE));
        if(!p->extradata)return false;
        std::memcpy(p->extradata,bytes.data(),bytes.size());p->extradata_size=bytes.size();return true;
    }
    bool open(Session& s){
        if(avformat_alloc_output_context2(&fmt,nullptr,"mpegts",nullptr)<0||!fmt||!packet)return false;
        auto* buffer=static_cast<uint8_t*>(av_malloc(RATCAST_DATA_FRAME_SIZE));
        if(!buffer)return false;
        io=avio_alloc_context(buffer,RATCAST_DATA_FRAME_SIZE,1,&s,nullptr,Session::write,nullptr);
        if(!io){av_free(buffer);return false;}
        fmt->pb=io;fmt->flags|=AVFMT_FLAG_CUSTOM_IO|AVFMT_FLAG_FLUSH_PACKETS;
        fmt->max_interleave_delta=100000;
        video=avformat_new_stream(fmt,nullptr);audio=avformat_new_stream(fmt,nullptr);
        if(!video||!audio)return false;
        video->time_base={1,90000};audio->time_base={1,48000};
        auto* v=video->codecpar;v->codec_type=AVMEDIA_TYPE_VIDEO;v->codec_id=AV_CODEC_ID_H264;
        v->width=s.width;v->height=s.height;
        auto* a=audio->codecpar;a->codec_type=AVMEDIA_TYPE_AUDIO;a->codec_id=AV_CODEC_ID_AAC;
        a->sample_rate=48000;av_channel_layout_default(&a->ch_layout,2);
        if(!extra(v,s.vextra)||!extra(a,s.aextra))return false;
        started=avformat_write_header(fmt,nullptr)>=0;return started;
    }
    bool push(const Packet& p,int64_t origin){
        auto* stream=p.video?video:audio;
        int64_t dts=av_rescale_q(p.dts,p.timebase,AVRational{1,1000000});
        int64_t pts=av_rescale_q(p.pts,p.timebase,AVRational{1,1000000});
        if(dts==AV_NOPTS_VALUE||pts==AV_NOPTS_VALUE)return false;
        if(dts<origin)return true;
        if(pts<origin || static_cast<uint64_t>(dts)-static_cast<uint64_t>(origin)>86400000000ull ||
           static_cast<uint64_t>(pts)-static_cast<uint64_t>(origin)>86400000000ull)return false;
        if(av_new_packet(packet,p.size)<0)return false;
        std::memcpy(packet->data,p.data.data(),p.size);
        packet->stream_index=stream->index;
        packet->pts=av_rescale_q(pts-origin,AVRational{1,1000000},stream->time_base);
        packet->dts=av_rescale_q(dts-origin,AVRational{1,1000000},stream->time_base);
        if(!p.video)packet->duration=av_rescale_q(1024,AVRational{1,48000},stream->time_base);
        if(p.key||!p.video)packet->flags|=AV_PKT_FLAG_KEY;
        int rc=av_interleaved_write_frame(fmt,packet);av_packet_unref(packet);
        return rc>=0 && !io->error;
    }
    bool finish(){
        if(!started)return true;
        const int rc=av_write_trailer(fmt);avio_flush(io);started=false;
        return rc>=0 && !io->error;
    }
};
struct Output {
    obs_output_t* output;
    std::unique_ptr<Session> session;
    std::thread worker;
    explicit Output(obs_output_t* o):output(o){}
    ~Output(){shutdown();}
    void request_stop(){
        if(session){session->queue.close();{std::lock_guard<std::mutex> lock(session->mutex);session->stop=true;}session->wake.notify_all();}
    }
    void shutdown(){
        request_stop();
        if(worker.joinable())worker.join();
    }
    static bool extra(obs_encoder_t* e,std::vector<uint8_t>& out){
        uint8_t* p=nullptr;size_t size=0;
        if(!obs_encoder_get_extra_data(e,&p,&size)||!p||!size||size>65536)return false;
        out.assign(p,p+size);return true;
    }
    void run(Session& s,int port){
        rats_config_t cfg{};cfg.protocol="appbridge-media-test/1";cfg.bind_address="127.0.0.1";
        cfg.listen_port=port;cfg.disable_network_monitor=1;
        rats_t node=rats_create(&cfg);
        ratcast_stream_t desc{};desc.id=1;desc.codec=RATCAST_CODEC_MPEG_TS;desc.lifetime_us=500000;desc.label="appbridge-test";
        if(!node || ratcast_attach(node,nullptr,nullptr,&s.media)!=RATCAST_OK ||
           ratcast_add_stream(s.media,&desc,nullptr)!=RATCAST_OK ||
           (s.keep_available && rats_on_peer_disconnected(node,Session::disconnected,&s)!=RATS_OK) || rats_start(node)!=RATS_OK ||
           rats_listen_port(node)!=port){s.fail("Ratcast node startup failed");if(node)rats_destroy(node);return;}
        s.ready=true;s.wake.notify_all();
        // Capture start owns the transition to armed; no terminal signal
        // is emitted for a failed start before libobs accepts capture.
        {
            std::unique_lock<std::mutex> lock(s.mutex);
            s.wake.wait(lock,[&]{return s.armed||s.stop;});
        }
        {
            auto mux=std::make_unique<Mux>();Packet p;int64_t origin=AV_NOPTS_VALUE;
            bool awaiting_fresh=false, viewer_seen=false;
            uint64_t cutoff=0;
            unsigned generations=0;
            const bool trace=std::getenv("APPBRIDGE_RATCAST_TRACE") && std::strcmp(std::getenv("APPBRIDGE_RATCAST_TRACE"),"1")==0;
            bool traced_v=false,traced_a=false;
            while(!s.failed){
                const bool got=s.pop(p);
                if(!got && s.stop){if(s.queue.drained())break;continue;}
                ratcast_outgoing_stats_t stats{};
                if(ratcast_outgoing_stats(s.media,1,&stats)!=RATCAST_OK){s.fail("Ratcast outgoing stats failed");break;}
                const bool left=s.peer_left.exchange(false);
                // The byte-stream receiver expects frame numbering from zero.
                // Never splice a new subscriber into an existing MPEG-TS mux.
                if(s.keep_available && mux->started && (!stats.subscribers||left)){
                    mux=std::make_unique<Mux>(); // discard old mux, no trailer to lost peer
                    ratcast_remove_stream(s.media,1);
                    s.number=0;
                    if(ratcast_add_stream(s.media,&desc,nullptr)!=RATCAST_OK){s.fail("Ratcast stream reannounce failed");break;}
                    awaiting_fresh=true;viewer_seen=false;
                    blog(LOG_INFO,"[appbridge-ratcast] retired sender generation; waiting for fresh viewer");
                    continue;
                }
                if(!stats.subscribers){
                    viewer_seen=false;
                    if(mux->started){s.fail("viewer disconnected");break;}
                    continue;
                }
                if(awaiting_fresh && left)viewer_seen=false;
                // Experimental policy supports one viewer at a time.
                if(s.keep_available && stats.subscribers>1){s.fail("multiple simultaneous viewers");break;}
                if(awaiting_fresh&&!viewer_seen){
                    cutoff=s.submitted.load();viewer_seen=true;
                }
                if(!got || (awaiting_fresh && p.sequence<=cutoff))continue;
                if(!mux->started){
                    if(!p.video||!p.key)continue;
                    origin=av_rescale_q(p.dts,p.timebase,AVRational{1,1000000});
                    // NVENC publishes its sequence headers with the first
                    // encoded frame, not at encoder initialization. The
                    // queued keyframe establishes the worker handoff.
                    if(!extra(obs_output_get_video_encoder(output),s.vextra) ||
                       !extra(obs_output_get_audio_encoder(output,0),s.aextra)){
                        blog(LOG_WARNING,"[appbridge-ratcast] codec headers unavailable at first keyframe");
                        s.fail("codec headers unavailable");break;
                    }
                    if(!mux->open(s)){s.fail("MPEG-TS mux open failed");break;}
                    awaiting_fresh=false;
                    ++generations;
                    if(s.keep_available)blog(LOG_INFO,"[appbridge-ratcast] sender generation %u started on keyframe",generations);
                }
                if(trace && !(p.video?traced_v:traced_a)){
                    (p.video?traced_v:traced_a)=true;
                    blog(LOG_INFO,"RATCAST_STAGE_ENCODE %c %lld %lld %lld",
                        p.video?'V':'A',(long long)av_rescale_q(p.pts,p.timebase,AVRational{1,1000000}),
                        (long long)av_rescale_q(p.dts,p.timebase,AVRational{1,1000000}),(long long)p.sys_dts_us);
                }
                if(!mux->push(p,origin)){s.fail("MPEG-TS packet write failed");break;}
            }
            if(!s.failed){
                if(!mux->finish())s.fail("MPEG-TS trailer failed");
                else {std::this_thread::sleep_for(100ms);ratcast_remove_stream(s.media,1);}
            }
        }
        rats_destroy(node);
        if(s.failed){
            const char* reason=s.failure_reason.load();
            if(!reason)reason="Ratcast loopback transmission failed";
            blog(LOG_WARNING,"[appbridge-ratcast] output stopped transmitting: %s (dropped=%d)",reason,s.dropped.load());
            if(s.armed){
                obs_output_set_last_error(output,reason);
                obs_output_signal_stop(output,OBS_OUTPUT_ERROR);
            }
        }else if(s.armed)obs_output_end_data_capture(output);
    }
    bool start(){
        shutdown();
        obs_output_set_last_error(output,nullptr);
        auto* settings=obs_output_get_settings(output);auto port=obs_data_get_int(settings,"port");const bool keep_available=obs_data_get_bool(settings,"keep_available");obs_data_release(settings);
        if(port<=0||port>65535||!obs_output_can_begin_data_capture(output,0)||
           !obs_output_initialize_encoders(output,0))return false;
        auto* v=obs_output_get_video_encoder(output);auto* a=obs_output_get_audio_encoder(output,0);
        if(!v||!a||std::strcmp(obs_encoder_get_codec(v),"h264")||std::strcmp(obs_encoder_get_codec(a),"aac")||
           obs_encoder_get_sample_rate(a)!=48000)return false;
        auto* ai=audio_output_get_info(obs_get_audio());
        if(!ai||ai->speakers!=SPEAKERS_STEREO)return false;
        session=std::make_unique<Session>();auto& s=*session;
        s.keep_available=keep_available;
        s.width=obs_encoder_get_width(v);s.height=obs_encoder_get_height(v);
        if(!s.width||!s.height||s.width>1920||s.height>1080)return false;
        worker=std::thread([this,&s,port]{run(s,static_cast<int>(port));});
        const auto deadline=std::chrono::steady_clock::now()+2s;
        while(!s.ready&&!s.failed&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(1ms);
        if(!s.ready||s.failed||!obs_output_begin_data_capture(output,0)){
            // The failure string is a static literal, valid after retiring
            // the session. No terminal signal is emitted before capture.
            const char* reason=s.failure_reason.load();
            if(!reason)reason=s.ready?"OBS capture start failed":"Ratcast node startup timed out";
            shutdown();
            obs_output_set_last_error(output,reason);
            return false;
        }
        {std::lock_guard<std::mutex> lock(s.mutex);s.armed=true;}
        s.wake.notify_all();
        return true;
    }
};
const char* name(void*){return "AppBridge Ratcast output (Loopback experiment)";}
void* create(obs_data_t*,obs_output_t* o){return new(std::nothrow) Output(o);}
void destroy(void* p){delete static_cast<Output*>(p);}
bool start(void* p){auto& s=*static_cast<Output*>(p);try{return s.start();}catch(...){s.shutdown();return false;}}
// The worker is the sole terminal-signal owner. Do not join it from
// stop(), which may be invoked while a signal callback is being dispatched.
void stop(void* p,uint64_t){static_cast<Output*>(p)->request_stop();}
void packet(void* p,encoder_packet* q){auto& s=*static_cast<Output*>(p);if(s.session)s.session->enqueue(q);}
uint64_t bytes(void* p){auto& s=*static_cast<Output*>(p);return s.session?s.session->bytes.load():0;}
int dropped(void* p){auto& s=*static_cast<Output*>(p);return s.session?s.session->dropped.load():0;}
void defaults(obs_data_t* s){obs_data_set_default_int(s,"port",0);obs_data_set_default_bool(s,"keep_available",false);}
obs_properties_t* properties(void*){auto* p=obs_properties_create();obs_properties_add_int(p,"port","Loopback listen port",0,65535,1);obs_properties_add_bool(p,"keep_available","Keep output available after viewer leaves (one viewer)");return p;}
}
void register_ratcast_output(){
    obs_output_info i{};i.id="appbridge_ratcast_output";i.flags=OBS_OUTPUT_AV|OBS_OUTPUT_ENCODED;
    i.get_name=name;i.create=create;i.destroy=destroy;i.start=start;i.stop=stop;i.encoded_packet=packet;
    i.get_defaults=defaults;i.get_properties=properties;i.get_total_bytes=bytes;i.get_dropped_frames=dropped;
    i.encoded_video_codecs="h264";i.encoded_audio_codecs="aac";obs_register_output(&i);
}
