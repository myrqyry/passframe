// Diagnostic receiver only; no CPU mapping or claims of GPU import.
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/buffers.h>
#include <spa/pod/builder.h>
#include <fcntl.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
#ifdef APPBRIDGE_OBS_IMPORT
#include "obs_import.hpp"
#endif
struct Probe {
#ifdef APPBRIDGE_OBS_IMPORT
    ObsImport obs;
    pw_buffer *lease=nullptr;
    uint64_t modifier=0;
    void finish(bool drain=false,bool requeue=true,bool publish=true){
        if(!lease)return;
        const int rc=obs.finish(drain,publish);
        if(!rc)return;
        auto *b=lease;lease=nullptr;
        if(rc<0){++invalid;failed=true;}
        else if(publish)++count;
        if(requeue && pw_stream_queue_buffer(stream,b)<0)failed=true;
    }
    static void remove(void *p,pw_buffer *b){
        auto &a=*static_cast<Probe*>(p);
        if(a.lease==b)a.finish(true,false,false);
    }
#endif
    pw_stream *stream=nullptr;
    unsigned count=0,invalid=0;
    bool negotiated=false,failed=false;
    std::vector<uint64_t> mods;
    static void state(void *p,pw_stream_state,pw_stream_state s,const char *error){
        auto &a=*static_cast<Probe*>(p);
        if(s==PW_STREAM_STATE_ERROR){a.failed=true;fprintf(stderr,"STREAM_ERROR %s\n",error?error:"");}
    }
    static void param(void *p,uint32_t id,const spa_pod *pod){
        auto &a=*static_cast<Probe*>(p);
        if(id!=SPA_PARAM_Format)return;
#ifdef APPBRIDGE_OBS_IMPORT
        a.finish(true,true,false);
        a.obs.ready=false;
#endif
        a.negotiated=false;
        if(!pod)return;
        spa_video_info_raw f{};
        if(spa_format_video_raw_parse(pod,&f)<0 || f.format!=SPA_VIDEO_FORMAT_BGRx ||
           f.size.width!=1280 || f.size.height!=720 ||
           !spa_pod_find_prop(pod,nullptr,SPA_FORMAT_VIDEO_modifier)){a.failed=true;return;}
        bool supported=false;
        for(auto m:a.mods)if(m==f.modifier)supported=true;
        if(!supported){a.failed=true;return;}
        uint8_t buf[512];spa_pod_builder b=SPA_POD_BUILDER_INIT(buf,sizeof(buf));
        const spa_pod *params[]={static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,SPA_TYPE_OBJECT_ParamBuffers,SPA_PARAM_Buffers,
            SPA_PARAM_BUFFERS_buffers,SPA_POD_CHOICE_RANGE_Int(4,2,8),
            SPA_PARAM_BUFFERS_blocks,SPA_POD_CHOICE_RANGE_Int(1,1,4),
            SPA_PARAM_BUFFERS_dataType,SPA_POD_CHOICE_FLAGS_Int(1<<SPA_DATA_DmaBuf)))};
        if(pw_stream_update_params(a.stream,params,1)<0){a.failed=true;return;}
#ifdef APPBRIDGE_OBS_IMPORT
        a.modifier=f.modifier;
