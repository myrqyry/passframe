// Explicitly started Mutter virtual monitor source. SDR BGRx, implicit producer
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
#include <charconv>
#include <cstring>
#include <climits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "session.hpp"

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
    std::atomic<bool> stop{false},running{false},failed{false};
    std::mutex control,error_lock;
    std::string last_error;
    bool retiring=false;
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
    uint32_t target=PW_ID_ANY;
    spa_video_info_raw format{};
    std::vector<uint64_t> modifiers;
    uint32_t owned_node=PW_ID_ANY;
    pw_buffer *lease=nullptr;
    gs_texture_t *imported=nullptr;
    gs_texrender_t *front=nullptr,*back=nullptr;
    GLsync fence=nullptr;
    uint32_t front_w=0,front_h=0,back_w=0,back_h=0;
    unsigned received=0,dropped=0,rejected=0,submitted=0,published=0,removed=0;
    ~Source(){
        stop.store(true);
        if(worker.joinable())worker.join();
        Graphics g;
        if(front)gs_texrender_destroy(front);
        if(back)gs_texrender_destroy(back);
    }
    void fail(const char *message){
        if(retiring)return;
        if(!failed.exchange(true)){
            {std::lock_guard<std::mutex> lock(error_lock);last_error=message;}
            blog(LOG_WARNING,"[appbridge-mutter] %s (serial %s)",message,serial.c_str());
        }
    }
    void clear_visible(){
        Graphics g;
        width.store(0);height.store(0);
        front_w=front_h=0;
        if(front){gs_texrender_destroy(front);front=nullptr;}
        if(back){gs_texrender_destroy(back);back=nullptr;}
        back_w=back_h=0;
    }
    // Worker alone owns all PW pointers. OBS graphics context serializes
    // GPU access and drawing. Only one producer buffer is held at a time.
    // Never queue the buffer before copy completion, even on teardown.
    void finish(bool drain=false,bool requeue=true,bool publish=true){
        if(!lease)return;
        {
            Graphics g;
            if(!fence){glFinish();publish=false;}
            else {
                auto status=glClientWaitSync(fence,0,0);
                if(status==GL_TIMEOUT_EXPIRED && !drain)return;
                if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED){
                    // Teardown or a fence error: conservatively finish before
                    // giving ownership back. Never use this on steady state.
                    glFinish();
                    if(status==GL_WAIT_FAILED){publish=false;fail("GPU fence wait failed");}
                }
                glDeleteSync(fence);fence=nullptr;
            }
            if(imported){gs_texture_destroy(imported);imported=nullptr;}
            if(publish && back){
                std::swap(front,back);std::swap(front_w,back_w);std::swap(front_h,back_h);
                width.store(front_w);height.store(front_h);++published;
            }
        }
        auto *b=lease;lease=nullptr;
        if(requeue && stream && pw_stream_queue_buffer(stream,b)<0)fail("Cannot return PipeWire buffer");
    }
    void submit(pw_buffer *b){
        auto *buf=b->buffer;
        if(!buf){++rejected;pw_stream_queue_buffer(stream,b);return;}
        const auto *header=static_cast<const spa_meta_header *>(
            spa_buffer_find_meta_data(buf,SPA_META_Header,sizeof(spa_meta_header)));
        if(!negotiated || buf->n_datas!=1 ||
           (header && (header->flags&SPA_META_HEADER_FLAG_CORRUPTED))){
            ++rejected;pw_stream_queue_buffer(stream,b);return;
        }
        int fds[4]{};
        uint32_t strides[4]{},offsets[4]{};
        uint64_t mods[4]{};
        for(uint32_t i=0;i<buf->n_datas;++i){
            const auto &d=buf->datas[i];
            if(d.type!=SPA_DATA_DmaBuf || d.fd<0 || d.fd>INT_MAX || !d.chunk ||
               !d.chunk->size || d.chunk->stride<=0 || d.mapoffset!=0 ||
               uint64_t(d.chunk->stride)<uint64_t(format.size.width)*4 ||
               d.chunk->offset>=d.maxsize ||
               (d.chunk->flags&(SPA_CHUNK_FLAG_CORRUPTED|SPA_CHUNK_FLAG_EMPTY))){
                ++rejected;pw_stream_queue_buffer(stream,b);return;
            }
            fds[i]=static_cast<int>(d.fd);strides[i]=d.chunk->stride;
            offsets[i]=d.chunk->offset;mods[i]=format.modifier;
        }
        const auto w=format.size.width,h=format.size.height;
        bool ok=false;
        {
            Graphics g;
            imported=gs_texture_create_from_dmabuf(w,h,DRM_FORMAT_XRGB8888,GS_BGRX,
                        buf->n_datas,fds,strides,offsets,
                        mods);
            if(imported){
                if(!back)back=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
                auto *effect=obs_get_base_effect(OBS_EFFECT_OPAQUE);
                bool drawn=false;
                if(back)gs_texrender_reset(back);
                if(effect && back && gs_texrender_begin(back,w,h)){
                    gs_matrix_push();gs_matrix_identity();gs_ortho(0,float(w),0,float(h),-100,100);
                    const bool srgb=gs_framebuffer_srgb_enabled();gs_enable_framebuffer_srgb(false);
                    gs_blend_state_push();gs_enable_blending(false);
                    gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),imported);
                    while(gs_effect_loop(effect,"Draw")){gs_draw_sprite(imported,0,w,h);drawn=true;}
                    gs_blend_state_pop();gs_enable_framebuffer_srgb(srgb);gs_matrix_pop();gs_texrender_end(back);
                }
                if(drawn){
                    back_w=w;back_h=h;
                    fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                    glFlush();
                    if(fence){ok=true;++submitted;lease=b;}
                    else glFinish();
                }
                if(!ok){glFinish();gs_texture_destroy(imported);imported=nullptr;}
            }
        }
        if(!ok){++rejected;pw_stream_queue_buffer(stream,b);fail("DMA-BUF import/copy could not be submitted");}
    }
    static void process(void *opaque){
        auto &s=*static_cast<Source *>(opaque);
        pw_buffer *latest=nullptr;
        while(auto *b=pw_stream_dequeue_buffer(s.stream)){
            ++s.received;
            if(latest){++s.dropped;pw_stream_queue_buffer(s.stream,latest);}
            latest=b;
        }
        if(!latest)return;
        if(s.lease || s.failed || s.stop.load()){
            ++s.dropped;pw_stream_queue_buffer(s.stream,latest);return;
        }
        s.submit(latest);
    }
    static void remove_buffer(void *opaque,pw_buffer *b){
        auto &s=*static_cast<Source *>(opaque);
        if(s.lease==b){++s.removed;s.finish(true,false,false);}
    }
    static void state(void *opaque,pw_stream_state old,pw_stream_state next,const char *error){
        auto &s=*static_cast<Source *>(opaque);
        blog(LOG_INFO,"[appbridge-mutter] %s -> %s",pw_stream_state_as_string(old),pw_stream_state_as_string(next));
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
           f.size.width!=1280 || f.size.height!=720){
            s.fail("Unsupported negotiated video mode");return;
        }
        if(!spa_pod_find_prop(p,nullptr,SPA_FORMAT_VIDEO_modifier)){
            s.fail("Negotiated non-DMA-BUF format");return;
        }
        bool supported=false;
        for(auto m:s.modifiers)if(m==f.modifier)supported=true;
        if(!supported || f.modifier==DRM_FORMAT_MOD_INVALID){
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
        blog(LOG_INFO,"[appbridge-mutter] negotiated %ux%u BGRx modifier=0x%llx",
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
           !same(spa_dict_lookup(props,PW_KEY_MEDIA_CLASS),"Stream/Output/Video") ||
           !same(spa_dict_lookup(props,PW_KEY_MEDIA_NAME),"meta-screen-cast-src") ||
           !same(node,"gnome-shell")){
            s.fail("Target is not the owned Mutter screencast stream");return;
        }
        s.node_verified=true;
    }
    static void global(void *opaque,uint32_t id,uint32_t,const char *type,uint32_t version,const spa_dict *props){
        auto &s=*static_cast<Source *>(opaque);
        if(!props || !same(type,PW_TYPE_INTERFACE_Node))return;
        if(id!=s.owned_node)return;
        const auto *value=spa_dict_lookup(props,PW_KEY_OBJECT_SERIAL);
        if(!value || !serial_valid(value)){s.fail("Missing owned node serial");return;}
        s.serial=value;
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
        uint64_t *mods=nullptr;size_t n=0;
        if(gs_query_dmabuf_modifiers_for_format(DRM_FORMAT_XRGB8888,&mods,&n)){
            if(n>0 && n<=256)modifiers.assign(mods,mods+n);
        }
        bfree(mods);
        modifiers.erase(std::remove(modifiers.begin(),modifiers.end(),DRM_FORMAT_MOD_INVALID),modifiers.end());
        return !modifiers.empty();
    }
    const spa_pod *make_format(spa_pod_builder &b){
        spa_pod_frame object{},choice{};
        spa_rectangle preferred{1280,720};
        spa_fraction fps{0,1},max_fps{60,1};
        spa_pod_builder_push_object(&b,&object,SPA_TYPE_OBJECT_Format,SPA_PARAM_EnumFormat);
        spa_pod_builder_add(&b,SPA_FORMAT_mediaType,SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype,SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format,SPA_POD_Id(SPA_VIDEO_FORMAT_BGRx),0);
        {
            spa_pod_builder_prop(&b,SPA_FORMAT_VIDEO_modifier,SPA_POD_PROP_FLAG_MANDATORY);
            spa_pod_builder_push_choice(&b,&choice,SPA_CHOICE_Enum,0);
            spa_pod_builder_long(&b,modifiers.front());
            for(auto m:modifiers)spa_pod_builder_long(&b,m);
            spa_pod_builder_pop(&b,&choice);
        }
        spa_pod_builder_add(&b,SPA_FORMAT_VIDEO_size,SPA_POD_Rectangle(&preferred),
            SPA_FORMAT_VIDEO_framerate,SPA_POD_Fraction(&fps),SPA_FORMAT_VIDEO_maxFramerate,SPA_POD_Fraction(&max_fps),0);
        return static_cast<const spa_pod *>(spa_pod_builder_pop(&b,&object));
    }
    void run(){
        if(!query_formats()){fail("No explicit OBS DMA-BUF importer modifiers");return;}
        MutterSession owner;
        if(!owner.start(stop,owned_node)){if(!stop)fail(owner.error.c_str());return;}
        blog(LOG_INFO,"[appbridge-mutter] Owned stream node %u",owned_node);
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
                if(!registry_done || !matched || !node_verified)fail("Owned Mutter stream serial not verified");
            }else fail("Cannot inspect PipeWire registry");
        }
        if(!failed && !stop.load()){
            auto *props=pw_properties_new(PW_KEY_MEDIA_TYPE,"Video",PW_KEY_MEDIA_CATEGORY,"Capture",
                PW_KEY_MEDIA_ROLE,"Screen",PW_KEY_TARGET_OBJECT,serial.c_str(),PW_KEY_NODE_DONT_RECONNECT,"true",nullptr);
            stream=pw_stream_new(core,"AppBridge Mutter Virtual Display",props);
            if(!stream)fail("Cannot allocate PipeWire video stream");
            else {
                pw_stream_add_listener(stream,&stream_hook,&stream_events,this);
                uint8_t storage[8192];spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof(storage));
                const spa_pod *params[1]={make_format(b)};
                if(!params[0] ||
                    pw_stream_connect(stream,PW_DIRECTION_INPUT,PW_ID_ANY,
                        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT|PW_STREAM_FLAG_DONT_RECONNECT|PW_STREAM_FLAG_ASYNC),
                        params,1)<0)fail("Cannot connect DMA-BUF video stream");
                const auto startup_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
                while(!failed && !stop.load()){
                    if(!published && std::chrono::steady_clock::now()>=startup_deadline){fail("No completed GPU frame before startup deadline");break;}
                    owner.pump();if(!owner.alive()){fail("Compositor session lost");break;}
                    finish();
                    const int rc=pw_loop_iterate(loop,lease?2:20);
                    if(rc<0 && rc!=-EINTR)fail("PipeWire loop failed");
                }
            }
        }
        finish(true,true,false);
        retiring=true;
        clear_visible();
        if(stream){pw_stream_disconnect(stream);pw_stream_destroy(stream);stream=nullptr;}
        if(target_node)pw_proxy_destroy(reinterpret_cast<pw_proxy *>(target_node));
        if(registry)pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if(core)pw_core_disconnect(core);
        if(context)pw_context_destroy(context);
        pw_loop_leave(loop);pw_main_loop_destroy(mainloop);
        mainloop=nullptr;context=nullptr;core=nullptr;registry=nullptr;target_node=nullptr;
        blog(LOG_INFO,"[appbridge-mutter] stats received=%u dropped=%u rejected=%u submitted=%u published=%u removed=%u",
             received,dropped,rejected,submitted,published,removed);
    }
};
const char *name(void *){return "AppBridge Mutter Virtual Monitor (Experimental)";}
void status_proc(void *p,calldata_t *data){
    auto &s=*static_cast<Source *>(p);
    std::lock_guard<std::mutex> lock(s.control);
    const char *state=s.running.load()?(s.stop.load()?"stopping":s.width.load()?"active":"starting"):(s.failed.load()?"failed":"idle");
    calldata_set_string(data,"state",state);
    {std::lock_guard<std::mutex> error(s.error_lock);calldata_set_string(data,"error",s.last_error.c_str());}
}
bool start(obs_properties_t *,obs_property_t *,void *);
bool stop(obs_properties_t *,obs_property_t *,void *);
void start_proc(void *p,calldata_t *){start(nullptr,nullptr,p);}
void stop_proc(void *p,calldata_t *){stop(nullptr,nullptr,p);}
void *create(obs_data_t *,obs_source_t *source){
    auto s=std::make_unique<Source>();
    proc_handler_add(obs_source_get_proc_handler(source),"void monitor_status(out string state, out string error)",status_proc,s.get());
    proc_handler_add(obs_source_get_proc_handler(source),"void monitor_start()",start_proc,s.get());
    proc_handler_add(obs_source_get_proc_handler(source),"void monitor_stop()",stop_proc,s.get());
    return s.release();
}
void destroy(void *p){delete static_cast<Source *>(p);}
uint32_t width(void *p){return static_cast<Source *>(p)->width.load();}
uint32_t height(void *p){return static_cast<Source *>(p)->height.load();}
void render(void *p,gs_effect_t *effect){
    auto &s=*static_cast<Source *>(p);
    if(s.front && s.front_w && s.front_h){
        auto *texture=gs_texrender_get_texture(s.front);
        if(texture){
            gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),texture);
            gs_draw_sprite(texture,0,s.front_w,s.front_h);
        }
    }
}
bool start(obs_properties_t *,obs_property_t *,void *p){
    auto &s=*static_cast<Source *>(p);
    std::lock_guard<std::mutex> lock(s.control);
    if(s.running.exchange(true))return false;
    if(s.worker.joinable())s.worker.join();
    s.stop=false;s.failed=false;s.retiring=false;
    {std::lock_guard<std::mutex> error(s.error_lock);s.last_error.clear();}
    s.registry_done=false;s.matched=false;s.negotiated=false;s.node_verified=false;
    s.target=PW_ID_ANY;s.owned_node=PW_ID_ANY;s.serial.clear();s.modifiers.clear();s.sync_seq=-1;
    s.core_hook={};s.registry_hook={};s.stream_hook={};s.node_hook={};
    s.received=s.dropped=s.rejected=s.submitted=s.published=s.removed=0;
    try{s.worker=std::thread([&s]{s.run();s.running=false;});}
    catch(...){s.fail("Cannot start worker");s.running=false;}
    return false;
}
bool stop(obs_properties_t *,obs_property_t *,void *p){
    auto &s=*static_cast<Source *>(p);
    std::lock_guard<std::mutex> lock(s.control);
    if(s.running)s.stop=true;
    return false;
}
obs_properties_t *properties(void *p){
    auto *props=obs_properties_create();
    if(!p)return props; // Type-level property queries have no source instance.
    auto *start_button=obs_properties_add_button2(props,"start","Create virtual monitor",start,p);
    obs_property_set_long_description(start_button,"Explicitly creates a 1280x720 virtual monitor on a compatible Mutter session. Never starts on scene load.");
    obs_properties_add_button2(props,"stop","Retire virtual monitor",stop,p);
    return props;
}
}
bool obs_module_load(){
    pw_init(nullptr,nullptr);
    obs_source_info i{};i.id="appbridge_mutter_virtual_display";i.type=OBS_SOURCE_TYPE_INPUT;
    i.output_flags=OBS_SOURCE_VIDEO;i.get_name=name;i.create=create;i.destroy=destroy;
    i.get_width=width;i.get_height=height;i.video_render=render;i.get_properties=properties;
    obs_register_source(&i);return true;
}
