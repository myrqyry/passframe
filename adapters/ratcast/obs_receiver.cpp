// SPDX-License-Identifier: GPL-3.0-or-later
// Experimental explicit loopback receiver. No discovery or external listener.
#include <obs-module.h>
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
#include "gpu_receiver.hpp"
#else
namespace appbridge::ratcast {class GpuReceiver;}
#endif
#include "appbridge/marker.h"
#include "appbridge/ratcast_playout.h"
#include <cstdlib>
#include <util/platform.h>
#include <ratcast/ratcast.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <memory>
#include <new>
#include <thread>
#include <string>
#include <vector>

OBS_DECLARE_MODULE()
namespace {
using namespace std::chrono_literals;
using appbridge::ratcast::GpuReceiver;
constexpr size_t capacity=512*1024;
constexpr int max_width=1920,max_height=1080;
struct Input {
    std::array<uint8_t,capacity> bytes{};
    size_t head=0,used=0;
    uint64_t next=0;
    // Written under mutex, read only after the node's callbacks are retired.
    bool sequence_gap=false;
    uint64_t gap_expected=0,gap_received=0;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> stopped{false},failed{false},claimed{false};
    bool ended=false;
    ratcast_t media=nullptr;
    // Change the predicate under the same mutex as waiters, so cancellation
    // cannot be lost between the predicate check and sleeping.
    void abort_locked(){failed=true;wake.notify_all();}
    void abort(){std::lock_guard<std::mutex> lock(mutex);abort_locked();}
    void stop(){std::lock_guard<std::mutex> lock(mutex);stopped=true;wake.notify_all();}
    bool cancelled() const {return stopped||failed;}
    static void announced(void* p,const char* peer,const ratcast_stream_t* desc) {
        auto& self=*static_cast<Input*>(p);
        if(desc->id!=1 || desc->codec!=RATCAST_CODEC_MPEG_TS || self.claimed.exchange(true))return;
        if(ratcast_subscribe(self.media,peer,1,30000)!=RATCAST_OK)self.abort();
    }
    static void frame(void* p,const char*,const ratcast_frame_t* f) {
        auto& self=*static_cast<Input*>(p);
        if(self.cancelled())return;
        {
            std::lock_guard<std::mutex> lock(self.mutex);
            if(self.cancelled())return;
            if(self.ended || f->stream!=1 || !f->data ||
               !f->size || f->size>RATCAST_DATA_FRAME_SIZE || f->size%188 ||
               f->size>capacity-self.used){self.abort_locked();return;}
            if(f->number!=self.next){
                self.sequence_gap=true;
                self.gap_expected=self.next;self.gap_received=f->number;
                self.abort_locked();return;
            }
            size_t tail=(self.head+self.used)%capacity, first=std::min(f->size,capacity-tail);
            std::memcpy(self.bytes.data()+tail,f->data,first);
            std::memcpy(self.bytes.data(),static_cast<const uint8_t*>(f->data)+first,f->size-first);
            self.used+=f->size;++self.next;
        }
        self.wake.notify_all();
    }
    static void withdrawn(void* p,const char*,uint32_t stream) {
        auto& self=*static_cast<Input*>(p);
        if(stream!=1)return;
        {std::lock_guard<std::mutex> lock(self.mutex);self.ended=true;}
        self.wake.notify_all();
    }
    static void dial_failed(void* p,const char*) {
        auto& self=*static_cast<Input*>(p);
        if(!self.cancelled())self.abort();
    }
    static int read(void* p,uint8_t* dst,int count) {
        auto& self=*static_cast<Input*>(p);
        std::unique_lock<std::mutex> lock(self.mutex);
        if(!self.wake.wait_for(lock,4s,[&]{return self.cancelled()||self.ended||self.used;})){
            self.abort_locked();return AVERROR(ETIMEDOUT);
        }
        if(self.cancelled())return AVERROR_EXIT;
        if(!self.used)return AVERROR_EOF;
        const size_t n=std::min(self.used,static_cast<size_t>(count));
        const size_t first=std::min(n,capacity-self.head);
        std::memcpy(dst,self.bytes.data()+self.head,first);
        std::memcpy(dst+first,self.bytes.data(),n-first);
        self.head=(self.head+n)%capacity;self.used-=n;
        return static_cast<int>(n);
    }
    static int interrupt(void* p){return static_cast<Input*>(p)->cancelled();}
    bool pace(uint64_t stamp) {
        std::unique_lock<std::mutex> lock(mutex);
        const auto now=os_gettime_ns();
        if(stamp>now+5000000000ull || now>stamp+500000000ull){abort_locked();return false;}
        if(stamp>now+20000000ull)
            wake.wait_for(lock,std::chrono::nanoseconds(stamp-now-20000000ull),[&]{return cancelled();});
        return !cancelled();
    }
};
// Low-delay decode must not sleep on one stream's timestamp while the
// other stream's packet is still waiting in the demuxer. A separate
// publisher selects the earliest available deadline from two bounded queues.
struct Media {
    uint64_t stamp=0;
    unsigned width=0,height=0,frames=0;
    std::vector<uint8_t> pixels;
    std::vector<float> pcm;
    bool video() const {return width!=0;}
    void publish(obs_source_t* source) {
        if(video()){
            obs_source_frame out{};out.data[0]=pixels.data();
            out.linesize[0]=width*4;out.width=width;out.height=height;
            out.format=VIDEO_FORMAT_BGRA;out.timestamp=stamp;
            obs_source_output_video(source,&out);
        }else{
            obs_source_audio out{};out.data[0]=reinterpret_cast<const uint8_t*>(pcm.data());
            out.frames=frames;out.speakers=SPEAKERS_STEREO;out.format=AUDIO_FORMAT_FLOAT;
            out.samples_per_sec=48000;out.timestamp=stamp;
            obs_source_output_audio(source,&out);
        }
    }
};
class Publisher {
    Input& input;
    obs_source_t* source;
    appbridge::ratcast::Timeline<Media> queue{8,32};
    std::mutex mutex;
    std::condition_variable wake;
    bool closing=false,cancel=false;
    size_t video_count=0,audio_count=0,blocked=0;
    uint64_t max_late=0;
    std::thread thread;
    void run(){
        std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            if(cancel||input.cancelled())break;
            const auto* next=queue.next();
            if(!next){
                if(closing)break;
                wake.wait_for(lock,5ms);continue;
            }
            const uint64_t now=os_gettime_ns(),stamp=next->stamp;
            if((stamp>now && stamp-now>5000000000ull)||
               (now>stamp && now-stamp>500000000ull)){
                lock.unlock();input.abort();lock.lock();break;
            }
            // Same PTS anchor for both streams. No artificial A/V offset.
            // Feed OBS slightly ahead of presentation as in buffered playback.
            if(stamp>now && stamp-now>20000000ull){
                wake.wait_for(lock,std::min(5ms,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::nanoseconds(stamp-now-20000000ull))+1ms));
                continue;
            }
            auto item=queue.take();wake.notify_all();
            lock.unlock();
            if(!input.cancelled()){
                max_late=std::max(max_late,now>stamp?now-stamp:uint64_t(0));
                item.publish(source);
                if(item.video())++video_count;else ++audio_count;
            }
            lock.lock();
        }
        wake.notify_all();
    }
