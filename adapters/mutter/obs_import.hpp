// Isolated libobs GPU import qualification. No installed source or OBS profile.
#pragma once
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <obs.h>
#include <obs-nix-platform.h>
#include <util/bmem.h>
#include <X11/Xlib.h>
#include <drm_fourcc.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstring>

struct ObsImport {
    Display *display=nullptr;
    obs_source_t *source=nullptr;
    gs_texrender_t *front=nullptr,*back=nullptr;
    gs_texture_t *imported=nullptr;
    GLsync fence=nullptr;
    std::atomic<bool> ready{false};
    std::atomic<unsigned> colors{0},frames{0},changes{0};
    unsigned last_color=0,dropped=0;
    bool started=false,callback=false;
    struct Graphics{Graphics(){obs_enter_graphics();}~Graphics(){obs_leave_graphics();}};
    static const char *name(void*){return "Mutter qualification source";}
    static void *create(obs_data_t*,obs_source_t*){return instance;}
    static void destroy(void*){}
    static uint32_t width(void *p){return static_cast<ObsImport*>(p)->ready?1280:0;}
    static uint32_t height(void *p){return static_cast<ObsImport*>(p)->ready?720:0;}
    static void render(void *p,gs_effect_t *effect){
        auto &a=*static_cast<ObsImport*>(p);
        if(!a.ready || !a.front)return;
        auto *texture=gs_texrender_get_texture(a.front);
        if(texture){
            gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),texture);
            gs_draw_sprite(texture,0,1280,720);
        }
    }
    static void sample(void *p,video_data *v){
        auto &a=*static_cast<ObsImport*>(p);
        ++a.frames;
        if(!a.ready)return;
        const auto *px=v->data[0]+90*v->linesize[0]+160*4;
        const int expected[4][3]={{51,26,204},{51,204,26},{204,26,51},{26,204,230}};
        for(unsigned k=0;k<4;k++){
            bool match=true;
            for(unsigned i=0;i<3;i++)if(std::abs(int(px[i])-expected[k][i])>20)match=false;
            if(match){
                a.colors.fetch_or(1u<<k);
                if(a.last_color && a.last_color!=k+1)++a.changes;
                a.last_color=k+1;
                break;
            }
        }
    }
    static inline ObsImport *instance=nullptr;
    bool init(std::vector<uint64_t>&mods){
        XInitThreads();display=XOpenDisplay(nullptr);if(!display)return false;
        obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
        if(!obs_startup("en-US",nullptr,nullptr))return false;
        started=true;
        obs_audio_info audio{};audio.samples_per_sec=48000;audio.speakers=SPEAKERS_STEREO;
        if(!obs_reset_audio(&audio))return false;
        obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
        v.base_width=1280;v.base_height=720;v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;
        v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
        if(obs_reset_video(&v)!=OBS_VIDEO_SUCCESS)return false;
        {
            Graphics g;
            uint64_t *m=nullptr;size_t n=0;
            if(!gs_query_dmabuf_modifiers_for_format(DRM_FORMAT_XRGB8888,&m,&n) || !m || !n){bfree(m);return false;}
            mods.erase(std::remove_if(mods.begin(),mods.end(),[&](uint64_t x){
                return x==DRM_FORMAT_MOD_INVALID || std::find(m,m+n,x)==m+n;
            }),mods.end());
            bfree(m);
            for(auto mod:mods)printf("OBS_COMMON_MODIFIER %llu\n",(unsigned long long)mod);
            if(mods.empty())return false;
            front=gs_texrender_create(GS_RGBA,GS_ZS_NONE);back=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
            if(!front || !back)return false;
        }
        instance=this;
        obs_source_info info{};info.id="appbridge_mutter_qualification";info.type=OBS_SOURCE_TYPE_INPUT;
        info.output_flags=OBS_SOURCE_VIDEO;info.get_name=name;info.create=create;info.destroy=destroy;
        info.get_width=width;info.get_height=height;info.video_render=render;obs_register_source(&info);
        source=obs_source_create(info.id,"Mutter diagnostic",nullptr,nullptr);
        if(!source)return false;
        obs_set_output_source(0,source);obs_add_raw_video_callback(nullptr,sample,this);callback=true;
        return true;
    }
    bool submit(const spa_data &d,uint64_t mod){
        if(imported || fence || !d.chunk || d.fd<0 || d.fd>INT_MAX || d.mapoffset ||
            d.chunk->stride<1280*4 || !d.chunk->size ||
            (d.chunk->flags&(SPA_CHUNK_FLAG_CORRUPTED|SPA_CHUNK_FLAG_EMPTY)))return false;
        const int fd=int(d.fd);const uint32_t pitch=d.chunk->stride,offset=d.chunk->offset;
        Graphics g;
        imported=gs_texture_create_from_dmabuf(1280,720,DRM_FORMAT_XRGB8888,GS_BGRX,1,&fd,&pitch,&offset,&mod);
        if(!imported)return false;
        auto *effect=obs_get_base_effect(OBS_EFFECT_OPAQUE);
        bool ok=false;
        gs_texrender_reset(back);
        if(effect && gs_texrender_begin(back,1280,720)){
            gs_matrix_push();gs_matrix_identity();gs_ortho(0,1280,0,720,-100,100);
            const bool srgb=gs_framebuffer_srgb_enabled();gs_enable_framebuffer_srgb(false);
            gs_blend_state_push();gs_enable_blending(false);
            gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),imported);
            while(gs_effect_loop(effect,"Draw")){gs_draw_sprite(imported,0,1280,720);ok=true;}
            gs_blend_state_pop();gs_enable_framebuffer_srgb(srgb);gs_matrix_pop();gs_texrender_end(back);
        }
        if(ok){fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);glFlush();if(fence)return true;}
        glFinish();gs_texture_destroy(imported);imported=nullptr;return false;
    }
    // 0 pending, 1 completed, -1 failed. A producer lease must survive until this returns nonzero.
    int finish(bool drain=false,bool publish=true){
        if(!fence)return -1;
        Graphics g;
        auto status=glClientWaitSync(fence,0,0);
        if(status==GL_TIMEOUT_EXPIRED && !drain)return 0;
        if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED)glFinish();
        glDeleteSync(fence);fence=nullptr;
        gs_texture_destroy(imported);imported=nullptr;
        if(status==GL_WAIT_FAILED)return -1;
        if(publish){std::swap(front,back);ready=true;}
        return 1;
    }
    ~ObsImport(){
        if(!started){if(display)XCloseDisplay(display);return;}
        if(callback)obs_remove_raw_video_callback(sample,this);
        if(source){obs_set_output_source(0,nullptr);obs_source_release(source);}
        if(front || back || fence){
            if(fence)finish(true,false);
            Graphics g;ready=false;
            if(front)gs_texrender_destroy(front);
            if(back)gs_texrender_destroy(back);
        }
        obs_shutdown();if(display)XCloseDisplay(display);instance=nullptr;
    }
};
