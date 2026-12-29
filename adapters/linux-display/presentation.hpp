#pragma once
#include <obs.h>

// Sample the imported texture rather than copying its physical storage.
// EGL may expose a channel swizzle that a raw texture copy does not preserve.
// Caller owns the OBS graphics context and the source lease.
inline bool display_copy_opaque(gs_texrender_t *target,gs_texture_t *source,uint32_t w,uint32_t h)
{
    if(!target||!source||!w||!h)return false;
    auto *effect=obs_get_base_effect(OBS_EFFECT_OPAQUE);
    if(!effect)return false;
    gs_texrender_reset(target);
    if(!gs_texrender_begin(target,w,h))return false;
    gs_matrix_push();
    gs_matrix_identity();
    gs_ortho(0,float(w),0,float(h),-100,100);
    const bool srgb=gs_framebuffer_srgb_enabled();
    gs_enable_framebuffer_srgb(false);
    gs_blend_state_push();
    gs_enable_blending(false);
    gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),source);
    bool drawn=false;
    while(gs_effect_loop(effect,"Draw")){
        gs_draw_sprite(source,0,w,h);
        drawn=true;
    }
    gs_blend_state_pop();
    gs_enable_framebuffer_srgb(srgb);
    gs_matrix_pop();
    gs_texrender_end(target);
    return drawn;
}
