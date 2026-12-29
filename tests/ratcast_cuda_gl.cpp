// SPDX-License-Identifier: GPL-3.0-or-later
// Isolated qualification: no live OBS session or source is touched.
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <cuda.h>
#include <cudaGL.h>
#include <EGL/egl.h>
#include <obs.h>
#include "gpu_publication.hpp"
#include <graphics/vec4.h>
#include <util/platform.h>
#include <obs-nix-platform.h>
#include <X11/Xlib.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_cuda.h>
}
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %s (line %d)\n",#x,__LINE__);std::exit(1);}}while(0)
static void cuda_check(CUresult result,const char* expr){
    if(result==CUDA_SUCCESS)return;
    const char* message=nullptr;cuGetErrorString(result,&message);
    fprintf(stderr,"CUDA FAIL %s: %s\n",expr,message?message:"unknown");
    std::exit(1);
}
#define CU(x) cuda_check((x),#x)
static AVPixelFormat choose_cuda(AVCodecContext*,const AVPixelFormat* formats){
    for(auto p=formats;*p!=AV_PIX_FMT_NONE;++p)if(*p==AV_PIX_FMT_CUDA)return *p;
    return AV_PIX_FMT_NONE;
}
static GLuint texture(GLenum internal,GLenum format,int w,int h){
    GLuint t=0;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,internal,w,h,0,format,GL_UNSIGNED_BYTE,nullptr);
    CHECK(glGetError()==GL_NO_ERROR);return t;
}
static GLuint shader(GLenum type,const char* source){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&source,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048]{};glGetShaderInfoLog(s,sizeof(log),nullptr,log);fprintf(stderr,"%s\n",log);}
    CHECK(ok);return s;
}
struct Bridge {
    int w,h;
    bool bt709;
    GLuint planes[2]{},rgba=0,fbo=0,program=0,vao=0;
    CUgraphicsResource resources[2]{};
    CUcontext context;
    CUstream stream;
    uint64_t copy_ns=0;
    unsigned frames=0,max_error=0;
    Bridge(int width,int height,bool matrix709,AVCUDADeviceContext* device):w(width),h(height),bt709(matrix709),context(device->cuda_ctx),stream(device->stream){
        CHECK(w>0 && h>0 && w<=1920 && h<=1080 && w%2==0 && h%2==0);
        planes[0]=texture(GL_R8,GL_RED,w,h);
        planes[1]=texture(GL_RG8,GL_RG,w/2,h/2);
        rgba=texture(GL_RGBA8,GL_RGBA,w,h);
        glGenFramebuffers(1,&fbo);glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,rgba,0);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
        const char* vs=R"(#version 330 core
        void main(){
            vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
            gl_Position=vec4(p*2.0-1.0,0.0,1.0);
        })";
        const char* fs=R"(#version 330 core
        uniform sampler2D yplane;
        uniform sampler2D uvplane;
        uniform vec4 coefficients;
        out vec4 color;
        void main(){
            ivec2 p=ivec2(gl_FragCoord.xy);
            float y=(texelFetch(yplane,p,0).r*255.0-16.0)/219.0;
            vec2 uv=(texelFetch(uvplane,p/2,0).rg*255.0-128.0)/224.0;
            color=vec4(y+coefficients.x*uv.y,y-coefficients.y*uv.x-coefficients.z*uv.y,y+coefficients.w*uv.x,1.0);
        })";
        auto v=shader(GL_VERTEX_SHADER,vs),f=shader(GL_FRAGMENT_SHADER,fs);
        program=glCreateProgram();glAttachShader(program,v);glAttachShader(program,f);
        glLinkProgram(program);GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);CHECK(ok);
        glDeleteShader(v);glDeleteShader(f);glGenVertexArrays(1,&vao);
        CU(cuCtxPushCurrent(context));
        CU(cuGraphicsGLRegisterImage(&resources[0],planes[0],GL_TEXTURE_2D,CU_GRAPHICS_REGISTER_FLAGS_WRITE_DISCARD));
        CU(cuGraphicsGLRegisterImage(&resources[1],planes[1],GL_TEXTURE_2D,CU_GRAPHICS_REGISTER_FLAGS_WRITE_DISCARD));
        CUcontext popped=nullptr;CU(cuCtxPopCurrent(&popped));CHECK(popped==context);
    }
    ~Bridge(){
        CU(cuCtxPushCurrent(context));
        for(auto resource:resources)CU(cuGraphicsUnregisterResource(resource));
        CUcontext popped=nullptr;CU(cuCtxPopCurrent(&popped));
        glDeleteTextures(2,planes);glDeleteTextures(1,&rgba);
        glDeleteFramebuffers(1,&fbo);glDeleteProgram(program);glDeleteVertexArrays(1,&vao);
    }
    void copy_and_draw(const AVFrame* frame){
        CHECK(frame->format==AV_PIX_FMT_CUDA && frame->hw_frames_ctx);
        auto* hw=reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
        CHECK(hw->sw_format==AV_PIX_FMT_NV12 && frame->width==w && frame->height==h);
        CHECK(frame->color_range==AVCOL_RANGE_MPEG);
        CHECK(frame->colorspace==(bt709?AVCOL_SPC_BT709:AVCOL_SPC_SMPTE170M));
        CHECK(frame->linesize[0]>=w && frame->linesize[1]>=w);
        const auto begin=std::chrono::steady_clock::now();
        CU(cuCtxPushCurrent(context));
        // This may synchronize; only on the isolated qualification thread.
        CU(cuStreamSynchronize(stream));
        CU(cuGraphicsMapResources(2,resources,stream));
        for(int i=0;i<2;++i){
            CUarray target=nullptr;CU(cuGraphicsSubResourceGetMappedArray(&target,resources[i],0,0));
            CUDA_MEMCPY2D c{};c.srcMemoryType=CU_MEMORYTYPE_DEVICE;
            c.srcDevice=reinterpret_cast<CUdeviceptr>(frame->data[i]);c.srcPitch=frame->linesize[i];
            c.dstMemoryType=CU_MEMORYTYPE_ARRAY;c.dstArray=target;c.WidthInBytes=w;c.Height=i?h/2:h;
            CU(cuMemcpy2DAsync(&c,stream));
        }
        CU(cuGraphicsUnmapResources(2,resources,stream));
        CU(cuStreamSynchronize(stream));
        CUcontext popped=nullptr;CU(cuCtxPopCurrent(&popped));CHECK(popped==context);
        copy_ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);glViewport(0,0,w,h);
        glUseProgram(program);glBindVertexArray(vao);
        if(bt709)glUniform4f(glGetUniformLocation(program,"coefficients"),1.5748f,.187324f,.468124f,1.8556f);
        else glUniform4f(glGetUniformLocation(program,"coefficients"),1.402f,.344136f,.714136f,1.772f);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,planes[0]);glUniform1i(glGetUniformLocation(program,"yplane"),0);
        glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,planes[1]);glUniform1i(glGetUniformLocation(program,"uvplane"),1);
        glDrawArrays(GL_TRIANGLES,0,3);CHECK(glGetError()==GL_NO_ERROR);
        ++frames;
    }
    // Test oracle only. These readbacks are NOT part of the candidate handoff.
    void verify(const AVFrame* frame,AVFrame* host){
        av_frame_unref(host);CHECK(av_hwframe_transfer_data(host,frame,0)>=0);
        CHECK(host->format==AV_PIX_FMT_NV12);
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        for(int i=0;i<2;++i){
            const int rows=i?h/2:h;
            std::vector<unsigned char> actual(size_t(w)*rows);
            glBindTexture(GL_TEXTURE_2D,planes[i]);
            glGetTexImage(GL_TEXTURE_2D,0,i?GL_RG:GL_RED,GL_UNSIGNED_BYTE,actual.data());
            CHECK(glGetError()==GL_NO_ERROR);
            for(int row=0;row<rows;++row)
                CHECK(!memcmp(actual.data()+row*w,host->data[i]+row*host->linesize[i],w));
        }
        std::vector<unsigned char> pixels(size_t(w)*h*4);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        CHECK(glGetError()==GL_NO_ERROR);
        const auto byte=[](double x){return int(std::lround(std::clamp(x,0.,1.)*255));};
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            const double l=(host->data[0][y*host->linesize[0]+x]-16.)/219.;
            const auto* uv=host->data[1]+(y/2)*host->linesize[1]+(x/2)*2;
            const double u=(uv[0]-128.)/224.,v=(uv[1]-128.)/224.;
            int expected[]={byte(l+(bt709?1.5748:1.402)*v),
                byte(l-(bt709?.187324:.344136)*u-(bt709?.468124:.714136)*v),
                byte(l+(bt709?1.8556:1.772)*u),255};
            for(int c=0;c<4;++c){
                unsigned e=std::abs(expected[c]-int(pixels[(y*w+x)*4+c]));
                max_error=std::max(max_error,e);CHECK(e<=2);
            }
        }
    }
};
// Qualification of cross-context ownership and retirement. All CUDA
// synchronization runs on the worker. The consumer only polls with
// timeout zero, and copies a ready texture using GPU commands.
struct Slot {
    enum State {free,ready,retired};
    std::atomic<State> state{free};
    GLsync produced=nullptr,consumed=nullptr;
    GLuint texture=0;
    gs_texture_t* obs_texture=nullptr;
    unsigned sequence=0;
    std::vector<unsigned char> expected;
};
static void verify_pixels(const Slot& slot,const std::vector<unsigned char>& actual){
    CHECK(actual.size()==slot.expected.size());
    for(size_t i=0;i<actual.size();++i)
        CHECK(std::abs(int(actual[i])-int(slot.expected[i]))<=2);
}
static std::vector<unsigned char> reference_rgba(const AVFrame* frame,AVFrame* host,bool bt709){
    // Qualification oracle only; no decoded pixels travel via this vector
    // in the candidate graphics handoff.
    av_frame_unref(host);CHECK(av_hwframe_transfer_data(host,frame,0)>=0);
    CHECK(host->format==AV_PIX_FMT_NV12);
    int w=frame->width,h=frame->height;
    std::vector<unsigned char> pixels(size_t(w)*h*4);
    auto byte=[](double x){return static_cast<unsigned char>(std::lround(std::clamp(x,0.,1.)*255));};
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        double l=(host->data[0][y*host->linesize[0]+x]-16.)/219.;
        const auto* uv=host->data[1]+(y/2)*host->linesize[1]+(x/2)*2;
        double u=(uv[0]-128.)/224.,v=(uv[1]-128.)/224.;
        auto* out=pixels.data()+(y*w+x)*4;
        out[0]=byte(l+(bt709?1.5748:1.402)*v);
        out[1]=byte(l-(bt709?.187324:.344136)*u-(bt709?.468124:.714136)*v);
        out[2]=byte(l+(bt709?1.8556:1.772)*u);out[3]=255;
    }
    return pixels;
}
static bool fence_ready(GLsync fence){
    const auto result=glClientWaitSync(fence,0,0);
    CHECK(result!=GL_WAIT_FAILED);
    return result==GL_ALREADY_SIGNALED||result==GL_CONDITION_SATISFIED;
}
using appbridge::ratcast::GpuPublication;
static void register_gpu_fixture(){
    obs_source_info info{};info.id="appbridge_ratcast_gpu_fixture";
    info.type=OBS_SOURCE_TYPE_INPUT;info.output_flags=OBS_SOURCE_VIDEO;
    info.get_name=[](void*)->const char*{return "Ratcast GPU publication fixture";};
    info.create=[](obs_data_t*,obs_source_t* owner)->void*{
        auto* publication=new GpuPublication;
        proc_handler_add(obs_source_get_proc_handler(owner),SYNAPSE_GPU_FRAME_DECL_V1,GpuPublication::discover,publication);
        return publication;
    };
    info.destroy=[](void* p){delete static_cast<GpuPublication*>(p);};
    info.get_width=[](void* p){return static_cast<GpuPublication*>(p)->width();};
    info.get_height=[](void* p){return static_cast<GpuPublication*>(p)->height();};
    info.video_render=[](void* p,gs_effect_t* e){static_cast<GpuPublication*>(p)->render(e);};
    obs_register_source(&info);
}
static void shared_exchange(SDL_Window* window,SDL_GLContext consumer_gl,
                            AVFormatContext* fmt,AVCodecContext* ctx,int index,bool bt709,bool obs_mode){
    using namespace std::chrono_literals;
    const int w=ctx->width,h=ctx->height;
    SDL_Window* worker_window=nullptr;SDL_GLContext worker_gl=nullptr;
    EGLDisplay egl_display=EGL_NO_DISPLAY;EGLContext egl_worker=EGL_NO_CONTEXT;
    EGLSurface egl_surface=EGL_NO_SURFACE;
    std::array<Slot,3> slots;
    gs_texture_t* obs_copy=nullptr;gs_stagesurf_t* obs_stage=nullptr;
    obs_source_t* source=nullptr;GpuPublication* publication=nullptr;
    synapse_gpu_frame_provider_v1 provider{sizeof(provider),SYNAPSE_GPU_FRAME_ABI_V1,nullptr,nullptr};
    gs_texrender_t* rendered=nullptr;gs_texture_t* borrowed_copy=nullptr;gs_stagesurf_t* rendered_stage=nullptr;
    std::vector<unsigned char> rendered_pixels,borrowed_pixels;
    unsigned rendered_count=0;uint64_t previous_sequence=0,previous_ns=0;
    auto reject=[](void*,const synapse_gpu_frame_v1*)->int{CHECK(false);return 1;};
    if(obs_mode){
        register_gpu_fixture();
        source=obs_source_create_private("appbridge_ratcast_gpu_fixture","GPU fixture",nullptr);CHECK(source);
        publication=static_cast<GpuPublication*>(obs_obj_get_data(source));CHECK(publication);
        calldata_t args{};calldata_set_ptr(&args,"provider",&provider);
        CHECK(proc_handler_call(obs_source_get_proc_handler(source),SYNAPSE_GPU_FRAME_PROC_V1,&args));calldata_free(&args);
        CHECK(provider.visit&&provider.context);
        synapse_gpu_frame_provider_v1 wrong{sizeof(wrong),99,nullptr,nullptr};
        calldata_init(&args);calldata_set_ptr(&args,"provider",&wrong);
        CHECK(proc_handler_call(obs_source_get_proc_handler(source),SYNAPSE_GPU_FRAME_PROC_V1,&args));
        calldata_free(&args);CHECK(!wrong.visit&&!wrong.context);
        CHECK(!publication->clear());
        CHECK(!provider.visit(provider.context,reject,nullptr));
        obs_enter_graphics();
        CHECK(!provider.visit(provider.context,reject,nullptr));
        CHECK(gs_get_device_type()==GS_DEVICE_OPENGL);
        egl_display=eglGetCurrentDisplay();auto share=eglGetCurrentContext();
        CHECK(egl_display!=EGL_NO_DISPLAY&&share!=EGL_NO_CONTEXT);
        EGLint config_id=0;CHECK(eglQueryContext(egl_display,share,EGL_CONFIG_ID,&config_id));
        EGLint attributes[]={EGL_CONFIG_ID,config_id,EGL_NONE};
        EGLConfig config=nullptr;EGLint count=0;
        CHECK(eglChooseConfig(egl_display,attributes,&config,1,&count)&&count==1);
        CHECK(eglBindAPI(EGL_OPENGL_API));
        EGLint context_attrs[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
        egl_worker=eglCreateContext(egl_display,config,share,context_attrs);
        CHECK(egl_worker!=EGL_NO_CONTEXT);
        const char* extensions=eglQueryString(egl_display,EGL_EXTENSIONS);
        if(!extensions||!strstr(extensions,"EGL_KHR_surfaceless_context")){
            const EGLint attrs[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
            egl_surface=eglCreatePbufferSurface(egl_display,config,attrs);
            CHECK(egl_surface!=EGL_NO_SURFACE);
        }
        for(auto& slot:slots){
            slot.obs_texture=gs_texture_create(w,h,GS_RGBA,1,nullptr,GS_RENDER_TARGET);
            CHECK(slot.obs_texture);
            auto* obj=static_cast<GLuint*>(gs_texture_get_obj(slot.obs_texture));CHECK(obj&&*obj);
            slot.texture=*obj;
        }
        rendered=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
        borrowed_copy=gs_texture_create(w,h,GS_RGBA,1,nullptr,GS_RENDER_TARGET);
        rendered_stage=gs_stagesurface_create(w,h,GS_RGBA);
        CHECK(rendered&&borrowed_copy&&rendered_stage);
        rendered_pixels.resize(size_t(w)*h*4);borrowed_pixels.resize(size_t(w)*h*4);
        obs_copy=gs_texture_create(w,h,GS_RGBA,1,nullptr,GS_RENDER_TARGET);
        obs_stage=gs_stagesurface_create(w,h,GS_RGBA);
        CHECK(obs_copy&&obs_stage);
        glFlush();
        obs_leave_graphics();
    }else{
        // SDL's second context shares textures and sync objects, not FBO/VAO.
        CHECK(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT,1)==0);
        worker_window=SDL_CreateWindow("AppBridge GPU worker",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,16,16,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
        CHECK(worker_window);worker_gl=SDL_GL_CreateContext(worker_window);CHECK(worker_gl);
        CHECK(SDL_GL_MakeCurrent(worker_window,nullptr)==0);
        CHECK(SDL_GL_MakeCurrent(window,consumer_gl)==0);
        CHECK(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT,0)==0);
    }
    std::atomic<bool> producer_done{false},saturated{false};
    unsigned backpressure=0,reused=0,published=0;
    const auto deadline=std::chrono::steady_clock::now()+20s;
    auto check_deadline=[&]{CHECK(std::chrono::steady_clock::now()<deadline);};
    std::thread worker([&]{
        if(obs_mode){
            CHECK(eglBindAPI(EGL_OPENGL_API));
            CHECK(eglMakeCurrent(egl_display,egl_surface,egl_surface,egl_worker));
        }else CHECK(SDL_GL_MakeCurrent(worker_window,worker_gl)==0);
        auto* hw=reinterpret_cast<AVHWDeviceContext*>(ctx->hw_device_ctx->data);
        auto* device=static_cast<AVCUDADeviceContext*>(hw->hwctx);
        auto* frame=av_frame_alloc();auto* host=av_frame_alloc();auto* packet=av_packet_alloc();
        CHECK(frame&&host&&packet);
        {
            Bridge bridge(w,h,bt709,device);
            if(!obs_mode)for(auto& slot:slots)slot.texture=texture(GL_RGBA8,GL_RGBA,w,h);
            auto retire=[&](Slot& slot){
                if(slot.state.load(std::memory_order_acquire)==Slot::retired && fence_ready(slot.consumed)){
                    glDeleteSync(slot.consumed);slot.consumed=nullptr;
                    glDeleteSync(slot.produced);slot.produced=nullptr;
                    slot.state.store(Slot::free,std::memory_order_release);
                    ++reused;
                }
            };
            auto publish=[&]{
                Slot* next=nullptr;
                while(!next){
                    check_deadline();
                    for(auto& slot:slots){
                        retire(slot);
                        if(slot.state.load(std::memory_order_acquire)==Slot::free){next=&slot;break;}
                    }
                    if(!next){++backpressure;saturated.store(true,std::memory_order_release);std::this_thread::sleep_for(1ms);}
                }
                next->expected=reference_rgba(frame,host,bt709);
                bridge.copy_and_draw(frame);
                // An extra GPU copy to a bounded shared publication slot.
                glBindFramebuffer(GL_READ_FRAMEBUFFER,bridge.fbo);
                glBindTexture(GL_TEXTURE_2D,next->texture);
                glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,w,h);
                CHECK(glGetError()==GL_NO_ERROR);
                next->produced=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);CHECK(next->produced);
                glFlush();
                next->sequence=++published;
                next->state.store(Slot::ready,std::memory_order_release);
            };
            auto receive=[&]{
                for(;;){
                    const int rc=avcodec_receive_frame(ctx,frame);
                    if(rc==AVERROR(EAGAIN)||rc==AVERROR_EOF)break;
                    CHECK(rc>=0);publish();av_frame_unref(frame);
                }
            };
            while(av_read_frame(fmt,packet)>=0){
                if(packet->stream_index==index){CHECK(avcodec_send_packet(ctx,packet)>=0);receive();}
                av_packet_unref(packet);
            }
            CHECK(avcodec_send_packet(ctx,nullptr)>=0);receive();
            CHECK(published==30);
            producer_done.store(true,std::memory_order_release);
            for(;;){
                check_deadline();bool all=true;
                for(auto& slot:slots){
                    retire(slot);
                    all &= slot.state.load(std::memory_order_acquire)==Slot::free;
                }
                if(all)break;
                std::this_thread::sleep_for(1ms);
            }
            if(!obs_mode)for(auto& slot:slots)glDeleteTextures(1,&slot.texture);
        }
        av_frame_free(&host);av_frame_free(&frame);av_packet_free(&packet);
        if(obs_mode)CHECK(eglMakeCurrent(egl_display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
        else CHECK(SDL_GL_MakeCurrent(worker_window,nullptr)==0);
    });
    GLuint copied=0,fbo=0;
    if(!obs_mode){copied=texture(GL_RGBA8,GL_RGBA,w,h);glGenFramebuffers(1,&fbo);}
    std::vector<unsigned char> pixels(size_t(w)*h*4);
    unsigned received=0,pending_polls=0,empty_polls=0;
    uint64_t max_poll_ns=0;
    // Deliberately stall consumer startup until the bounded producer
    // fills its slots; producer must not overwrite a published texture.
    while(!saturated.load(std::memory_order_acquire)){
        check_deadline();std::this_thread::sleep_for(1ms);
    }
    CHECK(std::all_of(slots.begin(),slots.end(),[](const Slot& slot){
        return slot.state.load(std::memory_order_acquire)==Slot::ready;
    }));
    while(received<30){
        check_deadline();
        Slot* next=nullptr;
        for(auto& slot:slots)
            if(slot.state.load(std::memory_order_acquire)==Slot::ready&&slot.sequence==received+1){next=&slot;break;}
        if(!next){++empty_polls;std::this_thread::sleep_for(1ms);continue;}
        if(obs_mode)obs_enter_graphics();
        const auto start=std::chrono::steady_clock::now();
        const bool ready=fence_ready(next->produced);
        max_poll_ns=std::max(max_poll_ns,uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count()));
        if(!ready){if(obs_mode)obs_leave_graphics();++pending_polls;std::this_thread::sleep_for(1ms);continue;}
        if(obs_mode){
            CHECK(publication->publish(next->obs_texture,w,h));
            gs_copy_texture(obs_copy,publication->texture());
        }
        else {
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,next->texture,0);
        CHECK(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
        glBindTexture(GL_TEXTURE_2D,copied);
        glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,w,h);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
        CHECK(glGetError()==GL_NO_ERROR);
        }
        next->consumed=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);CHECK(next->consumed);
        glFlush();
        // Oracle data is copied before releasing the slot. Readback is
        // intentionally after retirement publication, from our own copy.
        Slot oracle;oracle.expected=std::move(next->expected);
        next->state.store(Slot::retired,std::memory_order_release);
        if(obs_mode){
            // Test oracle only: read the consumer-owned OBS texture.
            gs_stage_texture(obs_stage,obs_copy);
            uint8_t* bytes=nullptr;uint32_t stride=0;
            CHECK(gs_stagesurface_map(obs_stage,&bytes,&stride)&&stride>=unsigned(w*4));
            for(int y=0;y<h;++y)memcpy(pixels.data()+size_t(y)*w*4,bytes+size_t(y)*stride,w*4);
            gs_stagesurface_unmap(obs_stage);
            struct Visit {gs_texture_t* target;uint64_t sequence=0,ns=0;unsigned w,h;};
            Visit visit{borrowed_copy,0,0,unsigned(w),unsigned(h)};
            CHECK(provider.visit(provider.context,[](void* p,const synapse_gpu_frame_v1* f)->int{
                auto& v=*static_cast<Visit*>(p);
                CHECK(f&&f->abi==SYNAPSE_GPU_FRAME_ABI_V1&&f->size==sizeof(*f));
                CHECK(f->width==v.w&&f->height==v.h&&f->texture);
                v.sequence=f->sequence;v.ns=f->published_ns;
                gs_copy_texture(v.target,f->texture);return 1;
            },&visit));
            CHECK(visit.sequence==previous_sequence+1&&visit.ns>=previous_ns&&visit.ns<=os_gettime_ns());
            previous_sequence=visit.sequence;previous_ns=visit.ns;
            CHECK(!provider.visit(provider.context,[](void*,const synapse_gpu_frame_v1*)->int{return 0;},nullptr));
            CHECK(obs_source_get_width(source)==unsigned(w)&&obs_source_get_height(source)==unsigned(h));
            gs_texrender_reset(rendered);CHECK(gs_texrender_begin(rendered,w,h));
            vec4 bg;vec4_zero(&bg);gs_clear(GS_CLEAR_COLOR,&bg,0,0);
            gs_ortho(0,float(w),0,float(h),-100,100);gs_set_viewport(0,0,w,h);
            gs_blend_state_push();gs_blend_function(GS_BLEND_ONE,GS_BLEND_ZERO);
            obs_source_video_render(source);
            gs_blend_state_pop();gs_texrender_end(rendered);
            auto read_texture=[&](gs_texture_t* texture,std::vector<unsigned char>& dst){
                gs_stage_texture(rendered_stage,texture);
                uint8_t* data=nullptr;uint32_t pitch=0;
                CHECK(gs_stagesurface_map(rendered_stage,&data,&pitch)&&pitch>=unsigned(w*4));
                for(int y=0;y<h;++y)memcpy(dst.data()+size_t(y)*w*4,data+size_t(y)*pitch,w*4);
                gs_stagesurface_unmap(rendered_stage);
            };
            read_texture(borrowed_copy,borrowed_pixels);
            read_texture(gs_texrender_get_texture(rendered),rendered_pixels);
            CHECK(borrowed_pixels==pixels&&rendered_pixels==pixels);
            ++rendered_count;
            obs_leave_graphics();
            CHECK(!provider.visit(provider.context,reject,nullptr));
        }else{
            glBindTexture(GL_TEXTURE_2D,copied);glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            CHECK(glGetError()==GL_NO_ERROR);
        }
        verify_pixels(oracle,pixels);
        ++received;
        if(received%5==0)std::this_thread::sleep_for(30ms);
    }
    worker.join();
    CHECK(producer_done.load()&&published==received&&reused==received);
    CHECK(backpressure>0);
    printf("%s frames=%u retired=%u slots=3 backpressure_polls=%u pending_fence_polls=%u empty_polls=%u max_zero_timeout_poll_us=%.2f candidate_host_transfers=0 oracle_readbacks=%u\n",
           obs_mode?"CUDA_GL_OBS":"CUDA_GL_SHARED",received,reused,backpressure,pending_polls,empty_polls,max_poll_ns/1000.0,received);
    if(obs_mode){
        CHECK(eglDestroyContext(egl_display,egl_worker));
        if(egl_surface!=EGL_NO_SURFACE)CHECK(eglDestroySurface(egl_display,egl_surface));
        obs_enter_graphics();
        CHECK(rendered_count==30);
        CHECK(!publication->publish(obs_copy,w+1,h));
        CHECK(publication->clear());
        CHECK(!provider.visit(provider.context,reject,nullptr));
        CHECK(!obs_source_get_width(source)&&!obs_source_get_height(source));
        // A new publication after clearing must not alias the prior
        // source-lifetime sequence, even when dimensions are unchanged.
        CHECK(publication->publish(obs_copy,w,h));
        uint64_t restarted=0;
        CHECK(provider.visit(provider.context,[](void* p,const synapse_gpu_frame_v1* f)->int{
            *static_cast<uint64_t*>(p)=f->sequence;return 1;
        },&restarted));
        CHECK(restarted==previous_sequence+1);
        CHECK(publication->clear());
        CHECK(!provider.visit(provider.context,reject,nullptr));
        printf("CUDA_GL_SOURCE rendered=%u exact_visitor=%u last_sequence=%llu clear_rejected=1 outside_graphics_rejected=1 republish_sequence=%llu\n",
               rendered_count,rendered_count,(unsigned long long)previous_sequence,(unsigned long long)restarted);
        gs_stagesurface_destroy(rendered_stage);gs_texture_destroy(borrowed_copy);gs_texrender_destroy(rendered);
        gs_stagesurface_destroy(obs_stage);gs_texture_destroy(obs_copy);
        for(auto& slot:slots)gs_texture_destroy(slot.obs_texture);
        obs_leave_graphics();obs_source_release(source);
    }else{
        glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&copied);
        SDL_GL_DeleteContext(worker_gl);SDL_DestroyWindow(worker_window);
    }
}
int main(int argc,char** argv){
    CHECK(argc==3||argc==4);
    const bool obs_mode=argc==4&&std::strcmp(argv[3],"obs")==0;
    const bool shared=argc==4&&std::strcmp(argv[3],"shared")==0;
    CHECK(argc==3||shared||obs_mode);
    const bool bt709=std::strcmp(argv[2],"bt709")==0;
    SDL_Window* window=nullptr;SDL_GLContext gl=nullptr;Display* display=nullptr;
    if(obs_mode){
        XInitThreads();display=XOpenDisplay(nullptr);CHECK(display);
        obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
        CHECK(obs_startup("en-US",nullptr,nullptr));
        obs_video_info vi{};vi.graphics_module="libobs-opengl";vi.fps_num=30;vi.fps_den=1;
        vi.base_width=vi.output_width=320;vi.base_height=vi.output_height=180;
        vi.output_format=VIDEO_FORMAT_BGRA;vi.colorspace=VIDEO_CS_709;vi.range=VIDEO_RANGE_FULL;
        vi.scale_type=OBS_SCALE_BILINEAR;CHECK(obs_reset_video(&vi)==OBS_VIDEO_SUCCESS);
        obs_enter_graphics();
    }else{
        CHECK(SDL_Init(SDL_INIT_VIDEO)==0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        window=SDL_CreateWindow("AppBridge GPU qualification",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,320,180,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
        CHECK(window);gl=SDL_GL_CreateContext(window);CHECK(gl);
    }
    const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    CHECK(renderer&&strstr(renderer,"NVIDIA"));printf("CUDA_GL renderer=%s\n",renderer);
    CU(cuInit(0));CUdevice devices[8]{};unsigned count=0;
    CU(cuGLGetDevices(&count,devices,8,CU_GL_DEVICE_LIST_ALL));CHECK(count==1);
    if(obs_mode)obs_leave_graphics();
    AVFormatContext* fmt=nullptr;CHECK(avformat_open_input(&fmt,argv[1],nullptr,nullptr)>=0);
    CHECK(avformat_find_stream_info(fmt,nullptr)>=0);
    const int index=av_find_best_stream(fmt,AVMEDIA_TYPE_VIDEO,-1,-1,nullptr,0);CHECK(index>=0);
    auto* codec=avcodec_find_decoder(AV_CODEC_ID_H264);CHECK(codec);
    auto* ctx=avcodec_alloc_context3(codec);CHECK(ctx);
    CHECK(avcodec_parameters_to_context(ctx,fmt->streams[index]->codecpar)>=0);
    ctx->get_format=choose_cuda;ctx->thread_count=1;ctx->max_pixels=1920*1088;
    char ordinal[16];snprintf(ordinal,sizeof(ordinal),"%d",devices[0]);
    CHECK(av_hwdevice_ctx_create(&ctx->hw_device_ctx,AV_HWDEVICE_TYPE_CUDA,ordinal,nullptr,0)>=0);
    auto* hw=reinterpret_cast<AVHWDeviceContext*>(ctx->hw_device_ctx->data);
    auto* device=static_cast<AVCUDADeviceContext*>(hw->hwctx);
    CHECK(avcodec_open2(ctx,codec,nullptr)>=0);
    if(shared||obs_mode){
        shared_exchange(window,gl,fmt,ctx,index,bt709,obs_mode);
        avcodec_free_context(&ctx);avformat_close_input(&fmt);
        if(obs_mode){obs_shutdown();XCloseDisplay(display);}
        else {SDL_GL_DeleteContext(gl);SDL_DestroyWindow(window);SDL_Quit();}return 0;
    }
    auto* packet=av_packet_alloc();auto* frame=av_frame_alloc();auto* host=av_frame_alloc();CHECK(packet&&frame&&host);
    {
        Bridge bridge(ctx->width,ctx->height,bt709,device);
        auto receive=[&]{
            for(;;){
                const int rc=avcodec_receive_frame(ctx,frame);
                if(rc==AVERROR(EAGAIN)||rc==AVERROR_EOF)break;
                CHECK(rc>=0);
                bridge.copy_and_draw(frame);
                bridge.verify(frame,host);
                av_frame_unref(frame);
            }
        };
        while(av_read_frame(fmt,packet)>=0){
            if(packet->stream_index==index){CHECK(avcodec_send_packet(ctx,packet)>=0);receive();}
            av_packet_unref(packet);
        }
        CHECK(avcodec_send_packet(ctx,nullptr)>=0);receive();
        CHECK(bridge.frames==30);
        printf("CUDA_GL_RESULT width=%d height=%d matrix=%s frames=%u exact_nv12_planes=%u rgba_max_error=%u mean_copy_us=%.2f candidate_host_transfers=0 oracle_readbacks=%u\n",
            bridge.w,bridge.h,bt709?"bt709":"smpte170m",bridge.frames,bridge.frames*2,bridge.max_error,bridge.copy_ns/1000.0/bridge.frames,bridge.frames);
    }
    av_frame_free(&host);av_frame_free(&frame);av_packet_free(&packet);
    avcodec_free_context(&ctx);avformat_close_input(&fmt);
    SDL_GL_DeleteContext(gl);SDL_DestroyWindow(window);SDL_Quit();
}
