// Experimental local Gamescope DMA-BUF source. SDR BGRx, implicit producer
// synchronization (PipeWire 1.0.x); a GPU fence gates every returned lease.
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <obs-module.h>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/buffers.h>
#include <spa/buffer/meta.h>
#include <drm_fourcc.h>
#include <util/bmem.h>
#include <atomic>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include "../play-view-obs/discovery.hpp"
#include <charconv>
#include <cstring>
#include <climits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "presentation.hpp"
#include "gpu_frame_v1.h"
#include <util/platform.h>
#ifdef APPBRIDGE_VULKAN_PROBE
#include <poll.h>
#include "vulkan_layout.hpp"
#endif

OBS_DECLARE_MODULE()
namespace {
struct Graphics {
    Graphics(){obs_enter_graphics();}
    ~Graphics(){obs_leave_graphics();}
};
bool same(const char *a,const char *b){return a && b && std::strcmp(a,b)==0;}
bool serial_valid(const std::string &s){
    uint64_t n=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    return !s.empty() && s.front()!='0' && r.ec==std::errc{} &&
        r.ptr==s.data()+s.size() && n!=0;
}
struct Source {
    std::string serial;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::atomic<uint32_t> width{0},height{0};
    pw_main_loop *mainloop=nullptr;
    pw_context *context=nullptr;
    pw_core *core=nullptr;
    pw_registry *registry=nullptr;
    pw_node *target_node=nullptr;
    pw_stream *stream=nullptr;
    spa_hook core_hook{},registry_hook{},stream_hook{},node_hook{};
    int sync_seq=-1;
    bool registry_done=false,matched=false,negotiated=false,node_verified=false;
    std::atomic<bool> failed{false};
    uint32_t target=PW_ID_ANY;
    spa_video_info_raw format{};
    std::vector<uint64_t> modifiers;
    bool implicit=false,probe_unadvertised_linear=false;
#ifdef APPBRIDGE_VULKAN_PROBE
    bool probe_vulkan=false,probe_native_fence=false,vk_hints_enabled=true;
    std::atomic<bool> native_checked{false},native_supported{false};
    appbridge::display::NativeFenceExporter native_exporter;
    appbridge::display::Fd native_fd;
    spa_source *native_watch=nullptr;
    uint32_t native_mask=0;
    std::chrono::steady_clock::time_point native_deadline{};
    unsigned native_armed=0,native_events=0;
    std::atomic<unsigned> native_fallbacks{0};
    static void native_ready(void *data,int,uint32_t mask){
        static_cast<Source *>(data)->native_mask|=mask;
    }
    void disarm_native(){
        if(native_watch){
            pw_loop_destroy_source(pw_main_loop_get_loop(mainloop),native_watch);
            native_watch=nullptr;
        }
        if(native_fd.value>=0){close(native_fd.value);native_fd.value=-1;}
        native_mask=0;
    }
    // Must run inside the graphics context, after the authoritative GL fence.
    void export_native_hint(){
        if(!probe_native_fence || !converted)return;
        if(!native_checked){
            native_checked=true;
            native_supported=native_exporter.init();
            if(!native_supported)native_fallbacks.fetch_add(1,std::memory_order_relaxed);
        }
        if(native_supported){
            native_fd.value=native_exporter.export_after_commands();
            if(native_fd.value<0){native_supported=false;native_fallbacks.fetch_add(1,std::memory_order_relaxed);}
        }
    }
    void arm_native(){
        if(native_fd.value<0)return;
        native_watch=pw_loop_add_io(pw_main_loop_get_loop(mainloop),native_fd.value,
                                    SPA_IO_IN|SPA_IO_ERR|SPA_IO_HUP,false,native_ready,this);
        if(native_watch){
            native_deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(20);
            ++native_armed;
        }else{
            native_fallbacks.fetch_add(1,std::memory_order_relaxed);native_supported=false;disarm_native();
        }
    }
    std::unique_ptr<appbridge::display::LinearConverter> converter;
    appbridge::display::OutputLease converted;
    pw_buffer *producer_lease=nullptr;
    std::optional<appbridge::display::ProducerFence> producer_fence;
    spa_source *producer_watch=nullptr;
    uint32_t producer_mask=0;
    bool producer_waited=false;
    int producer_plane=-1;
    uint32_t producer_w=0,producer_h=0,producer_offset=0,producer_stride=0;
    std::chrono::steady_clock::time_point producer_deadline{};
    unsigned producer_accepted=0,producer_ready=0,producer_deferred=0,
             producer_cancelled=0,producer_removed=0,producer_errors=0,
             producer_watches=0,producer_fallback=0;
    static void producer_event(void *data,int,uint32_t mask){
        static_cast<Source *>(data)->producer_mask|=mask;
    }
    void disarm_producer_watch(){
        if(producer_watch){
            pw_loop_destroy_source(pw_main_loop_get_loop(mainloop),producer_watch);
            producer_watch=nullptr;
        }
        producer_mask=0;
    }
    void defer_producer(){
        if(producer_waited)return;
        producer_waited=true;++producer_deferred;
        producer_watch=pw_loop_add_io(pw_main_loop_get_loop(mainloop),producer_fence->fd(),
            SPA_IO_IN|SPA_IO_ERR|SPA_IO_HUP,false,producer_event,this);
        if(producer_watch)++producer_watches;
        else ++producer_fallback;
    }
    pw_buffer *release_producer(){
        disarm_producer_watch();producer_fence.reset();producer_waited=false;
        auto *b=producer_lease;producer_lease=nullptr;producer_plane=-1;
        return b;
    }
    void cancel_producer(bool requeue){
        if(!producer_lease)return;
        auto *b=release_producer();
        ++producer_cancelled;dropped.fetch_add(1,std::memory_order_relaxed);
        // No GPU read was submitted: the producer may reclaim its buffer
        // without waiting on our own GPU, because we have never touched it.
        if(!requeue){++producer_removed;return;}
        if(stream && pw_stream_queue_buffer(stream,b)<0)fail("Cannot return unread producer buffer");
    }
    pw_buffer *vk_lease=nullptr;
    uint32_t vk_w=0,vk_h=0;
    std::chrono::steady_clock::time_point vk_deadline{};
    unsigned vk_begun=0,vk_polls=0,vk_collected=0,vk_drained=0;
    appbridge::display::Fd vk_hint_fd;
    spa_source *vk_hint_watch=nullptr;
    uint32_t vk_hint_mask=0;
    bool vk_hint_immediate=false;
    std::chrono::steady_clock::time_point vk_hint_deadline{};
    unsigned vk_hint_armed=0,vk_hint_events=0,vk_hint_immediates=0,
             vk_hint_early=0,vk_hint_fallback=0,vk_hint_retired=0;
    static void vk_hint_ready(void *data,int,uint32_t mask){
        static_cast<Source *>(data)->vk_hint_mask|=mask;
    }
    void disarm_vk_hint(){
        if(vk_hint_watch){
            pw_loop_destroy_source(pw_main_loop_get_loop(mainloop),vk_hint_watch);
            vk_hint_watch=nullptr;
        }
        if(vk_hint_fd.value>=0){close(vk_hint_fd.value);vk_hint_fd.value=-1;}
        vk_hint_mask=0;vk_hint_immediate=false;
    }
    void fallback_vk_hint(){
        if(vk_hints_enabled){++vk_hint_fallback;vk_hints_enabled=false;converter->disable_completion_hints();}
        disarm_vk_hint();
    }
    void arm_vk_hint(){
        // Even after notification fallback, consume and close any exported fd.
        const int fd=converter->take_completion_hint();
        if(!vk_hints_enabled){if(fd>=0)close(fd);return;}
        if(fd==-2){fallback_vk_hint();return;}
        if(fd==-1){vk_hint_immediate=true;return;}
        vk_hint_fd.value=fd;
        vk_hint_watch=pw_loop_add_io(pw_main_loop_get_loop(mainloop),fd,
            SPA_IO_IN|SPA_IO_ERR|SPA_IO_HUP,false,vk_hint_ready,this);
        if(!vk_hint_watch){fallback_vk_hint();return;}
        ++vk_hint_armed;
        vk_hint_deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(20);
    }
    void finish_producer(bool drain,bool requeue,bool publish){
        if(!producer_lease)return;
        if(drain || !publish || failed || stop.load()){cancel_producer(requeue);return;}
        if(producer_watch && !producer_mask && std::chrono::steady_clock::now()<producer_deadline)return;
        try{
            if(!producer_fence->ready(producer_plane)){
                if(std::chrono::steady_clock::now()>=producer_deadline)
                    throw std::runtime_error("DMA-BUF producer fence not ready");
                if(producer_watch && producer_mask){
                    // Unexpected/early event: inspect real status with bounded polling.
                    ++producer_fallback;disarm_producer_watch();
                }
                defer_producer();return;
            }
            converter->begin_ready(producer_plane,producer_w,producer_h,producer_offset,producer_stride,*producer_fence);
        }catch(const std::exception &e){
            auto *b=release_producer();++producer_errors;rejected.fetch_add(1,std::memory_order_relaxed);
            const bool returned=requeue && stream && pw_stream_queue_buffer(stream,b)>=0;
            blog(LOG_INFO,"[appbridge-display] Producer fence failed lease returned=%d",int(returned));
            fail(e.what());return;
        }
        vk_lease=release_producer();vk_w=producer_w;vk_h=producer_h;
        ++producer_ready;++vk_begun;
        vk_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        arm_vk_hint();
    }
    // The actual PipeWire lease (not just a duplicate fd) survives until
    // the authoritative Vulkan fence or conservative error drain.
    void finish_conversion(bool drain,bool requeue,bool publish){
        if(!vk_lease)return;
        // Preserve an error deadline now that steady-state completion is
        // polled. Recovery drains conservatively; a hung driver can still
        // make the exceptional device-idle path unbounded.
        if(!drain && std::chrono::steady_clock::now()>=vk_deadline){
            drain=true;publish=false;fail("Vulkan conversion completion deadline exceeded");
        }
        if(drain){
            if(vk_hint_watch)++vk_hint_retired;
            disarm_vk_hint();
        }else if(vk_hint_watch){
            if(!vk_hint_mask && std::chrono::steady_clock::now()<vk_hint_deadline)return;
            if(!(vk_hint_mask&SPA_IO_IN) || (vk_hint_mask&(SPA_IO_ERR|SPA_IO_HUP)))
                fallback_vk_hint();
        }
        const bool notified=vk_hint_watch!=nullptr;
        const bool immediate=vk_hint_immediate;
        try{
            if(!drain)++vk_polls;
            converted=converter->complete(drain);
            if(!converted){
                // A semaphore notification is a wakeup, not proof of fence completion.
                if(notified || immediate){++vk_hint_early;disarm_vk_hint();}
                return;
            }
            if(notified)++vk_hint_events;
            if(immediate)++vk_hint_immediates;
            disarm_vk_hint();
        }catch(const std::exception &e){
            disarm_vk_hint();
            auto *b=vk_lease;vk_lease=nullptr;
            rejected.fetch_add(1,std::memory_order_relaxed);
            if(requeue && stream)pw_stream_queue_buffer(stream,b);
            fail(e.what());return;
        }
        auto *b=vk_lease;vk_lease=nullptr;
        if(requeue && stream){
            if(pw_stream_queue_buffer(stream,b)<0){
                converted.reset();rejected.fetch_add(1,std::memory_order_relaxed);fail("Cannot return converted input buffer");return;
            }
            ++early_returned;
        }
        if(drain || !publish){
            ++vk_drained;converted.reset();return;
        }
        ++vk_collected;
        // No producer data is accessed after returning the lease.
        submit_gl(nullptr,vk_w,vk_h,nullptr,nullptr,nullptr,nullptr);
    }
#endif
    pw_buffer *lease=nullptr;
    bool pending=false;
    gs_texture_t *imported=nullptr;
    gs_texrender_t *front=nullptr,*back=nullptr;
    std::atomic<graphics_t *> publication_context{nullptr};
    uint64_t publication_sequence=0,publication_ns=0;
    static int visit_frame(void *opaque,synapse_gpu_frame_visitor_v1 visitor,void *ctx){
        auto &s=*static_cast<Source *>(opaque);
        auto *context=gs_get_context();
        if(!visitor || !context || context!=s.publication_context.load() ||
           gs_get_effect() || gs_get_color_space()!=GS_CS_SRGB)return 0;
        if(!s.front || !s.front_w || !s.front_h ||
           !s.publication_sequence || !s.publication_ns)return 0;
        auto *texture=gs_texrender_get_texture(s.front);
        if(!texture || gs_texture_get_color_format(texture)!=GS_RGBA)return 0;
        const synapse_gpu_frame_v1 frame{sizeof(frame),SYNAPSE_GPU_FRAME_ABI_V1,
            texture,s.front_w,s.front_h,s.publication_sequence,s.publication_ns};
        return visitor(ctx,&frame)==1?1:0;
    }
    static void discover_frame(void *opaque,calldata_t *args){
        auto *p=static_cast<synapse_gpu_frame_provider_v1 *>(calldata_ptr(args,"provider"));
        if(!p || p->size!=sizeof(*p) || p->abi!=SYNAPSE_GPU_FRAME_ABI_V1)return;
        p->context=opaque;p->visit=visit_frame;
    }
    GLsync fence=nullptr;
    uint32_t front_w=0,front_h=0,back_w=0,back_h=0;
    std::atomic<unsigned> received{0},dropped{0},rejected{0},submitted{0},published{0};
    unsigned removed=0,early_returned=0;
    void health(calldata_t *args){
        calldata_set_string(args,"state",failed.load(std::memory_order_relaxed)?"failed":
            stop.load(std::memory_order_relaxed)?"retired":width.load(std::memory_order_relaxed)?"live":"waiting");
        const char *fenceMode="polling";
#ifdef APPBRIDGE_VULKAN_PROBE
        if(probe_native_fence)fenceMode=!native_checked.load(std::memory_order_relaxed)?"native-pending":
            native_supported.load(std::memory_order_relaxed)?"native":"polling-fallback";
        calldata_set_int(args,"fallbacks",native_fallbacks.load(std::memory_order_relaxed));
#else
        calldata_set_int(args,"fallbacks",0);
#endif
        calldata_set_string(args,"fence",fenceMode);
        calldata_set_int(args,"received",received.load(std::memory_order_relaxed));
        calldata_set_int(args,"published",published.load(std::memory_order_relaxed));
        calldata_set_int(args,"dropped",dropped.load(std::memory_order_relaxed));
        calldata_set_int(args,"rejected",rejected.load(std::memory_order_relaxed));
    }
    static void health_call(void *opaque,calldata_t *args){
        calldata_set_int(args,"epoch",1);
        calldata_set_string(args,"audio","not-configured");calldata_set_int(args,"audio_blocks",0);
        static_cast<Source *>(opaque)->health(args);
    }
    ~Source(){
        stop.store(true);
        if(worker.joinable())worker.join();
        Graphics g;
        if(front)gs_texrender_destroy(front);
        if(back)gs_texrender_destroy(back);
    }
    void fail(const char *message){
        if(!failed)blog(LOG_WARNING,"[appbridge-display] %s (serial %s)",message,serial.c_str());
        failed=true;
    }
    void clear_visible(){
        Graphics g;
        width.store(0);height.store(0);
        front_w=front_h=0;
        publication_context=nullptr;publication_ns=0;
        if(front){gs_texrender_destroy(front);front=nullptr;}
    }
    // Worker alone owns all PW pointers. OBS graphics context serializes
    // GPU access and drawing. Only one producer buffer is held at a time.
    // Direct import keeps the PipeWire lease through GL completion.
    // Vulkan conversion instead returns the input after its own fence,
    // and retains the reusable output lease through GL completion.
    // A converted texture is borrowed from its allocation; direct import
    // remains owned by this transaction. Caller holds the graphics lock.
    void release_import(){
        if(imported){
#ifdef APPBRIDGE_VULKAN_PROBE
            if(!converted)
#endif
                gs_texture_destroy(imported);
            imported=nullptr;
        }
    }
    void finish(bool drain=false,bool requeue=true,bool publish=true){
#ifdef APPBRIDGE_VULKAN_PROBE
        finish_producer(drain,requeue,publish);
        finish_conversion(drain,requeue,publish);
#endif
        if(!pending)return;
#ifdef APPBRIDGE_VULKAN_PROBE
        if(native_watch && !drain && !native_mask){
            if(std::chrono::steady_clock::now()<native_deadline)return;
            // Event dispatch can lag behind the kernel fence during a
            // graphics stall. Check the actual owned fd once before
            // permanently disabling notifications. This is only a hint:
            // the authoritative GL sync check below still gates ownership.
            pollfd event{native_fd.value,POLLIN,0};
            if(poll(&event,1,0)>0){
                if(event.revents&(POLLERR|POLLHUP|POLLNVAL))native_mask|=SPA_IO_ERR;
                else if(event.revents&POLLIN){
                    native_mask|=SPA_IO_IN;
                    blog(LOG_INFO,"[appbridge-display] native wakeup recovered at deadline");
                }
            }
        }
#endif
        {
            Graphics g;
            if(!fence){glFinish();publish=false;}
            else {
                auto status=glClientWaitSync(fence,0,0);
                if(status==GL_TIMEOUT_EXPIRED && !drain){
#ifdef APPBRIDGE_VULKAN_PROBE
                    // Missing/early native notification: revert to the
                    // qualified polling path, never return the lease early.
                    if(native_watch){
                        blog(LOG_INFO,"[appbridge-display] native wakeup fallback: %s",
                            (native_mask&(SPA_IO_ERR|SPA_IO_HUP))?"io-error":
                            (native_mask&SPA_IO_IN)?"early":"deadline");
                        native_fallbacks.fetch_add(1,std::memory_order_relaxed);native_supported=false;disarm_native();
                    }
#endif
                    return;
                }
                if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED){
                    // Teardown or a fence error: conservatively finish before
                    // giving ownership back. Never use this on steady state.
                    glFinish();
                    if(status==GL_WAIT_FAILED){publish=false;fail("GPU fence wait failed");}
                }
                glDeleteSync(fence);fence=nullptr;
            }
            release_import();
            if(publish && back){
                std::swap(front,back);std::swap(front_w,back_w);std::swap(front_h,back_h);
                width.store(front_w);height.store(front_h);published.fetch_add(1,std::memory_order_relaxed);
                publication_context=gs_get_context();
                if(++publication_sequence==0)++publication_sequence;
                publication_ns=os_gettime_ns();
            }
        }
#ifdef APPBRIDGE_VULKAN_PROBE
        if(native_watch && !drain){
            if((native_mask&SPA_IO_IN)&&!(native_mask&(SPA_IO_ERR|SPA_IO_HUP)))++native_events;
            else{
                blog(LOG_INFO,"[appbridge-display] native wakeup fallback: %s",
                    (native_mask&(SPA_IO_ERR|SPA_IO_HUP))?"io-error":"deadline");
                native_fallbacks.fetch_add(1,std::memory_order_relaxed);native_supported=false;
            }
        }
        disarm_native();
        converted.reset();
#endif
        auto *b=lease;lease=nullptr;pending=false;
        if(b && requeue && stream && pw_stream_queue_buffer(stream,b)<0)fail("Cannot return PipeWire buffer");
    }
    void submit(pw_buffer *b){
        auto *buf=b->buffer;
        if(!buf){rejected.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(stream,b);return;}
        const auto *header=static_cast<const spa_meta_header *>(
            spa_buffer_find_meta_data(buf,SPA_META_Header,sizeof(spa_meta_header)));
        if(!negotiated || buf->n_datas!=1 ||
           (header && (header->flags&SPA_META_HEADER_FLAG_CORRUPTED))){
            rejected.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(stream,b);return;
        }
        int fds[4]{};
        uint32_t strides[4]{},offsets[4]{};
        uint64_t mods[4]{};
        for(uint32_t i=0;i<buf->n_datas;++i){
            const auto &d=buf->datas[i];
            if(d.type!=SPA_DATA_DmaBuf || d.fd<0 || d.fd>INT_MAX || !d.chunk ||
               !d.chunk->size || d.chunk->stride<=0 || d.mapoffset!=0 ||
               uint64_t(d.chunk->stride)<uint64_t(format.size.width)*4 ||
               uint64_t(d.chunk->offset)+uint64_t(d.chunk->stride)*(format.size.height-1)+uint64_t(format.size.width)*4>d.maxsize ||
               (d.chunk->flags&(SPA_CHUNK_FLAG_CORRUPTED|SPA_CHUNK_FLAG_EMPTY))){
                rejected.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(stream,b);return;
            }
            fds[i]=static_cast<int>(d.fd);strides[i]=d.chunk->stride;
            offsets[i]=d.chunk->offset;mods[i]=format.modifier;
        }
        const auto w=format.size.width,h=format.size.height;
#ifdef APPBRIDGE_VULKAN_PROBE
        if(probe_vulkan){
            try{
                producer_fence.emplace(fds[0]);
                producer_lease=b;producer_plane=fds[0];producer_w=w;producer_h=h;
                producer_offset=offsets[0];producer_stride=strides[0];++producer_accepted;
                producer_deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);
            }catch(const std::exception &e){
                rejected.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(stream,b);fail(e.what());
            }
            return;
        }
#endif
        submit_gl(b,w,h,fds,strides,offsets,mods);
    }
    void submit_gl(pw_buffer *b,uint32_t w,uint32_t h,int *fds,
                   uint32_t *strides,uint32_t *offsets,uint64_t *mods){
        const bool returned=b==nullptr;
        bool ok=false;
        {
            Graphics g;
#ifdef APPBRIDGE_VULKAN_PROBE
            if(converted)imported=converted->texture();
            else
#endif
            imported=gs_texture_create_from_dmabuf(w,h,DRM_FORMAT_XRGB8888,GS_BGRX,
                        1,fds,strides,offsets,
                        mods);
            if(imported){
                if(!back)back=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
                if(display_copy_opaque(back,imported,w,h)){
                    back_w=w;back_h=h;
                    fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                    glFlush();
                    if(fence){ok=true;submitted.fetch_add(1,std::memory_order_relaxed);pending=true;lease=returned?nullptr:b;}
                    else glFinish();
#ifdef APPBRIDGE_VULKAN_PROBE
                    if(ok)export_native_hint();
#endif
                }
                if(!ok){glFinish();release_import();}
            }
        }
#ifdef APPBRIDGE_VULKAN_PROBE
        if(ok)arm_native();
#endif
        if(!ok){
#ifdef APPBRIDGE_VULKAN_PROBE
            converted.reset();
#endif
            rejected.fetch_add(1,std::memory_order_relaxed);if(!returned)pw_stream_queue_buffer(stream,b);fail("DMA-BUF import/copy could not be submitted");
        }
    }
    static void process(void *opaque){
        auto &s=*static_cast<Source *>(opaque);
        pw_buffer *latest=nullptr;
        while(auto *b=pw_stream_dequeue_buffer(s.stream)){
            s.received.fetch_add(1,std::memory_order_relaxed);
            if(latest){s.dropped.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(s.stream,latest);}
            latest=b;
        }
        if(!latest)return;
        if(s.pending || s.failed || s.stop.load()
#ifdef APPBRIDGE_VULKAN_PROBE
           || s.vk_lease || s.producer_lease
#endif
           ){
            s.dropped.fetch_add(1,std::memory_order_relaxed);pw_stream_queue_buffer(s.stream,latest);return;
        }
        s.submit(latest);
    }
    static void remove_buffer(void *opaque,pw_buffer *b){
        auto &s=*static_cast<Source *>(opaque);
#ifdef APPBRIDGE_VULKAN_PROBE
        if(s.producer_lease==b){++s.removed;s.cancel_producer(false);}
        if(s.vk_lease==b){++s.removed;s.finish_conversion(true,false,false);}
#endif
        if(s.lease==b){++s.removed;s.finish(true,false,false);}
    }
    static void state(void *opaque,pw_stream_state old,pw_stream_state next,const char *error){
        auto &s=*static_cast<Source *>(opaque);
        blog(LOG_INFO,"[appbridge-display] %s -> %s",pw_stream_state_as_string(old),pw_stream_state_as_string(next));
        if(next==PW_STREAM_STATE_ERROR)s.fail(error?error:"PipeWire stream error");
        if(next==PW_STREAM_STATE_UNCONNECTED && old!=PW_STREAM_STATE_CONNECTING && !s.stop.load())s.fail("Video node disconnected");
    }
    static void param(void *opaque,uint32_t id,const spa_pod *p){
        auto &s=*static_cast<Source *>(opaque);
        if(id!=SPA_PARAM_Format)return;
        s.finish(true,true,false);s.clear_visible();s.negotiated=false;
        if(!p)return;
        spa_video_info_raw f{};
        if(spa_format_video_raw_parse(p,&f)<0 || f.format!=SPA_VIDEO_FORMAT_BGRx ||
           !f.size.width || !f.size.height || f.size.width>7680 || f.size.height>4320){
            s.fail("Unsupported negotiated video mode");return;
        }
        if(!spa_pod_find_prop(p,nullptr,SPA_FORMAT_VIDEO_modifier)){
            s.fail("Negotiated non-DMA-BUF format");return;
        }
        bool supported=false;
        for(auto m:s.modifiers)if(m==f.modifier)supported=true;
        if(f.modifier!=DRM_FORMAT_MOD_LINEAR || (!supported && !s.probe_unadvertised_linear
#ifdef APPBRIDGE_VULKAN_PROBE
            && !s.probe_vulkan
#endif
            )){
            s.fail("Unsupported DRM modifier");return;
        }
        s.format=f;
        uint8_t storage[512];spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof(storage));
        const spa_pod *params[]={
            static_cast<const spa_pod *>(spa_pod_builder_add_object(&b,SPA_TYPE_OBJECT_ParamBuffers,SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_buffers,SPA_POD_CHOICE_RANGE_Int(4,2,8),
                SPA_PARAM_BUFFERS_blocks,SPA_POD_CHOICE_RANGE_Int(1,1,4),
                SPA_PARAM_BUFFERS_size,SPA_POD_CHOICE_RANGE_Int(0,0,INT32_MAX),
                SPA_PARAM_BUFFERS_stride,SPA_POD_CHOICE_RANGE_Int(0,0,INT32_MAX),
                SPA_PARAM_BUFFERS_dataType,SPA_POD_CHOICE_FLAGS_Int(1<<SPA_DATA_DmaBuf))),
            static_cast<const spa_pod *>(spa_pod_builder_add_object(&b,SPA_TYPE_OBJECT_ParamMeta,SPA_PARAM_Meta,
                SPA_PARAM_META_type,SPA_POD_Id(SPA_META_Header),SPA_PARAM_META_size,SPA_POD_Int(sizeof(spa_meta_header))))
        };
        if(pw_stream_update_params(s.stream,params,2)<0){s.fail("Cannot request DMA-BUF buffers");return;}
        s.negotiated=true;
        blog(LOG_INFO,"[appbridge-display] negotiated %ux%u BGRx modifier=0x%llx",
            f.size.width,f.size.height,static_cast<unsigned long long>(f.modifier));
    }
    static void node_info(void *opaque,const pw_node_info *info){
        auto &s=*static_cast<Source *>(opaque);
        // Subsequent info notifications can carry only changed properties.
        // This proxy is bound to the validated global object and removal is
        // handled separately; never reinterpret partial updates as a new node.
        if(s.node_verified || !info || !info->props)return;
        auto *props=info->props;
        const char *node=spa_dict_lookup(props,PW_KEY_NODE_NAME);
        if(!same(spa_dict_lookup(props,PW_KEY_OBJECT_SERIAL),s.serial.c_str()) ||
           !same(spa_dict_lookup(props,PW_KEY_MEDIA_CLASS),"Video/Source") ||
           !same(spa_dict_lookup(props,PW_KEY_MEDIA_NAME),"gamescope") ||
           !(same(node,"gamescope") || same(node,"gamescope-brokey"))){
            s.fail("Target node info is not a Gamescope video source");return;
        }
        s.node_verified=true;
    }
    static void global(void *opaque,uint32_t id,uint32_t,const char *type,uint32_t version,const spa_dict *props){
        auto &s=*static_cast<Source *>(opaque);
        if(!props || !same(type,PW_TYPE_INTERFACE_Node))return;
        if(!same(spa_dict_lookup(props,PW_KEY_OBJECT_SERIAL),s.serial.c_str()))return;
        if(s.matched){s.fail("Duplicate target serial");return;}
        s.matched=true;s.target=id;
        // Registry advertisements omit some node properties. Bind the
        // exact serial and verify its complete node info before capture.
        s.target_node=static_cast<pw_node *>(pw_registry_bind(s.registry,id,PW_TYPE_INTERFACE_Node,
            std::min(version,uint32_t(PW_VERSION_NODE)),0));
        if(!s.target_node){s.fail("Cannot bind target node");return;}
        static const auto events=[] {pw_node_events e{};e.version=PW_VERSION_NODE_EVENTS;e.info=node_info;return e;}();
        pw_node_add_listener(s.target_node,&s.node_hook,&events,&s);
    }
    static void global_remove(void *opaque,uint32_t id){
        auto &s=*static_cast<Source *>(opaque);
        if(s.matched && id==s.target)s.fail("Target video node removed");
    }
    static void done(void *opaque,uint32_t id,int seq){
        auto &s=*static_cast<Source *>(opaque);
        if(id==PW_ID_CORE && seq==s.sync_seq)s.registry_done=true;
    }
    static void error(void *opaque,uint32_t id,int,int,const char *message){
        auto &s=*static_cast<Source *>(opaque);
        if(id==PW_ID_CORE)s.fail(message?message:"PipeWire core failed");
    }
    bool query_formats(){
        Graphics g;
        gs_dmabuf_flags flags=GS_DMABUF_FLAG_NONE;
        uint32_t *formats=nullptr;size_t count=0;
        if(!gs_query_dmabuf_capabilities(&flags,&formats,&count))return false;
        bool supported=false;
        for(size_t i=0;i<count;++i)if(formats[i]==DRM_FORMAT_XRGB8888)supported=true;
        bfree(formats);
        if(!supported)return false;
        implicit=(flags&GS_DMABUF_FLAG_IMPLICIT_MODIFIERS_SUPPORTED)!=0;
        uint64_t *mods=nullptr;size_t n=0;
        if(gs_query_dmabuf_modifiers_for_format(DRM_FORMAT_XRGB8888,&mods,&n)){
            if(n>0 && n<=256)modifiers.assign(mods,mods+n);
        }
        bfree(mods);
        for(auto m:modifiers)blog(LOG_INFO,"[appbridge-display] EGL modifier 0x%llx",static_cast<unsigned long long>(m));
        blog(LOG_INFO,"[appbridge-display] EGL implicit=%d",implicit);
        const bool linear=std::find(modifiers.begin(),modifiers.end(),DRM_FORMAT_MOD_LINEAR)!=modifiers.end();
        if(!linear && probe_unadvertised_linear)
            blog(LOG_WARNING,"[appbridge-display] Diagnostic override: probing unadvertised linear EGL import");
        return linear || probe_unadvertised_linear
#ifdef APPBRIDGE_VULKAN_PROBE
            || probe_vulkan
#endif
            ;
    }
    const spa_pod *make_format(spa_pod_builder &b){
        spa_pod_frame object{},choice{};
        spa_rectangle preferred{1280,720},min{1,1},max{7680,4320};
        spa_fraction fps{0,1},min_fps{0,1},max_fps{360,1};
        spa_pod_builder_push_object(&b,&object,SPA_TYPE_OBJECT_Format,SPA_PARAM_EnumFormat);
        spa_pod_builder_add(&b,SPA_FORMAT_mediaType,SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype,SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format,SPA_POD_Id(SPA_VIDEO_FORMAT_BGRx),0);
        {
            spa_pod_builder_prop(&b,SPA_FORMAT_VIDEO_modifier,SPA_POD_PROP_FLAG_MANDATORY);
            spa_pod_builder_push_choice(&b,&choice,SPA_CHOICE_Enum,0);
            spa_pod_builder_long(&b,DRM_FORMAT_MOD_LINEAR);
            spa_pod_builder_long(&b,DRM_FORMAT_MOD_LINEAR);
            spa_pod_builder_pop(&b,&choice);
        }
        spa_pod_builder_add(&b,SPA_FORMAT_VIDEO_size,SPA_POD_CHOICE_RANGE_Rectangle(&preferred,&min,&max),
            SPA_FORMAT_VIDEO_framerate,SPA_POD_CHOICE_RANGE_Fraction(&fps,&min_fps,&max_fps),0);
        return static_cast<const spa_pod *>(spa_pod_builder_pop(&b,&object));
    }
    void run(){
#ifdef APPBRIDGE_VULKAN_PROBE
        if(probe_vulkan){
            try{converter=std::make_unique<appbridge::display::LinearConverter>();converter->init(vk_hints_enabled);}
            catch(const std::exception &e){fail(e.what());return;}
        }
#endif
        if(!query_formats()){fail("Gamescope linear DMA-BUF is not advertised by the OBS graphics importer");return;}
        mainloop=pw_main_loop_new(nullptr);
        if(!mainloop){fail("Cannot allocate PipeWire loop");return;}
        auto *loop=pw_main_loop_get_loop(mainloop);
        pw_loop_enter(loop);
        context=pw_context_new(loop,nullptr,0);
        if(context)core=pw_context_connect(context,nullptr,0);
        if(!core)fail("Cannot connect to local PipeWire");
        static const auto core_events=[] {pw_core_events e{};e.version=PW_VERSION_CORE_EVENTS;e.done=done;e.error=error;return e;}();
        static const auto registry_events=[] {pw_registry_events e{};e.version=PW_VERSION_REGISTRY_EVENTS;e.global=global;e.global_remove=global_remove;return e;}();
        static const auto stream_events=[] {pw_stream_events e{};e.version=PW_VERSION_STREAM_EVENTS;e.state_changed=state;e.param_changed=param;e.process=process;e.remove_buffer=remove_buffer;return e;}();
        if(core){
            pw_core_add_listener(core,&core_hook,&core_events,this);
            registry=pw_core_get_registry(core,PW_VERSION_REGISTRY,0);
            if(registry){
                pw_registry_add_listener(registry,&registry_hook,&registry_events,this);
                sync_seq=pw_core_sync(core,PW_ID_CORE,0);
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                while((!registry_done || (matched && !node_verified)) && !failed && !stop.load() && std::chrono::steady_clock::now()<deadline)
                    pw_loop_iterate(loop,20);
                if(!registry_done || !matched || !node_verified)fail("Requested Gamescope serial not verified");
            }else fail("Cannot inspect PipeWire registry");
        }
        if(!failed && !stop.load()){
            auto *props=pw_properties_new(PW_KEY_MEDIA_TYPE,"Video",PW_KEY_MEDIA_CATEGORY,"Capture",
                PW_KEY_MEDIA_ROLE,"Screen",PW_KEY_TARGET_OBJECT,serial.c_str(),PW_KEY_NODE_DONT_RECONNECT,"true",nullptr);
            stream=pw_stream_new(core,"AppBridge Virtual Display",props);
            if(!stream)fail("Cannot allocate PipeWire video stream");
            else {
                pw_stream_add_listener(stream,&stream_hook,&stream_events,this);
                uint8_t storage[8192];spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof(storage));
                const spa_pod *params[1]={make_format(b)};
                if(!params[0] ||
                    pw_stream_connect(stream,PW_DIRECTION_INPUT,PW_ID_ANY,
                        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT|PW_STREAM_FLAG_DONT_RECONNECT|PW_STREAM_FLAG_ASYNC),
                        params,1)<0)fail("Cannot connect DMA-BUF video stream");
                while(!failed && !stop.load()){
                    finish();
                    int wait_ms=pending?2:20;
#ifdef APPBRIDGE_VULKAN_PROBE
                    if(producer_lease){
                        const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(
                            producer_deadline-std::chrono::steady_clock::now()).count();
                        wait_ms=producer_watch?static_cast<int>(std::clamp<int64_t>(left+1,1,20)):2;
                    }
                    if(vk_lease){
                        wait_ms=2;
                        if(vk_hint_watch){
                            const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(
                                vk_hint_deadline-std::chrono::steady_clock::now()).count();
                            wait_ms=static_cast<int>(std::clamp<int64_t>(left+1,1,20));
                        }
                        if(vk_hint_immediate)wait_ms=0;
                    }
                    if(native_watch)wait_ms=20;
#endif
                    const int rc=pw_loop_iterate(loop,wait_ms);
                    if(rc<0 && rc!=-EINTR)fail("PipeWire loop failed");
                }
            }
        }
        finish(true,true,false);
        clear_visible();
        if(stream){pw_stream_disconnect(stream);pw_stream_destroy(stream);stream=nullptr;}
        if(target_node)pw_proxy_destroy(reinterpret_cast<pw_proxy *>(target_node));
        if(registry)pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if(core)pw_core_disconnect(core);
        if(context)pw_context_destroy(context);
        pw_loop_leave(loop);pw_main_loop_destroy(mainloop);