#endif
        a.negotiated=true;
        printf("DMABUF_FORMAT modifier=%llu\n",(unsigned long long)f.modifier);fflush(stdout);
    }
    static void process(void *p){
        auto &a=*static_cast<Probe*>(p);
        auto *b=pw_stream_dequeue_buffer(a.stream);
        if(!b)return;
        bool valid=a.negotiated && b->buffer && b->buffer->n_datas>0 && b->buffer->n_datas<=4;
        if(valid)for(uint32_t i=0;i<b->buffer->n_datas;i++){
            auto &d=b->buffer->datas[i];
            valid=valid && d.type==SPA_DATA_DmaBuf && d.fd>=0 && fcntl(d.fd,F_GETFD)>=0 &&
                d.chunk && d.chunk->size>0;
        }
#ifdef APPBRIDGE_OBS_IMPORT
        if(a.lease){++a.obs.dropped;pw_stream_queue_buffer(a.stream,b);return;}
        if(valid && b->buffer->n_datas==1 && a.obs.submit(b->buffer->datas[0],a.modifier)){a.lease=b;return;}
        ++a.invalid;a.failed=true;
#else
        if(valid)++a.count;else ++a.invalid;
#endif
        pw_stream_queue_buffer(a.stream,b);
    }
};
int main(int argc,char **argv){
    if(argc<3 || argc>35)return 2;
    char *end=nullptr;
    auto serial=strtoull(argv[1],&end,10);
    if(!serial || *end)return 2;
    Probe p;
    for(int i=2;i<argc;i++){
        auto m=strtoull(argv[i],&end,10);
        if(*end)return 2;
        p.mods.push_back(m);
    }
#ifdef APPBRIDGE_OBS_IMPORT
    if(!p.obs.init(p.mods)){fprintf(stderr,"OBS_INIT_OR_MODIFIER_INTERSECTION_FAILED\n");return 1;}
#endif
    pw_init(nullptr,nullptr);
    auto *loop=pw_main_loop_new(nullptr);
    if(!loop)return 1;
    static const auto events=[] {pw_stream_events e{};e.version=PW_VERSION_STREAM_EVENTS;e.state_changed=Probe::state;e.param_changed=Probe::param;e.process=Probe::process;
#ifdef APPBRIDGE_OBS_IMPORT
        e.remove_buffer=Probe::remove;
#endif
        return e;}();
    p.stream=pw_stream_new_simple(pw_main_loop_get_loop(loop),"AppBridge Mutter DMA diagnostic",
        pw_properties_new(PW_KEY_MEDIA_TYPE,"Video",PW_KEY_MEDIA_CATEGORY,"Capture",PW_KEY_MEDIA_ROLE,"Screen",
          PW_KEY_TARGET_OBJECT,argv[1],PW_KEY_NODE_DONT_RECONNECT,"true",nullptr),&events,&p);
    if(!p.stream){pw_main_loop_destroy(loop);return 1;}
    uint8_t buf[4096];spa_pod_builder b=SPA_POD_BUILDER_INIT(buf,sizeof(buf));spa_pod_frame object{},choice{};
    spa_rectangle size{1280,720};spa_fraction fps{0,1},maxfps{60,1};
    spa_pod_builder_push_object(&b,&object,SPA_TYPE_OBJECT_Format,SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&b,SPA_FORMAT_mediaType,SPA_POD_Id(SPA_MEDIA_TYPE_video),SPA_FORMAT_mediaSubtype,SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format,SPA_POD_Id(SPA_VIDEO_FORMAT_BGRx),0);
    spa_pod_builder_prop(&b,SPA_FORMAT_VIDEO_modifier,SPA_POD_PROP_FLAG_MANDATORY);
    spa_pod_builder_push_choice(&b,&choice,SPA_CHOICE_Enum,0);
    spa_pod_builder_long(&b,p.mods.front());for(auto m:p.mods)spa_pod_builder_long(&b,m);
    spa_pod_builder_pop(&b,&choice);
    spa_pod_builder_add(&b,SPA_FORMAT_VIDEO_size,SPA_POD_Rectangle(&size),
        SPA_FORMAT_VIDEO_framerate,SPA_POD_Fraction(&fps),SPA_FORMAT_VIDEO_maxFramerate,SPA_POD_Fraction(&maxfps),0);
    const spa_pod *params[]={static_cast<const spa_pod*>(spa_pod_builder_pop(&b,&object))};
    if(pw_stream_connect(p.stream,PW_DIRECTION_INPUT,PW_ID_ANY,
        static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT|PW_STREAM_FLAG_DONT_RECONNECT|PW_STREAM_FLAG_ASYNC),params,1)<0)p.failed=true;
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(16);
    auto *l=pw_main_loop_get_loop(loop);pw_loop_enter(l);
    while(!p.failed && std::chrono::steady_clock::now()<deadline){
#ifdef APPBRIDGE_OBS_IMPORT
        p.finish();
        if(p.count>=100 && p.obs.colors==15 && p.obs.changes>=30)break;
        const int wait=p.lease?2:20;
#else
        if(p.count>=100)break;
        const int wait=100;
#endif
        if(pw_loop_iterate(l,wait)<0){p.failed=true;break;}
    }
#ifdef APPBRIDGE_OBS_IMPORT
    p.finish(true,true,false);
    printf("OBS_IMPORT_RESULT published=%u dropped=%u colors=%u changes=%u raw=%u\n",p.count,p.obs.dropped,p.obs.colors.load(),p.obs.changes.load(),p.obs.frames.load());
    if(p.obs.colors!=15 || p.obs.changes<30)p.failed=true;
#endif
    pw_loop_leave(l);
    printf("DMABUF_RESULT count=%u invalid=%u negotiated=%d failed=%d\n",p.count,p.invalid,p.negotiated,p.failed);
    const bool captured=p.count>=100 && !p.invalid && p.negotiated && !p.failed;
    pw_stream_destroy(p.stream);pw_main_loop_destroy(loop);pw_deinit();
    // PipeWire emits a null Format during normal stream retirement. That
    // invalidates the live negotiation, not the already completed trial.
    printf("DMABUF_RETIRED negotiated=%d failed=%d\n",p.negotiated,p.failed);
    return captured && !p.failed?0:1;
}