public:
    Publisher(Input& i,obs_source_t* s):input(i),source(s),thread([this]{run();}){}
    ~Publisher(){
        {std::lock_guard<std::mutex> lock(mutex);cancel=true;}
        wake.notify_all();if(thread.joinable())thread.join();
        if(input.cancelled() || !closing)
            blog(LOG_INFO,"[appbridge-ratcast] playout cancelled pending_video=%zu pending_audio=%zu blocked=%zu published_video=%zu published_audio=%zu",
                 queue.size(true),queue.size(false),blocked,video_count,audio_count);
    }
    bool submit(Media&& item){
        const bool video=item.video();
        std::unique_lock<std::mutex> lock(mutex);
        if(queue.full(video))++blocked;
        while(queue.full(video)&&!cancel&&!input.cancelled())
            wake.wait_for(lock,5ms);
        if(cancel||closing||input.cancelled())return false;
        if(!queue.push(video,std::move(item)))return false;
        wake.notify_all();return true;
    }
    bool finish(){
        {std::lock_guard<std::mutex> lock(mutex);closing=true;}
        wake.notify_all();if(thread.joinable())thread.join();
        if(input.cancelled())return false;
        blog(LOG_INFO,"[appbridge-ratcast] playout drained video=%zu audio=%zu peak_video=%zu peak_audio=%zu late_max_us=%llu",
             video_count,audio_count,queue.peak(true),queue.peak(false),(unsigned long long)(max_late/1000));
        return true;
    }
};
struct Decoder {
    AVCodecContext* ctx=nullptr;
    AVFrame* frame=av_frame_alloc();
    AVStream* stream=nullptr;
    int64_t last_pts=AV_NOPTS_VALUE, next_audio_pts=AV_NOPTS_VALUE;
    AVFrame* host=nullptr;
    bool hardware=false;
    size_t gpu_frames=0,host_transfers=0;
    ~Decoder(){
        if(hardware)blog(LOG_INFO,"[appbridge-ratcast] NVDEC decoded frames=%zu host_transfers=%zu",gpu_frames,host_transfers);
        av_frame_free(&host);av_frame_free(&frame);avcodec_free_context(&ctx);
    }
    static AVPixelFormat cuda_format(AVCodecContext*,const AVPixelFormat* formats){
        for(auto p=formats;*p!=AV_PIX_FMT_NONE;++p)if(*p==AV_PIX_FMT_CUDA)return *p;
        return AV_PIX_FMT_NONE; // Explicit hardware mode never falls back.
    }
    bool open(AVStream* s,bool low_latency,bool hardware_decode=false,int gpu_ordinal=-1) {
        stream=s;
        const auto* codec=avcodec_find_decoder(s->codecpar->codec_id);
        if(!codec||!frame)return false;
        ctx=avcodec_alloc_context3(codec);
        if(!ctx || avcodec_parameters_to_context(ctx,s->codecpar)<0)return false;
        ctx->max_pixels=max_width*(gpu_ordinal>=0?1088:max_height);ctx->thread_count=2;ctx->pkt_timebase=s->time_base;
        // Frame threading buffers a complete decoded frame. Prefer slice
        // threading for this paced, low-delay playback path.
        if(low_latency)ctx->thread_type=FF_THREAD_SLICE;
        if(hardware_decode){
            bool cuda_supported=false;
            for(int i=0;const auto* cfg=avcodec_get_hw_config(codec,i);++i)
                if(cfg->device_type==AV_HWDEVICE_TYPE_CUDA &&
                   cfg->pix_fmt==AV_PIX_FMT_CUDA &&
                   (cfg->methods&AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))cuda_supported=true;
            std::string device=gpu_ordinal>=0?std::to_string(gpu_ordinal):"";
            if(!cuda_supported || av_hwdevice_ctx_create(&ctx->hw_device_ctx,AV_HWDEVICE_TYPE_CUDA,device.empty()?nullptr:device.c_str(),nullptr,0)<0){
                blog(LOG_WARNING,"[appbridge-ratcast] requested NVDEC unavailable");
                return false;
            }
            if(gpu_ordinal<0){host=av_frame_alloc();if(!host)return false;}
            ctx->get_format=cuda_format;
            ctx->thread_count=1;
            hardware=true;
        }
        return avcodec_open2(ctx,codec,nullptr)>=0;
    }
};
struct Demux {
    AVFormatContext* fmt=nullptr;
    AVIOContext* io=nullptr;
    AVPacket* packet=av_packet_alloc();
    ~Demux(){av_packet_free(&packet);avformat_close_input(&fmt);if(io){av_freep(&io->buffer);avio_context_free(&io);}}
    bool open(Input& input) {
        auto* buffer=static_cast<uint8_t*>(av_malloc(32768));
        if(!buffer)return false;
        io=avio_alloc_context(buffer,32768,0,&input,Input::read,nullptr,nullptr);
        if(!io){av_free(buffer);return false;}
        fmt=avformat_alloc_context();if(!fmt||!packet)return false;
        fmt->pb=io;fmt->flags|=AVFMT_FLAG_CUSTOM_IO;
        fmt->interrupt_callback={Input::interrupt,&input};
        fmt->probesize=32768;fmt->max_analyze_duration=200000;fmt->max_streams=8;fmt->max_probe_packets=256;
        return avformat_open_input(&fmt,nullptr,av_find_input_format("mpegts"),nullptr)>=0 &&
               avformat_find_stream_info(fmt,nullptr)>=0;
    }
};
struct Playback {
    Input& input;
    obs_source_t* source;
    int64_t origin;
    Publisher* publisher=nullptr;
    GpuReceiver* gpu=nullptr;
    uint64_t anchor=os_gettime_ns()+100000000ull;
    SwsContext* sws=nullptr;
    SwrContext* swr=nullptr;
    AVChannelLayout audio_layout{};
    int audio_rate=0,audio_format=-1;
    std::vector<uint8_t> pixels;
    std::vector<float> pcm;
    // Qualification-only instrumentation, disabled in ordinary runs.
    const bool trace=std::getenv("APPBRIDGE_RATCAST_TRACE") && std::strcmp(std::getenv("APPBRIDGE_RATCAST_TRACE"),"1")==0;
    std::array<bool,9> seen_video{},seen_audio{};
    std::array<float,appbridge::marker::window> tone{};
    unsigned tone_used=0;
    uint64_t tone_ts=0;
    void trace_video(const AVFrame* f,uint64_t stamp){
        if(!trace || f->width!=320 || f->height!=180)return;
        unsigned code=0;bool valid=true;
        for(unsigned k=0;k<8;++k){
            const auto* q=pixels.data()+(30*320+20+40*k)*4;
            const bool white=q[0]>200&&q[1]>200&&q[2]>200,black=q[0]<50&&q[1]<50&&q[2]<50;
            valid &= white||black;if(white)code|=1u<<k;
        }
        const unsigned id=valid?appbridge::marker::visual_id(code):0;
        if(id&&!seen_video[id]){seen_video[id]=true;blog(LOG_INFO,"RATCAST_STAGE_DECODE V %u %llu %llu",id,(unsigned long long)stamp,(unsigned long long)os_gettime_ns());}
    }
    void trace_audio(int count,uint64_t stamp){
        if(!trace)return;
        for(int k=0;k<count;++k){
            if(!tone_used)tone_ts=stamp+uint64_t(k)*1000000000ull/48000;
            tone[tone_used++]=pcm[2*k];
            if(tone_used==tone.size()){
                const auto id=appbridge::marker::audio_id(tone.data());
                if(id&&!seen_audio[id]){seen_audio[id]=true;blog(LOG_INFO,"RATCAST_STAGE_DECODE A %u %llu %llu",id,(unsigned long long)tone_ts,(unsigned long long)os_gettime_ns());}
                tone_used=0;
            }
        }
    }
    ~Playback(){sws_freeContext(sws);swr_free(&swr);av_channel_layout_uninit(&audio_layout);}
    bool output(Decoder& d,bool video) {
        auto* f=d.frame;
        if(d.hardware){
            if(f->format!=AV_PIX_FMT_CUDA || !f->hw_frames_ctx ||
               f->width<=0 || f->height<=0 || f->width>max_width || f->height>max_height){
                blog(LOG_WARNING,"[appbridge-ratcast] NVDEC did not return a supported CUDA frame");
                return false;
            }
            ++d.gpu_frames;
            if(!gpu){
                av_frame_unref(d.host);
                if(av_hwframe_transfer_data(d.host,f,0)<0 || av_frame_copy_props(d.host,f)<0){
                    blog(LOG_WARNING,"[appbridge-ratcast] NVDEC host transfer failed");return false;
                }
                ++d.host_transfers;
                f=d.host;
            }
        }
        // MPEG-TS may timestamp only the first AAC frame in a PES.
        // Continue from the last timestamp and the actual decoded sample count.
        const auto pts=f->best_effort_timestamp==AV_NOPTS_VALUE
            ? (video?AV_NOPTS_VALUE:d.next_audio_pts)
            : av_rescale_q(f->best_effort_timestamp,d.stream->time_base,AVRational{1,1000000});
        if(pts==AV_NOPTS_VALUE)return false;
        if(origin==AV_NOPTS_VALUE)origin=pts;
        if(pts<origin || (d.last_pts!=AV_NOPTS_VALUE && pts<=d.last_pts)){blog(LOG_WARNING,"Ratcast PTS rejected video=%d pts=%lld origin=%lld last=%lld",video,(long long)pts,(long long)origin,(long long)d.last_pts);return false;}
        const auto offset=static_cast<uint64_t>(pts)-static_cast<uint64_t>(origin);
        // Bound an experimental session to 24 hours, including discontinuities.
        if(offset>86400000000ull || pts>INT64_MAX-100000)return false;
        d.last_pts=pts;
        if(!video && f->sample_rate==48000 && f->nb_samples>0 && f->nb_samples<=4096)
            d.next_audio_pts=pts+av_rescale_q(f->nb_samples,AVRational{1,48000},AVRational{1,1000000});
        const auto stamp=anchor+offset*1000;
        if(!publisher && !input.pace(stamp))return false;
        if(video){
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
            if(gpu)return gpu->submit(f,stamp,[&]{return input.cancelled();});
#endif
            if(f->width<=0 || f->height<=0 || f->width>max_width || f->height>max_height ||
               (f->format!=AV_PIX_FMT_YUV420P && f->format!=AV_PIX_FMT_YUVJ420P &&
                f->format!=AV_PIX_FMT_YUV444P && f->format!=AV_PIX_FMT_YUVJ444P && f->format!=AV_PIX_FMT_NV12)){blog(LOG_WARNING,"Ratcast video rejected width=%d height=%d format=%d",f->width,f->height,f->format);return false;}
            sws=sws_getCachedContext(sws,f->width,f->height,static_cast<AVPixelFormat>(f->format),
                f->width,f->height,AV_PIX_FMT_BGRA,SWS_BILINEAR,nullptr,nullptr,nullptr);
            if(!sws)return false;
            const int* coeff=sws_getCoefficients(f->colorspace==AVCOL_SPC_BT709?SWS_CS_ITU709:SWS_CS_DEFAULT);
            const int full=f->color_range==AVCOL_RANGE_JPEG || f->format==AV_PIX_FMT_YUVJ420P || f->format==AV_PIX_FMT_YUVJ444P;
            if(sws_setColorspaceDetails(sws,coeff,full,coeff,1,0,1<<16,1<<16)<0)return false;
            pixels.resize(size_t(f->width)*f->height*4);
            uint8_t* dst[]={pixels.data()};int stride[]={f->width*4};
            if(sws_scale(sws,f->data,f->linesize,0,f->height,dst,stride)!=f->height)return false;
            obs_source_frame out{};out.data[0]=pixels.data();out.linesize[0]=stride[0];
            out.width=f->width;out.height=f->height;out.format=VIDEO_FORMAT_BGRA;out.timestamp=stamp;
            trace_video(f,stamp);
            if(publisher){
                Media item;item.stamp=stamp;item.width=f->width;item.height=f->height;
                item.pixels=std::move(pixels);
                return publisher->submit(std::move(item));
            }
            obs_source_output_video(source,&out);
        }else{
            if(f->sample_rate!=48000 || f->ch_layout.nb_channels<1 || f->ch_layout.nb_channels>2 ||
               f->nb_samples<=0 || f->nb_samples>4096){blog(LOG_WARNING,"Audio format rejected rate=%d channels=%d samples=%d",f->sample_rate,f->ch_layout.nb_channels,f->nb_samples);return false;}
            if(!swr){
                AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
                if(av_channel_layout_copy(&audio_layout,&f->ch_layout)<0){blog(LOG_WARNING,"Channel copy failed");return false;}
                audio_rate=f->sample_rate;audio_format=f->format;
                if(swr_alloc_set_opts2(&swr,&stereo,AV_SAMPLE_FMT_FLT,48000,&audio_layout,
                    static_cast<AVSampleFormat>(f->format),audio_rate,0,nullptr)<0 || swr_init(swr)<0){blog(LOG_WARNING,"Resampler init failed");return false;}
            }
            if(f->sample_rate!=audio_rate || f->format!=audio_format ||
               av_channel_layout_compare(&audio_layout,&f->ch_layout)!=0){blog(LOG_WARNING,"Audio format changed");return false;}
            pcm.resize(size_t(f->nb_samples)*2);
            uint8_t* dst[]={reinterpret_cast<uint8_t*>(pcm.data())};
            const uint8_t* src[]={f->extended_data[0],f->ch_layout.nb_channels==2?f->extended_data[1]:nullptr};
            const int count=swr_convert(swr,dst,f->nb_samples,src,f->nb_samples);
            if(count<=0){blog(LOG_WARNING,"Resample failed %d",count);return false;}
            obs_source_audio out{};out.data[0]=dst[0];out.frames=count;out.speakers=SPEAKERS_STEREO;
            out.format=AUDIO_FORMAT_FLOAT;out.samples_per_sec=48000;out.timestamp=stamp;
            trace_audio(count,stamp);
            if(publisher){
                Media item;item.stamp=stamp;item.frames=count;item.pcm=std::move(pcm);
                return publisher->submit(std::move(item));
            }
            obs_source_output_audio(source,&out);
        }
        return true;
    }
    bool decode(Decoder& d,AVPacket* packet,bool video) {
        if(avcodec_send_packet(d.ctx,packet)<0)return false;
        while(!input.cancelled()){
            const int result=avcodec_receive_frame(d.ctx,d.frame);
            if(result==AVERROR(EAGAIN)||result==AVERROR_EOF)return true;
            if(result<0 || !output(d,video)){if(!input.cancelled())blog(LOG_WARNING,"[appbridge-ratcast] invalid decoded frame video=%d result=%d",video,result);return false;}
            av_frame_unref(d.frame);
        }
        return false;
    }
};
bool play(Input& input,obs_source_t* source,bool low_latency,bool hardware_decode,GpuReceiver* gpu=nullptr) {
    Demux demux;
    if(!demux.open(input))return false;
    auto* fmt=demux.fmt;
    int v=av_find_best_stream(fmt,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0),
        a=av_find_best_stream(fmt,AVMEDIA_TYPE_AUDIO,-1,-1,nullptr,0);
    if(v<0||a<0 || fmt->streams[v]->codecpar->codec_id!=AV_CODEC_ID_H264 ||
       fmt->streams[a]->codecpar->codec_id!=AV_CODEC_ID_AAC)return false;
    Decoder video,audio;
    int ordinal=-1;
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
    if(gpu)ordinal=gpu->ordinal;
#endif
    if(!video.open(fmt->streams[v],low_latency,hardware_decode,ordinal)||!audio.open(fmt->streams[a],false))return false;
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
    struct EndGpu {GpuReceiver* gpu;bool clear=true;~EndGpu(){if(gpu)gpu->end(clear);}} end_gpu{gpu};
    if(gpu&&!gpu->begin())return false;
#endif
    std::unique_ptr<Publisher> publisher;
    if(low_latency)publisher=std::make_unique<Publisher>(input,source);
    Playback playback{input,source,fmt->start_time,publisher.get(),gpu};
    int result;
    while(!input.cancelled() && (result=av_read_frame(fmt,demux.packet))>=0){
        auto* p=demux.packet;
        bool ok=p->stream_index==v?playback.decode(video,p,true):
                p->stream_index==a?playback.decode(audio,p,false):true;
        av_packet_unref(p);if(!ok)return false;
    }
    bool ok=!input.cancelled() && result==AVERROR_EOF &&
           playback.decode(video,nullptr,true)&&playback.decode(audio,nullptr,false) &&
           (!publisher||publisher->finish());
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
    if(gpu){ok=ok&&gpu->drain([&]{return input.cancelled();});end_gpu.clear=!ok;}
#endif
    return ok;
}
struct Source {
    obs_source_t* source;
    // The session pointer and retry predicate share one lifecycle lock.
    // The worker owns the node, decoder and publisher, and retires them
    // before replacing the Input. shutdown only cancels and joins.
    std::mutex lifecycle;
    std::condition_variable retry_wake;
    std::unique_ptr<Input> input;
    bool stopping=false;
    std::thread worker;
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
    std::mutex gpu_access;
    std::unique_ptr<GpuReceiver> gpu;
    std::unique_ptr<appbridge::ratcast::GpuPublication> publication;
    void tick(){
        if(!publication)return;
        obs_enter_graphics();
        {std::unique_lock<std::mutex> lock(gpu_access,std::try_to_lock);if(lock&&gpu)gpu->tick(*publication);}
        obs_leave_graphics();
    }
#endif
    explicit Source(obs_source_t* s):source(s){}
    bool gpu_mode() const{
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
        return bool(publication);
#else
        return false;
#endif
    }
    void clear_video(){
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
        if(publication){if(gpu)gpu->invalidate();return;}
#endif
        obs_source_output_video(source,nullptr);
    }
    void shutdown(){
        {
            std::lock_guard<std::mutex> lock(lifecycle);
            stopping=true;
            if(input)input->stop();
        }
        retry_wake.notify_all();
        if(worker.joinable())worker.join();
        input.reset();
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
        if(publication){
            obs_enter_graphics();
            {std::lock_guard<std::mutex> lock(gpu_access);gpu.reset();publication->clear();}
            obs_leave_graphics();return;
        }
#endif
        obs_source_output_video(source,nullptr);
    }
    ~Source(){shutdown();}
    bool attempt(Input& state,int port,bool low_latency,bool auto_reconnect,bool hardware_decode){
        rats_config_t cfg{};cfg.protocol="appbridge-media-test/1";cfg.bind_address="127.0.0.1";
        cfg.dial_only=1;cfg.disable_network_monitor=1;
        rats_t node=rats_create(&cfg);
        ratcast_handlers_t h{};h.user=&state;h.stream_announced=Input::announced;
        h.stream_withdrawn=Input::withdrawn;h.frame_received=Input::frame;
        bool ok=false;
        try {
            ok=node && ratcast_attach(node,&h,nullptr,&state.media)==RATCAST_OK &&
                (!auto_reconnect||rats_on_dial_failed(node,Input::dial_failed,&state)==RATS_OK) &&
                rats_start(node)==RATS_OK && rats_connect(node,"127.0.0.1",port)==RATS_OK &&
                play(state,source,low_latency,hardware_decode
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
                     ,gpu.get()
#endif
                     );
        } catch (...) {ok=false;}
        const bool cancelled=state.stopped;
        state.stop();
        if(node)rats_destroy(node);
        if(!ok && !cancelled && !state.failed)blog(LOG_WARNING,"[appbridge-ratcast] invalid or incomplete stream");
        if(state.sequence_gap)
            blog(LOG_WARNING,"[appbridge-ratcast] media sequence gap: expected=%llu received=%llu; discarded session",
                 (unsigned long long)state.gap_expected,(unsigned long long)state.gap_received);
        else if(state.failed)
            blog(LOG_WARNING,"[appbridge-ratcast] receiver aborted on queue, clock, dial or timeout");
        return ok;
    }
    void run(int port,bool low_latency,bool auto_reconnect,bool hardware_decode){
        auto delay=250ms;
        for(;;){
            Input* state=nullptr;
            {
                std::lock_guard<std::mutex> lock(lifecycle);
                if(stopping)break;
                input=std::make_unique<Input>();
                state=input.get();
            }
            const bool ok=attempt(*state,port,low_latency,auto_reconnect,hardware_decode);
            {
                std::unique_lock<std::mutex> lock(lifecycle);
                input.reset();
                if(stopping)break;
                // Do not hold the lifecycle lock while calling libobs.
                lock.unlock();
                if(!ok||auto_reconnect)clear_video();
                lock.lock();
                if(stopping)break;
                if(!auto_reconnect)break;
                if(ok)delay=250ms;
                blog(LOG_INFO,"[appbridge-ratcast] reconnect waiting %lld ms",(long long)delay.count());
                if(retry_wake.wait_for(lock,delay,[&]{return stopping;}))break;
                delay=std::min(delay*2,4000ms);
            }
        }
    }
    void start(int port,bool low_latency,bool auto_reconnect,bool hardware_decode){
        {
            std::lock_guard<std::mutex> lock(lifecycle);
            stopping=false;
        }
        worker=std::thread([this,port,low_latency,auto_reconnect,hardware_decode]{
            try{run(port,low_latency,auto_reconnect,hardware_decode);}
            catch(...){
                clear_video();
                blog(LOG_WARNING,"[appbridge-ratcast] receiver worker failed");
            }
        });
    }
};
const char* name(void*){return "AppBridge Ratcast (Loopback experiment)";}
void update(void* opaque,obs_data_t* settings){
    auto& s=*static_cast<Source*>(opaque);s.shutdown();
    const bool low_latency=s.gpu_mode()||obs_data_get_bool(settings,"low_latency");
    // The worker already paces frames. Low latency deliberately trades OBS
    // frame buffering for fresher video; bursts can skip intermediate frames.
    if(!s.gpu_mode())obs_source_set_async_unbuffered(s.source,low_latency);
    const auto port=obs_data_get_int(settings,"port");
    if(obs_data_get_bool(settings,"enabled") && port>0 && port<=65535){
        try{
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
            if(s.publication){
                auto candidate=std::make_unique<GpuReceiver>();
                obs_enter_graphics();bool ok=candidate->setup();obs_leave_graphics();
                if(!ok)return;
                std::lock_guard<std::mutex> lock(s.gpu_access);s.gpu=std::move(candidate);
            }
#endif
            s.start(static_cast<int>(port),low_latency,obs_data_get_bool(settings,"auto_reconnect"),s.gpu_mode()||obs_data_get_bool(settings,"hardware_decode"));
        }catch(...){s.shutdown();}
    }
}
void* create(obs_data_t* settings,obs_source_t* obs){
    auto* s=new(std::nothrow) Source(obs);
    if(s)update(s,settings);
    return s;
}
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
void* create_gpu(obs_data_t* settings,obs_source_t* obs){
    try{
        auto s=std::make_unique<Source>(obs);
        s->publication=std::make_unique<appbridge::ratcast::GpuPublication>();
        proc_handler_add(obs_source_get_proc_handler(obs),SYNAPSE_GPU_FRAME_DECL_V1,
            appbridge::ratcast::GpuPublication::discover,s->publication.get());
        update(s.get(),settings);return s.release();
    }catch(...){return nullptr;}
}
#endif
void destroy(void* p){delete static_cast<Source*>(p);}
void defaults(obs_data_t* s){obs_data_set_default_bool(s,"enabled",false);obs_data_set_default_bool(s,"low_latency",false);obs_data_set_default_bool(s,"auto_reconnect",false);obs_data_set_default_bool(s,"hardware_decode",false);obs_data_set_default_int(s,"port",0);}
obs_properties_t* properties(void*){
    auto* p=obs_properties_create();obs_properties_add_bool(p,"enabled","Enable loopback receiver");
    obs_properties_add_int(p,"port","Local sender port",0,65535,1);
    obs_properties_add_bool(p,"low_latency","Low latency (may skip video frames)");
    obs_properties_add_bool(p,"auto_reconnect","Reconnect automatically (loopback only)");
    obs_properties_add_bool(p,"hardware_decode","NVIDIA hardware decoding (NVDEC; no fallback)");return p;
}
}
void register_ratcast_output();
bool obs_module_load(){
    obs_source_info i{};i.id="appbridge_ratcast_loopback";i.type=OBS_SOURCE_TYPE_INPUT;
    i.output_flags=OBS_SOURCE_ASYNC_VIDEO|OBS_SOURCE_AUDIO;
    i.get_name=name;i.create=create;i.destroy=destroy;i.update=update;
    i.get_defaults=defaults;i.get_properties=properties;obs_register_source(&i);
#ifdef APPBRIDGE_RATCAST_GPU_SOURCE
    obs_source_info gpu=i;gpu.id="appbridge_ratcast_gpu_loopback";gpu.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_AUDIO;
    gpu.get_name=[](void*)->const char*{return "AppBridge Ratcast GPU (Loopback experiment)";};
    gpu.create=create_gpu;
    gpu.video_tick=[](void* p,float){static_cast<Source*>(p)->tick();};
    gpu.video_render=[](void* p,gs_effect_t* effect){static_cast<Source*>(p)->publication->render(effect);};
    gpu.get_width=[](void* p){return static_cast<Source*>(p)->publication->width();};
    gpu.get_height=[](void* p){return static_cast<Source*>(p)->publication->height();};
    gpu.get_properties=[](void*){auto* p=obs_properties_create();
        obs_properties_add_bool(p,"enabled","Enable loopback GPU receiver");
        obs_properties_add_int(p,"port","Local sender port",0,65535,1);
        obs_properties_add_bool(p,"auto_reconnect","Reconnect automatically (loopback only)");return p;};
    obs_register_source(&gpu);
#endif
    register_ratcast_output();return true;
}