#ifdef APPBRIDGE_VULKAN_PROBE
        if(converter)blog(LOG_INFO,"[appbridge-display] Vulkan output allocations=%llu imports=%llu",
                         static_cast<unsigned long long>(converter->output_allocations()),
                         static_cast<unsigned long long>(converter->output_imports()));
        if(converter)blog(LOG_INFO,"[appbridge-display] Vulkan command allocations=%llu fences=%llu completed=%llu",
                         static_cast<unsigned long long>(converter->command_allocations()),
                         static_cast<unsigned long long>(converter->fence_allocations()),
                         static_cast<unsigned long long>(converter->completed_submissions()));
        if(probe_native_fence)blog(LOG_INFO,"[appbridge-display] native fences armed=%u events=%u fallbacks=%u",
                                   native_armed,native_events,native_fallbacks.load());
        if(probe_vulkan)blog(LOG_INFO,"[appbridge-display] Vulkan worker begun=%u polls=%u collected=%u drained=%u",
                             vk_begun,vk_polls,vk_collected,vk_drained);
        if(probe_vulkan)blog(LOG_INFO,"[appbridge-display] Vulkan hints armed=%u events=%u immediate=%u early=%u fallback=%u retired=%u",
                             vk_hint_armed,vk_hint_events,vk_hint_immediates,vk_hint_early,vk_hint_fallback,vk_hint_retired);
        if(probe_vulkan)blog(LOG_INFO,"[appbridge-display] Producer fences accepted=%u ready=%u deferred=%u cancelled=%u removed=%u errors=%u watches=%u fallback=%u",
            producer_accepted,producer_ready,producer_deferred,producer_cancelled,producer_removed,producer_errors,producer_watches,producer_fallback);
        // Drop the cached GL import and fd while the worker and OBS are live.
        converter.reset();
