// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <EGL/egl.h>
#include <cuda.h>
#include <cudaGL.h>
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_cuda.h>
}
#include "gpu_publication.hpp"
#include <array>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <chrono>
#include <thread>
#include <stdexcept>

namespace appbridge::ratcast {
// Worker-only GL/CUDA resources. The consumer never enters this context.
class GpuReceiver {
    enum State {Free,Ready,Retired};
    struct Slot {GLuint texture=0;GLsync ready=nullptr,retired=nullptr;State state=Free;uint64_t stamp=0;};
    std::array<Slot,8> slots_{};
    std::mutex mutex_;
    EGLDisplay display_=EGL_NO_DISPLAY;
    EGLContext context_=EGL_NO_CONTEXT;
    EGLSurface surface_=EGL_NO_SURFACE;
    CUcontext cuda_=nullptr;
    CUstream stream_=nullptr;
    CUgraphicsResource resources_[2]{};
    GLuint planes_[2]{},fbo_=0,vao_=0,program_=0;
    unsigned w_=0,h_=0;
    bool active_=false,clear_pending_=false,bound_=false;
    std::atomic<bool> fault_{false};
    size_t submitted_=0,published_=0,blocked_=0;
    uint64_t last_late_=0;
    static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
    static void cu(CUresult r){if(r!=CUDA_SUCCESS){const char* s=nullptr;cuGetErrorString(r,&s);throw std::runtime_error(s?s:"CUDA failure");}}
    static bool ready(GLsync f){auto r=glClientWaitSync(f,0,0);require(r!=GL_WAIT_FAILED,"GPU fence poll failed");return r==GL_ALREADY_SIGNALED||r==GL_CONDITION_SATISFIED;}
    static GLuint tex(GLenum internal,GLenum format,unsigned w,unsigned h){
        GLuint t=0;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,internal,w,h,0,format,GL_UNSIGNED_BYTE,nullptr);
        return t;
    }
    static GLuint shader(GLenum type,const char* source){
        GLuint s=glCreateShader(type);glShaderSource(s,1,&source,nullptr);glCompileShader(s);
        GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if(!ok){glDeleteShader(s);throw std::runtime_error("GPU shader compile failed");}return s;
    }
public:
    int ordinal=-1;
    GpuReceiver()=default;
    GpuReceiver(const GpuReceiver&)=delete;
    ~GpuReceiver(){
        if(context_!=EGL_NO_CONTEXT)eglDestroyContext(display_,context_);
        if(surface_!=EGL_NO_SURFACE)eglDestroySurface(display_,surface_);
    }
    bool setup(){ // Caller owns OBS graphics; no worker exists.
        try{
            require(gs_get_device_type()==GS_DEVICE_OPENGL,"GPU receiver requires OpenGL");
            display_=eglGetCurrentDisplay();auto share=eglGetCurrentContext();
            require(display_!=EGL_NO_DISPLAY&&share!=EGL_NO_CONTEXT,"GPU receiver requires EGL");
            const char* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            require(renderer&&strstr(renderer,"NVIDIA"),"GPU receiver requires NVIDIA GL");
            GLint major=0,minor=0;glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
            bool copy_image=major>4||(major==4&&minor>=3);
            GLint extensions=0;glGetIntegerv(GL_NUM_EXTENSIONS,&extensions);
            for(GLint i=0;i<extensions&&!copy_image;++i){
                const auto* ext=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
                copy_image=ext&&strcmp(ext,"GL_ARB_copy_image")==0;
            }
            require(copy_image&&eglGetProcAddress("glCopyImageSubData"),"GPU receiver requires GL_ARB_copy_image or GL 4.3");
            cu(cuInit(0));CUdevice devices[8]{};unsigned count=0;
            cu(cuGLGetDevices(&count,devices,8,CU_GL_DEVICE_LIST_ALL));require(count==1,"ambiguous GPU device");ordinal=devices[0];
            EGLint id=0;require(eglQueryContext(display_,share,EGL_CONFIG_ID,&id),"EGL config query");
            EGLint attrs[]={EGL_CONFIG_ID,id,EGL_NONE};EGLConfig config=nullptr;EGLint n=0;
            require(eglChooseConfig(display_,attrs,&config,1,&n)&&n==1,"EGL config");
            require(eglBindAPI(EGL_OPENGL_API),"EGL API");
            EGLint ca[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,3,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
            context_=eglCreateContext(display_,config,share,ca);require(context_!=EGL_NO_CONTEXT,"EGL shared context");
            const char* ext=eglQueryString(display_,EGL_EXTENSIONS);
            if(!ext||!strstr(ext,"EGL_KHR_surfaceless_context")){
                EGLint pa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
                surface_=eglCreatePbufferSurface(display_,config,pa);require(surface_!=EGL_NO_SURFACE,"EGL pbuffer");
            }
            return true;
        }catch(const std::exception& e){blog(LOG_WARNING,"[appbridge-ratcast] GPU setup: %s",e.what());return false;}
    }
    bool begin(){
        fault_=false;submitted_=published_=blocked_=0;last_late_=0;
        if(!eglBindAPI(EGL_OPENGL_API)||!eglMakeCurrent(display_,surface_,surface_,context_))return false;
        bound_=true;return true;
    }
    void init(const AVFrame* frame){
        w_=frame->width;h_=frame->height;
        require(w_&&h_&&w_<=1920&&h_<=1080&&!(w_%2)&&!(h_%2),"unsupported GPU size");
        auto* hw=reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
        auto* dev=static_cast<AVCUDADeviceContext*>(hw->device_ctx->hwctx);
        cuda_=dev->cuda_ctx;stream_=dev->stream;
        planes_[0]=tex(GL_R8,GL_RED,w_,h_);planes_[1]=tex(GL_RG8,GL_RG,w_/2,h_/2);
        for(auto& slot:slots_)slot.texture=tex(GL_RGBA8,GL_RGBA,w_,h_);
        glGenFramebuffers(1,&fbo_);glGenVertexArrays(1,&vao_);
        const char* vs=R"(#version 330 core
        void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0,1);})";
        const char* fs=R"(#version 330 core
        uniform sampler2D yplane,uvplane;
        uniform vec4 coefficients,range;
        out vec4 color;
        void main(){ivec2 p=ivec2(gl_FragCoord.xy);
            float y=(texelFetch(yplane,p,0).r*255.0-range.x)/range.y;
            vec2 uv=(texelFetch(uvplane,p/2,0).rg*255.0-128.0)/range.z;
            color=vec4(y+coefficients.x*uv.y,y-coefficients.y*uv.x-coefficients.z*uv.y,y+coefficients.w*uv.x,1);})";
        auto v=shader(GL_VERTEX_SHADER,vs);GLuint f=0;
        try{f=shader(GL_FRAGMENT_SHADER,fs);}catch(...){glDeleteShader(v);throw;}
        program_=glCreateProgram();glAttachShader(program_,v);glAttachShader(program_,f);glLinkProgram(program_);
        glDeleteShader(v);glDeleteShader(f);GLint ok=0;glGetProgramiv(program_,GL_LINK_STATUS,&ok);require(ok,"GPU shader link");
        cu(cuCtxPushCurrent(cuda_));
        try{CUdevice actual=-1;cu(cuCtxGetDevice(&actual));require(actual==ordinal,"decoder/GL GPU mismatch");
            cu(cuGraphicsGLRegisterImage(&resources_[0],planes_[0],GL_TEXTURE_2D,CU_GRAPHICS_REGISTER_FLAGS_WRITE_DISCARD));
            cu(cuGraphicsGLRegisterImage(&resources_[1],planes_[1],GL_TEXTURE_2D,CU_GRAPHICS_REGISTER_FLAGS_WRITE_DISCARD));}
        catch(...){CUcontext popped;cuCtxPopCurrent(&popped);throw;}
        CUcontext popped;cu(cuCtxPopCurrent(&popped));
        require(glGetError()==GL_NO_ERROR,"GPU allocation failed");
        std::lock_guard<std::mutex> lock(mutex_);active_=true;
    }
    void retire(Slot& slot){
        if(slot.state==Retired&&ready(slot.retired)){
            glDeleteSync(slot.retired);glDeleteSync(slot.ready);slot.retired=slot.ready=nullptr;slot.state=Free;
        }
    }
    template<class Cancel> bool submit(const AVFrame* frame,uint64_t stamp,Cancel cancelled){
        using namespace std::chrono_literals;
        try{
            require(frame->format==AV_PIX_FMT_CUDA&&frame->hw_frames_ctx,"expected CUDA surface");
            auto* hw=reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data);
            require(hw->sw_format==AV_PIX_FMT_NV12&&frame->data[0]&&frame->data[1],"GPU receiver requires NV12");
            require(hw->device_ctx&&hw->device_ctx->type==AV_HWDEVICE_TYPE_CUDA,"GPU receiver requires CUDA device");
            require(frame->color_range==AVCOL_RANGE_MPEG||frame->color_range==AVCOL_RANGE_JPEG||frame->color_range==AVCOL_RANGE_UNSPECIFIED,"unsupported range");
            require(frame->colorspace==AVCOL_SPC_BT709||frame->colorspace==AVCOL_SPC_SMPTE170M||frame->colorspace==AVCOL_SPC_BT470BG||frame->colorspace==AVCOL_SPC_UNSPECIFIED,"unsupported matrix");
            const auto now=os_gettime_ns();
            require(!(stamp>now&&stamp-now>5000000000ull)&&!(now>stamp&&now-stamp>500000000ull),"GPU timestamp outside playout window");
            if(!w_)init(frame);
            require(frame->width==int(w_)&&frame->height==int(h_)&&frame->linesize[0]>=int(w_)&&frame->linesize[1]>=int(w_),"GPU format changed");
            Slot* slot=nullptr;bool waited=false;
            while(!slot&&!cancelled()&&!fault_){
                {std::lock_guard<std::mutex> lock(mutex_);
                    for(auto& s:slots_){retire(s);if(s.state==Free&&!slot)slot=&s;}}
                if(!slot){if(!waited){++blocked_;waited=true;}std::this_thread::sleep_for(2ms);}
                if(os_gettime_ns()>stamp+500000000ull)return false;
            }
            if(!slot||cancelled()||fault_)return false;
            cu(cuCtxPushCurrent(cuda_));bool mapped=false;
            try{
                cu(cuStreamSynchronize(stream_));cu(cuGraphicsMapResources(2,resources_,stream_));mapped=true;
                for(int i=0;i<2;++i){
                    CUarray target=nullptr;cu(cuGraphicsSubResourceGetMappedArray(&target,resources_[i],0,0));
                    CUDA_MEMCPY2D c{};c.srcMemoryType=CU_MEMORYTYPE_DEVICE;c.srcDevice=reinterpret_cast<CUdeviceptr>(frame->data[i]);
                    c.srcPitch=frame->linesize[i];c.dstMemoryType=CU_MEMORYTYPE_ARRAY;c.dstArray=target;c.WidthInBytes=w_;c.Height=i?h_/2:h_;
                    cu(cuMemcpy2DAsync(&c,stream_));
                }
                cu(cuGraphicsUnmapResources(2,resources_,stream_));mapped=false;cu(cuStreamSynchronize(stream_));
            }catch(...){if(mapped)cuGraphicsUnmapResources(2,resources_,stream_);cuStreamSynchronize(stream_);CUcontext popped;cuCtxPopCurrent(&popped);throw;}
            CUcontext popped;cu(cuCtxPopCurrent(&popped));
            glBindFramebuffer(GL_FRAMEBUFFER,fbo_);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,slot->texture,0);
            require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"GPU framebuffer");
            glViewport(0,0,w_,h_);glUseProgram(program_);glBindVertexArray(vao_);
            bool bt709=frame->colorspace==AVCOL_SPC_BT709;
            if(bt709)glUniform4f(glGetUniformLocation(program_,"coefficients"),1.5748f,.187324f,.468124f,1.8556f);
            else glUniform4f(glGetUniformLocation(program_,"coefficients"),1.402f,.344136f,.714136f,1.772f);
            bool full=frame->color_range==AVCOL_RANGE_JPEG;
            glUniform4f(glGetUniformLocation(program_,"range"),full?0.f:16.f,full?255.f:219.f,full?255.f:224.f,0);
            glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,planes_[0]);glUniform1i(glGetUniformLocation(program_,"yplane"),0);
            glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,planes_[1]);glUniform1i(glGetUniformLocation(program_,"uvplane"),1);
            glDrawArrays(GL_TRIANGLES,0,3);require(glGetError()==GL_NO_ERROR,"GPU draw");
            auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);require(fence!=nullptr,"GPU publish fence");glFlush();
            {std::lock_guard<std::mutex> lock(mutex_);slot->ready=fence;slot->stamp=stamp;slot->state=Ready;++submitted_;}
            return true;
        }catch(const std::exception& e){blog(LOG_WARNING,"[appbridge-ratcast] GPU decode publication: %s",e.what());fault_=true;return false;}
    }
    void tick(GpuPublication& front){
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);if(!lock)return;
        if(clear_pending_){front.clear();clear_pending_=false;}
        if(!active_||fault_)return;
        try{
            Slot* next=nullptr;
            for(auto& s:slots_)if(s.state==Ready&&(!next||s.stamp<next->stamp))next=&s;
            auto now=os_gettime_ns();
            if(!next||next->stamp>now||!ready(next->ready))return;
            require(front.publish_copy(w_,h_,[&](gs_texture_t* dst){
                auto* name=static_cast<GLuint*>(gs_texture_get_obj(dst));if(!name||!*name)return false;
                glCopyImageSubData(next->texture,GL_TEXTURE_2D,0,0,0,0,*name,GL_TEXTURE_2D,0,0,0,0,w_,h_,1);
                return glGetError()==GL_NO_ERROR;
            }),"GPU OBS copy");
            next->retired=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);require(next->retired!=nullptr,"GPU retire fence");
            glFlush();next->state=Retired;++published_;
            last_late_=std::max(last_late_,now-next->stamp);
        }catch(const std::exception& e){blog(LOG_WARNING,"[appbridge-ratcast] GPU tick: %s",e.what());fault_=true;front.clear();}
    }
    template<class Cancel> bool drain(Cancel cancelled){
        using namespace std::chrono_literals;
        auto deadline=std::chrono::steady_clock::now()+5s;
        while(!cancelled()&&!fault_&&std::chrono::steady_clock::now()<deadline){
            {std::lock_guard<std::mutex> lock(mutex_);if(submitted_==published_)return true;}
            std::this_thread::sleep_for(2ms);
        }return false;
    }
    // Worker only. Caller has stopped submissions; no OBS context acquisition.
    void end(bool clear){
        if(!bound_)return;
        {std::lock_guard<std::mutex> lock(mutex_);active_=false;if(clear||fault_)clear_pending_=true;}
        // All consumer copies were flushed before relinquishing the mutex.
        // GPU waits are confined to the worker.
        for(auto& slot:slots_){
            if(slot.retired){glWaitSync(slot.retired,0,GL_TIMEOUT_IGNORED);glDeleteSync(slot.retired);}
            if(slot.ready)glDeleteSync(slot.ready);
        }
        glFinish();
        if(cuda_&&cuCtxPushCurrent(cuda_)==CUDA_SUCCESS){
            for(auto& resource:resources_)if(resource)cuGraphicsUnregisterResource(resource);
            CUcontext popped;cuCtxPopCurrent(&popped);
        }
        for(auto& slot:slots_){glDeleteTextures(1,&slot.texture);slot=Slot{};}
        glDeleteTextures(2,planes_);glDeleteFramebuffers(1,&fbo_);glDeleteVertexArrays(1,&vao_);glDeleteProgram(program_);
        blog(LOG_INFO,"[appbridge-ratcast] GPU playout submitted=%zu published=%zu blocked=%zu late_max_us=%llu",submitted_,published_,blocked_,(unsigned long long)(last_late_/1000));
        w_=h_=fbo_=vao_=program_=0;planes_[0]=planes_[1]=0;resources_[0]=resources_[1]=nullptr;cuda_=nullptr;stream_=nullptr;
        eglMakeCurrent(display_,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);bound_=false;
    }
    void invalidate(){std::lock_guard<std::mutex> lock(mutex_);clear_pending_=true;}
};
}
