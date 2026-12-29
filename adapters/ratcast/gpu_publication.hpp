// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../linux-display/gpu_frame_v1.h"
#include <obs.h>
#include <util/platform.h>
#include <atomic>

namespace appbridge::ratcast {
// Owns an OBS-context copy, never a decoder or shared worker slot.
// All texture operations (except destructor, which enters graphics)
// require the same OBS graphics context. The source owns this object.
class GpuPublication {
    gs_texture_t* front_=nullptr;
    std::atomic<graphics_t*> context_{nullptr};
    std::atomic<uint32_t> width_{0},height_{0};
    uint32_t w_=0,h_=0;
    uint64_t sequence_=0,published_ns_=0;
public:
    GpuPublication()=default;
    GpuPublication(const GpuPublication&)=delete;
    GpuPublication& operator=(const GpuPublication&)=delete;
    ~GpuPublication(){obs_enter_graphics();clear();obs_leave_graphics();}
    uint32_t width() const{return width_.load();}
    uint32_t height() const{return height_.load();}
    gs_texture_t* texture() const{return gs_get_context()&&gs_get_context()==context_.load()?front_:nullptr;}
    template<class Copy> bool publish_copy(uint32_t w,uint32_t h,Copy&& copy){
        auto* context=gs_get_context();
        if(!context||!w||!h||w>1920||h>1080||
           gs_get_color_space()!=GS_CS_SRGB||gs_get_effect()||
           (context_.load()&&context_.load()!=context))return false;
        if(!front_||w!=w_||h!=h_){
            auto* replacement=gs_texture_create(w,h,GS_RGBA,1,nullptr,GS_RENDER_TARGET);
            if(!replacement)return false;
            if(front_)gs_texture_destroy(front_);
            front_=replacement;w_=w;h_=h;
        }
        if(!copy(front_)){clear();return false;}
        ++sequence_;published_ns_=os_gettime_ns();
        context_.store(context);width_=w;height_=h;
        return true;
    }
    bool publish(gs_texture_t* ready,uint32_t w,uint32_t h){
        if(!gs_get_context()||!ready||gs_texture_get_color_format(ready)!=GS_RGBA||
           gs_texture_get_width(ready)!=w||gs_texture_get_height(ready)!=h)return false;
        return publish_copy(w,h,[&](gs_texture_t* dst){gs_copy_texture(dst,ready);return true;});
    }
    // Invalidate publication without resetting the source-lifetime sequence.
    bool clear(){
        auto* context=gs_get_context();
        if(!context||(context_.load()&&context_.load()!=context))return false;
        if(front_)gs_texture_destroy(front_);
        front_=nullptr;w_=h_=0;published_ns_=0;
        width_=height_=0;context_=nullptr;return true;
    }
    void render(gs_effect_t* effect){
        auto* t=texture();
        if(t&&effect){
            gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),t);
            gs_draw_sprite(t,0,w_,h_);
        }
    }
    static int visit(void* opaque,synapse_gpu_frame_visitor_v1 visitor,void* arg){
        auto& self=*static_cast<GpuPublication*>(opaque);
        auto* t=self.texture();
        if(!visitor||!t||gs_get_effect()||gs_get_color_space()!=GS_CS_SRGB||
           !self.published_ns_)return 0;
        const synapse_gpu_frame_v1 frame{sizeof(frame),SYNAPSE_GPU_FRAME_ABI_V1,t,
            self.w_,self.h_,self.sequence_,self.published_ns_};
        return visitor(arg,&frame)==1?1:0;
    }
    static void discover(void* opaque,calldata_t* args){
        auto* p=static_cast<synapse_gpu_frame_provider_v1*>(calldata_ptr(args,"provider"));
        if(!p||p->size!=sizeof(*p)||p->abi!=SYNAPSE_GPU_FRAME_ABI_V1)return;
        p->context=opaque;p->visit=visit;
    }
};
}