#endif
        blog(LOG_INFO,"[appbridge-display] stats received=%u dropped=%u rejected=%u submitted=%u published=%u removed=%u early_returned=%u",
             received.load(),dropped.load(),rejected.load(),submitted.load(),published.load(),removed,early_returned);
    }
};
const char *name(void *){return "AppBridge Virtual Display (Experimental)";}
void *create(obs_data_t *settings,obs_source_t *owner){
    auto s=std::make_unique<Source>();s->serial=obs_data_get_string(settings,"serial");
    s->probe_unadvertised_linear=obs_data_get_bool(settings,"diagnostic_force_linear");
#ifdef APPBRIDGE_VULKAN_PROBE
    s->probe_vulkan=obs_data_get_bool(settings,"diagnostic_vulkan");
    s->probe_native_fence=s->probe_vulkan&&obs_data_get_bool(settings,"diagnostic_native_fence");
    s->vk_hints_enabled=!obs_data_get_bool(settings,"diagnostic_vulkan_polling");
#endif
    proc_handler_add(obs_source_get_proc_handler(owner),SYNAPSE_GPU_FRAME_DECL_V1,Source::discover_frame,s.get());
    proc_handler_add(obs_source_get_proc_handler(owner),"void appbridge_display_health_v1(out int epoch, out string state, out string fence, out int received, out int published, out int dropped, out int rejected, out int fallbacks, out string audio, out int audio_blocks)",Source::health_call,s.get());
    if(!serial_valid(s->serial)){blog(LOG_WARNING,"[appbridge-display] Invalid PipeWire serial");return s.release();}
    try{s->worker=std::thread([p=s.get()]{p->run();});}
    catch(...){blog(LOG_ERROR,"[appbridge-display] Cannot start worker");}
    return s.release();
}
void destroy(void *p){delete static_cast<Source *>(p);}
uint32_t width(void *p){return static_cast<Source *>(p)->width.load();}
uint32_t height(void *p){return static_cast<Source *>(p)->height.load();}
void render(void *p,gs_effect_t *effect){
    auto &s=*static_cast<Source *>(p);
    // This callback is already inside the same OBS graphics context.
    if(s.front && s.front_w && s.front_h){
        auto *texture=gs_texrender_get_texture(s.front);
        if(texture){
            gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),texture);
            gs_draw_sprite(texture,0,s.front_w,s.front_h);
        }
    }
}
// The existing PipeWire adapter owns capture negotiation and timestamps.
// This child has no mixer tracks; forward its resampled data only once.
struct AudioRelay {
    obs_source_t *owner=nullptr,*child=nullptr;
    obs_audio_info format{};
    std::atomic<bool> forwarding{false};
    std::atomic<uint64_t> blocks{0},last{0};
    bool activated=false;
    static void captured(void *opaque,obs_source_t *,const audio_data *data,bool muted){
        auto &s=*static_cast<AudioRelay *>(opaque);
        if(!s.forwarding.load(std::memory_order_acquire) || muted || !data || !data->frames ||
            !data->data[0] || !data->timestamp)return;
        obs_source_audio out{};
        out.frames=data->frames;out.timestamp=data->timestamp;
        out.samples_per_sec=s.format.samples_per_sec;
        out.speakers=s.format.speakers;out.format=AUDIO_FORMAT_FLOAT_PLANAR;
        for(size_t i=0;i<MAX_AV_PLANES;++i)out.data[i]=data->data[i];
        obs_source_output_audio(s.owner,&out);
        s.blocks.fetch_add(1,std::memory_order_relaxed);
        s.last.store(os_gettime_ns(),std::memory_order_relaxed);
    }
    AudioRelay(obs_source_t *parent,const std::string &sink):owner(parent){
        if(!obs_get_audio_info(&format))return;
        const char *id=nullptr;bool found=false;
        for(size_t i=0;obs_enum_input_types(i,&id);++i)
            if(id && !strcmp(id,"pipewire_audio_output_capture")){found=true;break;}
        if(!found)return;
        auto *settings=obs_data_create();
        obs_data_set_string(settings,"TargetName",sink.c_str());
        obs_data_set_int(settings,"TargetId",0);
        child=obs_source_create_private("pipewire_audio_output_capture","AppBridge private session audio",settings);
        obs_data_release(settings);
        if(!child)return;
        obs_source_set_audio_mixers(child,0);
        obs_source_set_monitoring_type(child,OBS_MONITORING_TYPE_NONE);
        obs_source_add_audio_capture_callback(child,captured,this);
        obs_source_inc_active(child);activated=true;
    }
    ~AudioRelay(){
        forwarding.store(false,std::memory_order_release);
        if(child){
            // Removal synchronizes with an in-flight capture callback.
            obs_source_remove_audio_capture_callback(child,captured,this);
            if(activated)obs_source_dec_active(child);
            obs_source_release(child);
        }
    }
    const char *state()const{
        if(!child)return "provider-unavailable";
        const auto stamp=last.load(std::memory_order_relaxed),now=os_gettime_ns();
        return stamp && now>=stamp && now-stamp<500000000ULL?"receiving":"waiting";
    }
};
// The managed input owns a stable OBS source and scoped GPU-provider
// context. Only its private capture transaction is replaced. The
// supervisor never waits for a worker while holding OBS graphics.
struct ManagedSource {
    std::atomic<bool> stopping{false};
    std::atomic<graphics_t *> context{nullptr};
    std::mutex pointerMutex,waitMutex;
    std::condition_variable wake;
    std::thread supervisor;
    std::unique_ptr<Source> active;
    std::unique_ptr<AudioRelay> audio;
    obs_source_t *owner=nullptr;
    bool withAudio=false;
    uint64_t sequence=0,epoch=0;
    void retire(){
        std::unique_ptr<Source> old;
        std::unique_ptr<AudioRelay> oldAudio;
        {
            Graphics g;
            std::lock_guard<std::mutex> lock(pointerMutex);
            if(audio){
                audio->forwarding.store(false,std::memory_order_release);
                oldAudio=std::move(audio);
            }
            if(active){
                active->stop.store(true);
                sequence=active->publication_sequence;
                old=std::move(active);
            }
        }
        oldAudio.reset(); // Wait for the last old audio callback.
        old.reset(); // Includes the producer/GL fence drain, outside graphics.
    }
    void run(){
        using namespace appbridge::play;
        std::optional<Endpoint> previous;
        while(!stopping.load()){
            auto endpoint=discover();
            const bool changed=bool(endpoint)!=bool(previous) ||
                (endpoint && previous && (endpoint->serial!=previous->serial ||
                 endpoint->sink!=previous->sink || endpoint->native_fence!=previous->native_fence));
            if(changed){
                retire();
                previous=endpoint;
                if(endpoint && !stopping.load()){
                    // Recheck after the old session has drained.
                    auto current=discover();
                    if(!current || current->serial!=endpoint->serial ||
                        current->sink!=endpoint->sink || current->native_fence!=endpoint->native_fence){
                        previous.reset();
                        continue;
                    }
                    auto next=std::make_unique<Source>();
                    next->serial=endpoint->serial;
#ifdef APPBRIDGE_VULKAN_PROBE
                    next->probe_vulkan=true;
                    next->probe_native_fence=endpoint->native_fence;
#endif
                    next->publication_sequence=sequence;
                    auto nextAudio=withAudio?std::make_unique<AudioRelay>(owner,endpoint->sink):nullptr;
                    // Never enable a session that changed during preparation.
                    current=discover();
                    if(!current || current->serial!=endpoint->serial ||
                        current->sink!=endpoint->sink || current->native_fence!=endpoint->native_fence ||
                        stopping.load()){previous.reset();continue;}
                    try{next->worker=std::thread([p=next.get()]{p->run();});}
                    catch(...){blog(LOG_ERROR,"[appbridge-display] Cannot start managed worker");}
                    {
                        Graphics g;
                        std::lock_guard<std::mutex> lock(pointerMutex);
                        context=gs_get_context();
                        active=std::move(next);
                        audio=std::move(nextAudio);
                        if(audio)audio->forwarding.store(true,std::memory_order_release);
                        ++epoch;
                    }
                }
            }
            std::unique_lock<std::mutex> lock(waitMutex);
            wake.wait_for(lock,std::chrono::milliseconds(200),[this]{return stopping.load();});
        }
        retire();
        context=nullptr;
    }
    ~ManagedSource(){
        stopping=true;wake.notify_all();
        if(supervisor.joinable())supervisor.join();
    }
    static void health_call(void *opaque,calldata_t *args){
        auto &s=*static_cast<ManagedSource *>(opaque);
        std::lock_guard<std::mutex> lock(s.pointerMutex);
        calldata_set_int(args,"epoch",s.epoch);
        calldata_set_string(args,"audio",s.withAudio?(s.audio?s.audio->state():"idle"):"not-configured");
        calldata_set_int(args,"audio_blocks",s.audio?s.audio->blocks.load(std::memory_order_relaxed):0);
        if(s.active)s.active->health(args);
        else{
            calldata_set_string(args,"state","idle");calldata_set_string(args,"fence","none");
            for(auto key:{"received","published","dropped","rejected","fallbacks"})calldata_set_int(args,key,0);
        }
    }
    static int visit(void *opaque,synapse_gpu_frame_visitor_v1 visitor,void *ctx){
        auto &self=*static_cast<ManagedSource *>(opaque);
        // The active pointer is immutable while this OBS context is held.
        auto *current=gs_get_context();
        if(!current || current!=self.context.load() || !self.active)return 0;
        return Source::visit_frame(self.active.get(),visitor,ctx);
    }
    static void discover_frame(void *opaque,calldata_t *args){
        auto *p=static_cast<synapse_gpu_frame_provider_v1 *>(calldata_ptr(args,"provider"));
        if(!p || p->size!=sizeof(*p) || p->abi!=SYNAPSE_GPU_FRAME_ABI_V1)return;
        p->context=opaque;p->visit=visit;
    }
};
const char *managed_name(void *){return "AppBridge Persistent Display";}
void *managed_create_impl(obs_source_t *owner,bool withAudio){
    auto s=std::make_unique<ManagedSource>();
    s->owner=owner;s->withAudio=withAudio;
    proc_handler_add(obs_source_get_proc_handler(owner),SYNAPSE_GPU_FRAME_DECL_V1,ManagedSource::discover_frame,s.get());
    proc_handler_add(obs_source_get_proc_handler(owner),"void appbridge_display_health_v1(out int epoch, out string state, out string fence, out int received, out int published, out int dropped, out int rejected, out int fallbacks, out string audio, out int audio_blocks)",ManagedSource::health_call,s.get());
    try{s->supervisor=std::thread([p=s.get()]{p->run();});}
    catch(...){blog(LOG_ERROR,"[appbridge-display] Cannot start managed supervisor");}
    return s.release();
}
void *managed_create(obs_data_t *,obs_source_t *owner){return managed_create_impl(owner,false);}
const char *channel_name(void *){return "AppBridge Persistent Channel (A/V)";}
void *channel_create(obs_data_t *,obs_source_t *owner){return managed_create_impl(owner,true);}
void managed_destroy(void *p){delete static_cast<ManagedSource *>(p);}
uint32_t managed_width(void *p){
    auto &s=*static_cast<ManagedSource *>(p);
    std::lock_guard<std::mutex> lock(s.pointerMutex);
    return s.active?s.active->width.load():0;
}
uint32_t managed_height(void *p){
    auto &s=*static_cast<ManagedSource *>(p);
    std::lock_guard<std::mutex> lock(s.pointerMutex);
    return s.active?s.active->height.load():0;
}
void managed_render(void *p,gs_effect_t *effect){
    auto &s=*static_cast<ManagedSource *>(p);
    if(s.active)render(s.active.get(),effect);
}
obs_properties_t *properties(void *){
    auto *p=obs_properties_create();
    auto *serial=obs_properties_add_text(p,"serial","Gamescope PipeWire object serial",OBS_TEXT_DEFAULT);
    obs_property_set_long_description(serial,"Experimental; set on source creation. Recreate source to change node.");
    return p;
}
}
bool obs_module_load(){
    pw_init(nullptr,nullptr);
    obs_source_info i{};i.id="appbridge_virtual_display";i.type=OBS_SOURCE_TYPE_INPUT;
    i.output_flags=OBS_SOURCE_VIDEO;i.get_name=name;i.create=create;i.destroy=destroy;
    i.get_width=width;i.get_height=height;i.video_render=render;i.get_properties=properties;
    obs_register_source(&i);
    obs_source_info managed{};
    managed.id="appbridge_managed_display";managed.type=OBS_SOURCE_TYPE_INPUT;
    managed.output_flags=OBS_SOURCE_VIDEO;managed.get_name=managed_name;
    managed.create=managed_create;managed.destroy=managed_destroy;
    managed.get_width=managed_width;managed.get_height=managed_height;managed.video_render=managed_render;
    obs_register_source(&managed);
    managed.id="appbridge_managed_channel";
    managed.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_AUDIO;
    managed.get_name=channel_name;managed.create=channel_create;
    obs_register_source(&managed);return true;
}
