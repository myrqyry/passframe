#pragma once
// Experimental worker-lane Vulkan layout conversion.
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <obs.h>
#include <obs-nix-platform.h>
#include <util/bmem.h>
#include <X11/Xlib.h>
#include <vulkan/vulkan.h>
#include <drm_fourcc.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
#include <linux/sync_file.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <array>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <memory>
namespace appbridge::display {
inline void require(bool ok,const char *msg){if(!ok)throw std::runtime_error(msg);}
inline void vkcheck(VkResult r,const char *msg){if(r!=VK_SUCCESS)throw std::runtime_error(std::string(msg)+": "+std::to_string(r));}
struct Fd {
    int value=-1;
    ~Fd(){if(value>=0)close(value);}
    Fd()=default;Fd(const Fd&)=delete;Fd& operator=(const Fd&)=delete;
};
// Snapshot the implicit producer write dependency while the caller owns
// the actual PipeWire buffer. Readiness is kernel sync_file status, never
// merely an io-loop wakeup. Keep this proof bound to its original plane fd.
class ProducerFence {
    int plane_;
    Fd fence_;
public:
    explicit ProducerFence(int plane):plane_(plane){
        require(plane>=0,"Invalid DMA-BUF producer plane");
        dma_buf_export_sync_file sync{};sync.flags=DMA_BUF_SYNC_READ;sync.fd=-1;
        require(ioctl(plane,DMA_BUF_IOCTL_EXPORT_SYNC_FILE,&sync)==0&&sync.fd>=0,
                "Cannot export DMA-BUF producer fence");
        fence_.value=sync.fd;
        require(fcntl(fence_.value,F_SETFD,FD_CLOEXEC)==0,"Cannot protect producer fence descriptor");
    }
    int fd() const noexcept{return fence_.value;}
    bool ready(int plane) const {
        require(plane==plane_,"Producer fence belongs to another plane");
        sync_file_info info{};
        require(ioctl(fence_.value,SYNC_IOC_FILE_INFO,&info)==0&&info.status>=0,
                "DMA-BUF producer fence failed");
        return info.status==1;
    }
    void wait(int plane) const {
        if(ready(plane))return;
        pollfd event{fd(),POLLIN,0};
        require(poll(&event,1,100)==1&&(event.revents&POLLIN)&&
                !(event.revents&(POLLERR|POLLNVAL|POLLHUP))&&ready(plane),
                "DMA-BUF producer fence not ready");
    }
};
struct Graphics {Graphics(){obs_enter_graphics();}~Graphics(){obs_leave_graphics();}};
// Native EGL fence is a wakeup hint, not a replacement for the GL
// completion check. Call only in the current OBS graphics context.
class NativeFenceExporter {
    EGLDisplay display_=EGL_NO_DISPLAY;
    PFNEGLCREATESYNCKHRPROC create_=nullptr;
    PFNEGLDESTROYSYNCKHRPROC destroy_=nullptr;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_=nullptr;
public:
    bool init(){
        display_=eglGetCurrentDisplay();
        if(display_==EGL_NO_DISPLAY||eglGetCurrentContext()==EGL_NO_CONTEXT)return false;
        const char *ext=eglQueryString(display_,EGL_EXTENSIONS);
        if(!ext)return false;
        const std::string extensions=std::string(" ")+ext+" ";
        if(extensions.find(" EGL_ANDROID_native_fence_sync ")==std::string::npos ||
           extensions.find(" EGL_KHR_fence_sync ")==std::string::npos)return false;
        create_=reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR"));
        destroy_=reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR"));
        dup_=reinterpret_cast<PFNEGLDUPNATIVEFENCEFDANDROIDPROC>(eglGetProcAddress("eglDupNativeFenceFDANDROID"));
        return create_&&destroy_&&dup_;
    }
    int export_after_commands(){
        if(!create_||!destroy_||!dup_||display_!=eglGetCurrentDisplay()||
           eglGetCurrentContext()==EGL_NO_CONTEXT)return -1;
        const EGLint attrs[]={EGL_NONE};
        auto sync=create_(display_,EGL_SYNC_NATIVE_FENCE_ANDROID,attrs);
        if(sync==EGL_NO_SYNC_KHR)return -1;
        glFlush();
        int fd=dup_(display_,sync);
        if(!destroy_(display_,sync)){if(fd>=0)close(fd);return -1;}
        if(fd<0)return -1;
        sync_file_info info{};
        if(fcntl(fd,F_SETFD,FD_CLOEXEC)<0 || ioctl(fd,SYNC_IOC_FILE_INFO,&info)<0 || info.status<0){
            close(fd);return -1;
        }
        return fd;
    }
};
struct Vk {
    Vk()=default;Vk(const Vk&)=delete;Vk& operator=(const Vk&)=delete;
    VkInstance instance{};VkPhysicalDevice physical{};VkDevice device{};VkQueue queue{};
    VkCommandPool pool{};uint32_t family=0;
    uint64_t command_allocations=0,fence_allocations=0,completed_submissions=0;
private:
    VkCommandBuffer command_{};
    VkFence completion_{};
    bool executing_=false,retired_=false,hints_enabled_=false;
    VkSemaphore notification_{};
    PFN_vkGetSemaphoreFdKHR semaphore_fd_{};
    Fd hint_;
    int hint_state_=-2; // -2 unavailable, -1 already signaled, >=0 owned fd
    void retire() noexcept {
        retired_=true;
        if(device)vkDeviceWaitIdle(device);
        executing_=false;
    }
    void clear_hint() noexcept {
        if(hint_.value>=0){close(hint_.value);hint_.value=-1;}
        hint_state_=-2;
    }
public:
    PFN_vkGetMemoryFdKHR export_fd{};
    PFN_vkGetMemoryFdPropertiesKHR fd_properties{};
    PFN_vkGetImageDrmFormatModifierPropertiesEXT modifier_properties{};
    ~Vk(){
        if(device){
            vkDeviceWaitIdle(device);
            if(notification_)vkDestroySemaphore(device,notification_,nullptr);
            if(completion_)vkDestroyFence(device,completion_,nullptr);
            if(pool)vkDestroyCommandPool(device,pool,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    void init(const std::array<uint8_t,VK_UUID_SIZE>& uuid,bool request_hints=false){
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_2;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;
        vkcheck(vkCreateInstance(&ci,nullptr,&instance),"Vulkan instance");
        uint32_t n=0;vkcheck(vkEnumeratePhysicalDevices(instance,&n,nullptr),"Enumerate GPUs");
        std::vector<VkPhysicalDevice> devices(n);vkcheck(vkEnumeratePhysicalDevices(instance,&n,devices.data()),"Read GPUs");
        for(auto p:devices){
            VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
            VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&id};
            vkGetPhysicalDeviceProperties2(p,&props);
            if(std::memcmp(id.deviceUUID,uuid.data(),uuid.size())==0){
                require(!physical,"Ambiguous GPU UUID");physical=p;std::printf("Vulkan matched OBS GPU: %s\n",props.properties.deviceName);
            }
        }
        require(physical,"No Vulkan device matches OBS OpenGL UUID");
        vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,nullptr);
        std::vector<VkQueueFamilyProperties> qs(n);vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,qs.data());
        auto q=std::find_if(qs.begin(),qs.end(),[](auto &v){return v.queueCount&&(v.queueFlags&VK_QUEUE_GRAPHICS_BIT);});
        require(q!=qs.end(),"No graphics queue");family=uint32_t(q-qs.begin());
        std::vector<const char *> extensions={VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
            VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
        if(request_hints){
            uint32_t count=0;
            vkcheck(vkEnumerateDeviceExtensionProperties(physical,nullptr,&count,nullptr),"Count device extensions");
            std::vector<VkExtensionProperties> available(count);
            vkcheck(vkEnumerateDeviceExtensionProperties(physical,nullptr,&count,available.data()),"Read device extensions");
            if(std::any_of(available.begin(),available.end(),[](const auto &e){return std::strcmp(e.extensionName,VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME)==0;})){
                VkPhysicalDeviceExternalSemaphoreInfo si{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
                si.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
                VkExternalSemaphoreProperties sp{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
                vkGetPhysicalDeviceExternalSemaphoreProperties(physical,&si,&sp);
                hints_enabled_=(sp.externalSemaphoreFeatures&VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT)&&
                    (sp.compatibleHandleTypes&si.handleType);
                if(hints_enabled_)extensions.push_back(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
            }
        }
        float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
        di.enabledExtensionCount=uint32_t(extensions.size());di.ppEnabledExtensionNames=extensions.data();
        vkcheck(vkCreateDevice(physical,&di,nullptr,&device),"Vulkan device");
        vkGetDeviceQueue(device,family,0,&queue);
        if(hints_enabled_){
            semaphore_fd_=reinterpret_cast<PFN_vkGetSemaphoreFdKHR>(vkGetDeviceProcAddr(device,"vkGetSemaphoreFdKHR"));
            VkExportSemaphoreCreateInfo ei{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
            ei.handleTypes=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
            VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&ei};
            if(!semaphore_fd_||vkCreateSemaphore(device,&si,nullptr,&notification_)!=VK_SUCCESS)
                hints_enabled_=false;
        }
        export_fd=reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device,"vkGetMemoryFdKHR"));
        fd_properties=reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(vkGetDeviceProcAddr(device,"vkGetMemoryFdPropertiesKHR"));
        modifier_properties=reinterpret_cast<PFN_vkGetImageDrmFormatModifierPropertiesEXT>(vkGetDeviceProcAddr(device,"vkGetImageDrmFormatModifierPropertiesEXT"));
        require(export_fd&&fd_properties&&modifier_properties,"Missing external-memory entry points");
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pi.queueFamilyIndex=family;pi.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        vkcheck(vkCreateCommandPool(device,&pi,nullptr,&pool),"Command pool");
    }
    uint32_t type(uint32_t bits,VkMemoryPropertyFlags flags){
        VkPhysicalDeviceMemoryProperties m{};vkGetPhysicalDeviceMemoryProperties(physical,&m);
        for(uint32_t i=0;i<m.memoryTypeCount;++i)if((bits&(1u<<i))&&(m.memoryTypes[i].propertyFlags&flags)==flags)return i;
        throw std::runtime_error("No compatible memory type");
    }
    bool supported(uint64_t mod,VkImageUsageFlags usage,VkExternalMemoryFeatureFlags needed,uint32_t w,uint32_t h){
        VkPhysicalDeviceImageDrmFormatModifierInfoEXT mi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT};
        mi.drmFormatModifier=mod;mi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        VkPhysicalDeviceExternalImageFormatInfo ei{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,&mi};
        ei.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkPhysicalDeviceImageFormatInfo2 fi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,&ei};
        fi.format=VK_FORMAT_B8G8R8A8_UNORM;fi.type=VK_IMAGE_TYPE_2D;fi.tiling=VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;fi.usage=usage;
        VkExternalImageFormatProperties ext{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 out{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,&ext};
        if(vkGetPhysicalDeviceImageFormatProperties2(physical,&fi,&out)!=VK_SUCCESS)return false;
        return (ext.externalMemoryProperties.externalMemoryFeatures&needed)==needed&&
            (ext.externalMemoryProperties.compatibleHandleTypes&VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT)&&
            w<=out.imageFormatProperties.maxExtent.width&&h<=out.imageFormatProperties.maxExtent.height;
    }
    template<class Work> void submit(Work work){
        require(!executing_,"Vulkan command slot already executing");
        require(!retired_,"Vulkan command slot retired");
        clear_hint();
        executing_=true;
        try{
            if(!command_){
                VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
                ai.commandPool=pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
                vkcheck(vkAllocateCommandBuffers(device,&ai,&command_),"Allocate command");++command_allocations;
                VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
                vkcheck(vkCreateFence(device,&fc,nullptr,&completion_),"Create fence");++fence_allocations;
            }else{
                // The previous execute returned only after its fence completed.
                vkcheck(vkResetCommandPool(device,pool,0),"Reset command pool");
                vkcheck(vkResetFences(device,1,&completion_),"Reset completion fence");
            }
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkcheck(vkBeginCommandBuffer(command_,&bi),"Begin command");
            work(command_);
            vkcheck(vkEndCommandBuffer(command_),"End command");
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            si.commandBufferCount=1;si.pCommandBuffers=&command_;
            if(hints_enabled_){si.signalSemaphoreCount=1;si.pSignalSemaphores=&notification_;}
            vkcheck(vkQueueSubmit(queue,1,&si,completion_),"Submit GPU copy");
            // Export transfers the semaphore payload, leaving the independent
            // fence intact. On export failure never signal this semaphore again.
            if(hints_enabled_){
                VkSemaphoreGetFdInfoKHR info{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
                info.semaphore=notification_;info.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
                int fd=-1;
                if(semaphore_fd_(device,&info,&fd)==VK_SUCCESS && fd>=-1){
                    hint_.value=fd;
                    sync_file_info file{};
                    if(fd==-1 || (fcntl(fd,F_SETFD,FD_CLOEXEC)==0 &&
                       ioctl(fd,SYNC_IOC_FILE_INFO,&file)==0 && file.status>=0))hint_state_=fd;
                    else {clear_hint();hints_enabled_=false;}
                }else{hints_enabled_=false;}
            }
        }catch(...){retire();throw;}
    }
    void disable_completion_hints() noexcept {hints_enabled_=false;clear_hint();}
    int take_completion_hint() noexcept {
        int result=hint_state_;
        hint_.value=-1;hint_state_=-2;
        return result;
    }
    bool complete(bool wait){
        require(executing_,"No Vulkan submission pending");
        try{
            const VkResult status=wait?vkWaitForFences(device,1,&completion_,VK_TRUE,2000000000ull):
                vkGetFenceStatus(device,completion_);
            if(!wait && status==VK_NOT_READY)return false;
            vkcheck(status,"GPU copy completion");
            ++completed_submissions;executing_=false;clear_hint();
            return true;
        }catch(...){retire();clear_hint();throw;}
    }
    void drain_noexcept() noexcept {if(executing_)retire();clear_hint();}
    template<class Work> void execute(Work work){submit(work);complete(true);}
};
struct Image {
    Vk &vk;VkImage image{};VkDeviceMemory memory{};VkSubresourceLayout layout{};uint64_t mod{};
    explicit Image(Vk &v):vk(v){}
    Image(const Image&)=delete;Image& operator=(const Image&)=delete;
    ~Image(){if(image)vkDestroyImage(vk.device,image,nullptr);if(memory)vkFreeMemory(vk.device,memory,nullptr);}
    void create(uint32_t w,uint32_t h,uint64_t modifier,VkImageUsageFlags use,Fd *import=nullptr,const VkSubresourceLayout *plane=nullptr){
        mod=modifier;
        VkImageDrmFormatModifierListCreateInfoEXT list{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT};
        list.drmFormatModifierCount=1;list.pDrmFormatModifiers=&mod;
        VkImageDrmFormatModifierExplicitCreateInfoEXT explicit_mod{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT};
        VkSubresourceLayout explicit_layout{};
        if(import){require(plane,"Missing imported plane");explicit_layout.offset=plane->offset;explicit_layout.rowPitch=plane->rowPitch;
            explicit_mod.drmFormatModifier=mod;explicit_mod.drmFormatModifierPlaneCount=1;explicit_mod.pPlaneLayouts=&explicit_layout;}
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
            import?static_cast<void*>(&explicit_mod):static_cast<void*>(&list)};
        ext.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&ext};ci.imageType=VK_IMAGE_TYPE_2D;ci.format=VK_FORMAT_B8G8R8A8_UNORM;
        ci.extent={w,h,1};ci.mipLevels=1;ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.tiling=VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
        ci.usage=use;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;ci.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        vkcheck(vkCreateImage(vk.device,&ci,nullptr,&image),"Create modifier image");
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(vk.device,image,&req);
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};dedicated.image=image;
        VkExportMemoryAllocateInfo export_info{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,&dedicated};
        export_info.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkImportMemoryFdInfoKHR import_info{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,&dedicated};
        uint32_t bits=req.memoryTypeBits;
        if(import){
            VkMemoryFdPropertiesKHR props{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
            vkcheck(vk.fd_properties(vk.device,VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,import->value,&props),"DMA-BUF memory type");
            bits&=props.memoryTypeBits;import_info.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;import_info.fd=import->value;
        }
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,import?static_cast<void*>(&import_info):static_cast<void*>(&export_info)};
        ai.allocationSize=req.size;
        if(import){
            const auto bytes=lseek(import->value,0,SEEK_END);
            require(bytes>0&&uint64_t(bytes)>=req.size,"Imported allocation smaller than Vulkan requirements");
            ai.allocationSize=static_cast<VkDeviceSize>(bytes);
        }
        ai.memoryTypeIndex=vk.type(bits,0);
        vkcheck(vkAllocateMemory(vk.device,&ai,nullptr,&memory),"Allocate/import DMA-BUF");
        if(import)import->value=-1; // Vulkan owns successfully imported fd.
        vkcheck(vkBindImageMemory(vk.device,image,memory,0),"Bind external image");
        VkImageDrmFormatModifierPropertiesEXT actual{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT};
        vkcheck(vk.modifier_properties(vk.device,image,&actual),"Query actual modifier");require(actual.drmFormatModifier==mod,"Unexpected image modifier");
        VkImageSubresource sub{VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT,0,0};
        vkGetImageSubresourceLayout(vk.device,image,&sub,&layout);
    }
    void export_to(Fd &fd){
        VkMemoryGetFdInfoKHR info{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};info.memory=memory;info.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        vkcheck(vk.export_fd(vk.device,&info,&fd.value),"Export DMA-BUF fd");
    }
};
inline void barrier(VkCommandBuffer cmd,VkImage image,VkImageLayout before,VkImageLayout after,
             VkAccessFlags src,VkAccessFlags dst,uint32_t sf=VK_QUEUE_FAMILY_IGNORED,uint32_t df=VK_QUEUE_FAMILY_IGNORED){
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.oldLayout=before;b.newLayout=after;b.srcAccessMask=src;b.dstAccessMask=dst;
    b.srcQueueFamilyIndex=sf;b.dstQueueFamilyIndex=df;b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
}
inline std::vector<uint64_t> gl_modifiers(std::array<uint8_t,VK_UUID_SIZE>& uuid){
    Graphics graphics;
    auto read_uuid=reinterpret_cast<PFNGLGETUNSIGNEDBYTEI_VEXTPROC>(eglGetProcAddress("glGetUnsignedBytei_vEXT"));
    require(read_uuid,"GL device UUID query unavailable");
    GLint count=0;glGetIntegerv(GL_NUM_DEVICE_UUIDS_EXT,&count);
    require(count==1&&glGetError()==GL_NO_ERROR,"Ambiguous or unavailable GL device UUID");
    read_uuid(GL_DEVICE_UUID_EXT,0,uuid.data());require(glGetError()==GL_NO_ERROR,"Read GL UUID");
    uint64_t *mods=nullptr;size_t n=0;
    require(gs_query_dmabuf_modifiers_for_format(DRM_FORMAT_XRGB8888,&mods,&n)&&n&&n<=256,"No OBS modifier list");
    std::vector<uint64_t> result(mods,mods+n);bfree(mods);return result;
}
// Keep the exported fd and the GL import tied to this exact allocation.
// Destruction happens outside the graphics lock, after the consumer fence.
class OutputImage final : public Image {
    Fd exported_;
    gs_texture_t *texture_=nullptr;
    uint32_t w_,h_;
public:
    OutputImage(Vk &vk,uint32_t w,uint32_t h):Image(vk),w_(w),h_(h){}
    ~OutputImage(){
        if(texture_){Graphics graphics;gs_texture_destroy(texture_);}
    }
    void prepare_export(){
        require(exported_.value<0,"Duplicate output export");
        require(layout.offset<=UINT32_MAX&&layout.rowPitch<=UINT32_MAX,"Converted plane overflow");
        export_to(exported_);
        require(exported_.value>=0,"Invalid output descriptor");
    }
    // Caller holds the OBS graphics lock and a live output lease.
    gs_texture_t *texture(){
        if(!texture_){
            int fds[]={exported_.value};
            uint32_t offsets[]={uint32_t(layout.offset)},strides[]={uint32_t(layout.rowPitch)};
            texture_=gs_texture_create_from_dmabuf(w_,h_,DRM_FORMAT_XRGB8888,GS_BGRX,1,fds,strides,offsets,&mod);
        }
        return texture_;
    }
    bool imported() const noexcept{return texture_!=nullptr;}
    int exported_fd() const noexcept{return exported_.value;}
};
// One reusable output slot: the receiver deliberately permits only one
// outstanding GL copy. A larger ring is unnecessary until that changes.
// The caller must release the lease only after the foreign reader completes.
struct OutputLeaseReturn {
    bool *busy=nullptr;
    void operator()(OutputImage *) const noexcept { *busy=false; }
};
using OutputLease=std::unique_ptr<OutputImage,OutputLeaseReturn>;
// Split submission/collection, with a synchronous wrapper for existing callers.
class LinearConverter {
    Vk vk_;
    uint64_t output_=UINT64_MAX;
    std::unique_ptr<OutputImage> output_image_;
    std::unique_ptr<Image> input_;
    uint32_t output_w_=0,output_h_=0;
    bool busy_=false,initialized_=false,poisoned_=false;
    uint64_t allocations_=0,retired_imports_=0;
public:
    uint64_t command_allocations() const noexcept {return vk_.command_allocations;}
    uint64_t fence_allocations() const noexcept {return vk_.fence_allocations;}
    uint64_t completed_submissions() const noexcept {return vk_.completed_submissions;}
    uint64_t output_allocations() const noexcept {return allocations_;}
    uint64_t output_imports() const noexcept {return retired_imports_+(output_image_&&output_image_->imported());}
    ~LinearConverter(){vk_.drain_noexcept();input_.reset();}
    bool in_flight() const noexcept{return bool(input_);}
    void disable_completion_hints() noexcept{vk_.disable_completion_hints();}
    int take_completion_hint() noexcept{return vk_.take_completion_hint();}
    void init(bool request_hints=false){
        std::array<uint8_t,VK_UUID_SIZE> uuid{};
        auto mods=gl_modifiers(uuid);
        vk_.init(uuid,request_hints);
        VkDrmFormatModifierPropertiesListEXT list{VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
        VkFormatProperties2 fp{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,&list};
        vkGetPhysicalDeviceFormatProperties2(vk_.physical,VK_FORMAT_B8G8R8A8_UNORM,&fp);
        std::vector<VkDrmFormatModifierPropertiesEXT> formats(list.drmFormatModifierCount);
        list.pDrmFormatModifierProperties=formats.data();
        vkGetPhysicalDeviceFormatProperties2(vk_.physical,VK_FORMAT_B8G8R8A8_UNORM,&fp);
        // Prefer the smallest advertised non-linear modifier. The physical
        // fixture qualified the NVIDIA GOB-height-one layout at both sizes.
        for(const auto &f:formats)
            if(f.drmFormatModifierPlaneCount==1&&f.drmFormatModifier&&f.drmFormatModifier<output_&&
               std::find(mods.begin(),mods.end(),f.drmFormatModifier)!=mods.end()&&
               vk_.supported(f.drmFormatModifier,VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT,1280,720))
                output_=f.drmFormatModifier;
        require(output_!=UINT64_MAX,"No shared Vulkan/OBS export modifier");
    }
    // Caller must retain the producer buffer until complete() succeeds or
    // a failed completion has drained the device. No GL lease before then.
    void begin(int fd,uint32_t w,uint32_t h,uint32_t offset,uint32_t stride){
        ProducerFence fence(fd);fence.wait(fd);
        begin_ready(fd,w,h,offset,stride,fence);
    }
    void begin_ready(int fd,uint32_t w,uint32_t h,uint32_t offset,uint32_t stride,
                     const ProducerFence &fence){
        require(!busy_,"Vulkan output still leased");
        require(!input_,"Vulkan conversion already pending");
        require(!poisoned_,"Vulkan output retired after failed submission");
        require(fd>=0&&w&&h&&w<=7680&&h<=4320&&uint64_t(stride)>=uint64_t(w)*4,"Invalid linear input plane");
        const bool new_geometry=!output_image_ || output_w_!=w || output_h_!=h;
        if(new_geometry)
            require(vk_.supported(0,VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT,w,h)&&
                    vk_.supported(output_,VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT,w,h),
                    "Unsupported Vulkan transfer geometry");
        // Even a premature notification cannot authorize a GPU read.
        require(fence.ready(fd),"DMA-BUF producer fence not ready");
        Fd owned;owned.value=fcntl(fd,F_DUPFD_CLOEXEC,0);require(owned.value>=0,"Duplicate DMA-BUF");
        const auto size=lseek(owned.value,0,SEEK_END);
        require(size>0&&uint64_t(offset)+uint64_t(stride)*(h-1)+uint64_t(w)*4<=uint64_t(size),
                "DMA-BUF plane exceeds allocation");
        VkSubresourceLayout plane{};plane.offset=offset;plane.rowPitch=stride;
        auto input=std::make_unique<Image>(vk_);input->create(w,h,0,VK_IMAGE_USAGE_TRANSFER_SRC_BIT,&owned,&plane);
        if(new_geometry){
            auto next=std::make_unique<OutputImage>(vk_,w,h);
            next->create(w,h,output_,VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            next->prepare_export();
            if(output_image_&&output_image_->imported())++retired_imports_;
            output_image_=std::move(next);output_w_=w;output_h_=h;
            initialized_=false;++allocations_;
        }
        auto *output=output_image_.get();
        // No overlapping foreign reader: the previous lease was returned
        // only after GL completion. Acquire foreign ownership on reuse.
        // An unsuccessful submit retires this slot rather than guessing layout.
        poisoned_=true;
        vk_.submit([&](VkCommandBuffer cmd){
            barrier(cmd,input->image,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,VK_ACCESS_TRANSFER_READ_BIT,VK_QUEUE_FAMILY_FOREIGN_EXT,vk_.family);
            if(initialized_)
                barrier(cmd,output->image,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_QUEUE_FAMILY_FOREIGN_EXT,vk_.family);
            else
                barrier(cmd,output->image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT);
            VkImageCopy copy{};copy.srcSubresource=copy.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.extent={w,h,1};
            vkCmdCopyImage(cmd,input->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            barrier(cmd,input->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_READ_BIT,0,vk_.family,VK_QUEUE_FAMILY_FOREIGN_EXT);
            barrier(cmd,output->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,0,vk_.family,VK_QUEUE_FAMILY_FOREIGN_EXT);
        });
        input_=std::move(input);
    }
    OutputLease complete(bool wait){
        if(!input_)return {};
        try{
            if(!vk_.complete(wait))return {};
        }catch(...){input_.reset();throw;}
        input_.reset();
        initialized_=true;poisoned_=false;busy_=true;
        return OutputLease(output_image_.get(),OutputLeaseReturn{&busy_});
    }
    OutputLease convert(int fd,uint32_t w,uint32_t h,uint32_t offset,uint32_t stride){
        begin(fd,w,h,offset,stride);
        return complete(true);
    }
};
}
