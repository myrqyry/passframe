// Synthetic GPU-only DMA-BUF layout-conversion qualification.
// Only fixture initialization and final verification touch CPU pixels.
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <obs.h>
#include <obs-nix-platform.h>
#include <util/bmem.h>
#include <X11/Xlib.h>
#include <vulkan/vulkan.h>
#include <drm_fourcc.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <array>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <memory>
#include "vulkan_layout.hpp"
#include "presentation.hpp"
using namespace appbridge::display;
namespace {
struct Buffer{
    Vk &vk;VkBuffer buffer{};VkDeviceMemory memory{};
    explicit Buffer(Vk &v):vk(v){}
    ~Buffer(){if(buffer)vkDestroyBuffer(vk.device,buffer,nullptr);if(memory)vkFreeMemory(vk.device,memory,nullptr);}
    void upload(const std::vector<uint8_t>& data){
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=data.size();ci.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        vkcheck(vkCreateBuffer(vk.device,&ci,nullptr,&buffer),"Fixture upload buffer");
        VkMemoryRequirements r{};vkGetBufferMemoryRequirements(vk.device,buffer,&r);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=r.size;ai.memoryTypeIndex=vk.type(r.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        vkcheck(vkAllocateMemory(vk.device,&ai,nullptr,&memory),"Fixture upload allocation");vkcheck(vkBindBufferMemory(vk.device,buffer,memory,0),"Bind upload");
        void *p=nullptr;vkcheck(vkMapMemory(vk.device,memory,0,data.size(),0,&p),"Fixture map");std::memcpy(p,data.data(),data.size());vkUnmapMemory(vk.device,memory);
    }
};
void verify_gl(OutputImage &image,uint32_t w,uint32_t h,const std::vector<uint8_t>& pixels){
    Graphics graphics;
    auto *imported=image.texture();
    require(imported,"OBS block-linear DMA-BUF import failed");
    require(image.texture()==imported,"Duplicate texture import within lease");
    require(fcntl(image.exported_fd(),F_GETFD)>=0,"Output descriptor not retained");
    // Compare actual shader presentation in a known RGBA destination,
    // not the backend-dependent byte order of a BGRX staging surface.
    auto *private_copy=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
    const bool copied=display_copy_opaque(private_copy,imported,w,h);
    auto *target=gs_texrender_create(GS_RGBA,GS_ZS_NONE);
    auto *stage=gs_stagesurface_create(w,h,GS_RGBA);
    bool ok=false;unsigned mismatch=0;
    if(copied&&target&&stage&&gs_texrender_begin(target,w,h)){
        gs_ortho(0,float(w),0,float(h),-100,100);
        gs_blend_state_push();gs_enable_blending(false);
        auto *effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
        gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),gs_texrender_get_texture(private_copy));
        while(gs_effect_loop(effect,"Draw"))gs_draw_sprite(gs_texrender_get_texture(private_copy),0,w,h);
        gs_blend_state_pop();gs_texrender_end(target);
        gs_stage_texture(stage,gs_texrender_get_texture(target));
        uint8_t *data=nullptr;uint32_t pitch=0;
        if(gs_stagesurface_map(stage,&data,&pitch)){
            ok=pitch>=w*4;
            if(ok)for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)for(unsigned c=0;c<3;++c)
                mismatch+=data[y*pitch+x*4+c]!=pixels[(y*w+x)*4+2-c];
            if(ok)for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)ok&=data[y*pitch+x*4+3]==255;
            std::printf("RGBA readback sample: %u %u %u, expected %u %u %u\n",data[4],data[5],data[6],pixels[6],pixels[5],pixels[4]);
            gs_stagesurface_unmap(stage);
        }
    }
    // Native fences are optional on other drivers; strict host qualification
    // explicitly opts in rather than weakening the base Vulkan fixture.
    if(std::getenv("APPBRIDGE_TEST_NATIVE_FENCE")){
        // Export a real native fence from the same OBS graphics context.
        Fd wake;
        NativeFenceExporter native;
        require(native.init(),"OBS EGL native fence unavailable");
        wake.value=native.export_after_commands();
        require(wake.value>=0,"Native fence export failed");
        pollfd wait{wake.value,POLLIN,0};
        require(poll(&wait,1,1000)==1&&(wait.revents&POLLIN)&&!(wait.revents&(POLLERR|POLLNVAL)),"Native fence did not signal");
        sync_file_info info{};
        require(ioctl(wake.value,SYNC_IOC_FILE_INFO,&info)==0&&info.status==1,"Native fence is not a signaled sync_file");
    }
    glFinish();
    if(stage)gs_stagesurface_destroy(stage);
    if(target)gs_texrender_destroy(target);
    if(private_copy)gs_texrender_destroy(private_copy);
    std::printf("OBS readback %ux%u modifier=0x%llx mismatched RGB bytes=%u\n",w,h,(unsigned long long)image.mod,mismatch);
    require(ok&&!mismatch,"OBS RGB parity failed");
}
void run(){
    std::array<uint8_t,VK_UUID_SIZE> uuid{};gl_modifiers(uuid);
    Vk vk;vk.init(uuid);
    const bool strict_hints=std::getenv("APPBRIDGE_TEST_VULKAN_HINTS")!=nullptr;
    LinearConverter converter;converter.init(strict_hints);
    require(vk.supported(0,VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT,1280,720),"Linear fixture export unsupported");
    unsigned frame=0;
    for(auto size:{std::pair{1280u,720u},std::pair{1280u,720u},std::pair{37u,19u},std::pair{37u,19u},std::pair{1280u,720u}}){
        ++frame;
        auto [w,h]=size;std::vector<uint8_t> pixels(size_t(w)*h*4);
        for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x){
            auto i=(size_t(y)*w+x)*4;pixels[i]=uint8_t(x*7+y*3+frame*17);pixels[i+1]=uint8_t(x+y*11+frame*23);pixels[i+2]=uint8_t(x*13+y+frame*31);pixels[i+3]=uint8_t(x*17+y*5);
        }
        Buffer upload(vk);upload.upload(pixels);
        Image producer(vk);producer.create(w,h,0,VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        vk.execute([&](VkCommandBuffer cmd){
            bool nested_rejected=false;
            try{vk.execute([](VkCommandBuffer){});}
            catch(const std::runtime_error &e){nested_rejected=std::string(e.what())=="Vulkan command slot already executing";}
            require(nested_rejected,"Nested recording admitted");
            barrier(cmd,producer.image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT);
            VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={w,h,1};
            vkCmdCopyBufferToImage(cmd,upload.buffer,producer.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            barrier(cmd,producer.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,0,vk.family,VK_QUEUE_FAMILY_FOREIGN_EXT);
        });
        Fd linear;producer.export_to(linear);
        require(producer.layout.offset<=UINT32_MAX&&producer.layout.rowPitch<=UINT32_MAX,"Fixture plane overflow");
        // Exercise exactly the stream's converter, on a separate VkDevice,
        // including exported sync_file wait and borrowed-fd duplication.
        converter.begin(linear.value,w,h,uint32_t(producer.layout.offset),uint32_t(producer.layout.rowPitch));
        require(converter.in_flight(),"Submission did not retain input lease");
        require(converter.completed_submissions()==frame-1,"Completion counted before collection");
        bool pending_rejected=false;
        try{converter.begin(linear.value,w,h,uint32_t(producer.layout.offset),uint32_t(producer.layout.rowPitch));}
        catch(const std::runtime_error &){pending_rejected=true;}
        require(pending_rejected,"Overlapping pending submission admitted");
        Fd hint;hint.value=converter.take_completion_hint();
        if(strict_hints)require(hint.value>=-1,"No native Vulkan completion hint");
        else require(hint.value==-2,"Unrequested native hint");
        require(converter.take_completion_hint()==-2,"Native completion hint exported twice");
        if(hint.value>=0){
            pollfd wait{hint.value,POLLIN,0};
            require(poll(&wait,1,1000)==1&&(wait.revents&POLLIN)&&!(wait.revents&(POLLERR|POLLNVAL)),"Vulkan completion hint failed");
        }
        auto dest=converter.complete(false);
        if(!dest)dest=converter.complete(true);
        require(dest && !converter.in_flight(),"Completion did not transfer output lease");
        require(!converter.complete(false),"Duplicate completion admitted");
        require(fcntl(linear.value,F_GETFD)>=0,"Converter closed producer fd");
        // A second conversion must not overwrite a still-leased output.
        bool busy_rejected=false;
        try{auto unexpected=converter.convert(linear.value,w,h,uint32_t(producer.layout.offset),uint32_t(producer.layout.rowPitch));}
        catch(const std::runtime_error &e){busy_rejected=std::string(e.what())=="Vulkan output still leased";}
        require(busy_rejected,"Converter admitted an overlapping output lease");
        verify_gl(*dest,w,h,pixels);
        // A separate converter is destroyed with a submitted, uncollected
        // copy; the imported image must outlive the device drain.
        if(frame==1){
            {
                LinearConverter abandoned;abandoned.init(strict_hints);
                abandoned.begin(linear.value,w,h,uint32_t(producer.layout.offset),uint32_t(producer.layout.rowPitch));
                require(abandoned.in_flight(),"Missing pending conversion");
            }
            require(fcntl(linear.value,F_GETFD)>=0,"Drain closed borrowed producer fd");
            LinearConverter synchronous;synchronous.init();
            auto result=synchronous.convert(linear.value,w,h,uint32_t(producer.layout.offset),uint32_t(producer.layout.rowPitch));
            require(result && !synchronous.in_flight()&&synchronous.completed_submissions()==1,"Synchronous wrapper failed");
            verify_gl(*result,w,h,pixels);
        }
    }
    require(converter.output_allocations()==3,"Unexpected output allocation count");
    require(converter.output_imports()==3,"Unexpected OBS import count");
    require(vk.completed_submissions==frame&&converter.completed_submissions()==frame,"Missing completed submissions");
    require(vk.command_allocations==1&&vk.fence_allocations==1,"Producer allocated multiple command/fence pairs");
    require(converter.command_allocations()==1&&converter.fence_allocations()==1,"Converter allocated multiple command/fence pairs");
    // Inject a recording failure after successful reuse. No further
    // submission may touch the uncertain command slot.
    bool recording_failed=false;
    try{vk.execute([](VkCommandBuffer){throw std::runtime_error("fixture recording failure");});}
    catch(const std::runtime_error &e){recording_failed=std::string(e.what())=="fixture recording failure";}
    require(recording_failed,"Recording failure not propagated");
    bool retired_rejected=false;
    try{vk.execute([](VkCommandBuffer){});}
    catch(const std::runtime_error &e){retired_rejected=std::string(e.what())=="Vulkan command slot retired";}
    require(retired_rejected&&vk.completed_submissions==frame,"Failed command slot reused");
    std::puts("Split submission, single hint transfer, pending drain and synchronous wrapper: PASS");
    std::puts("Persistent command/fence pair, nested rejection and failed-slot retirement: PASS");
    std::printf("Vulkan output allocations=%llu for %u changing frames\n",
        static_cast<unsigned long long>(converter.output_allocations()),frame);
}
}
int main(){
    XInitThreads();auto *display=XOpenDisplay(nullptr);if(!display)return 1;
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);obs_set_nix_platform_display(display);
    if(!obs_startup("en-US",nullptr,nullptr)){XCloseDisplay(display);return 1;}
    obs_video_info v{};v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;v.base_width=1280;v.base_height=720;
    v.output_width=320;v.output_height=180;v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_709;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    int rc=1;
    if(obs_reset_video(&v)==OBS_VIDEO_SUCCESS){
        try{run();std::puts("Linear DMA-BUF -> Vulkan block-linear -> OBS exact RGB: PASS");rc=0;}
        catch(const std::exception &e){std::fprintf(stderr,"Vulkan layout fixture: %s\n",e.what());}
    }
    obs_shutdown();XCloseDisplay(display);return rc;
}
