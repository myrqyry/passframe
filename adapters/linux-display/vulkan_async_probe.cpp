// Isolated GPU capability fixture. Not linked into the OBS module.
#include <vulkan/vulkan.h>
#include <linux/sync_file.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>
static void require(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
static void check(VkResult r,const char *why){if(r!=VK_SUCCESS)throw std::runtime_error(std::string(why)+": "+std::to_string(r));}
struct Fd{int fd=-1;~Fd(){if(fd>=0)close(fd);}};
struct Fixture{
    VkInstance instance{};VkDevice device{};VkCommandPool pool{};VkFence fence{};VkSemaphore semaphore{};
    VkBuffer buffer{};VkDeviceMemory memory{};
    ~Fixture(){
        if(device){
            vkDeviceWaitIdle(device);
            if(fence)vkDestroyFence(device,fence,nullptr);
            if(semaphore)vkDestroySemaphore(device,semaphore,nullptr);
            if(pool)vkDestroyCommandPool(device,pool,nullptr);
            if(buffer)vkDestroyBuffer(device,buffer,nullptr);
            if(memory)vkFreeMemory(device,memory,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }
};
static void run(const std::string &uuid){
    Fixture f;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;
    check(vkCreateInstance(&ci,nullptr,&f.instance),"Create instance");
    uint32_t n=0;check(vkEnumeratePhysicalDevices(f.instance,&n,nullptr),"Count GPUs");
    std::vector<VkPhysicalDevice> devices(n);check(vkEnumeratePhysicalDevices(f.instance,&n,devices.data()),"List GPUs");
    VkPhysicalDevice gpu{};
    for(auto p:devices){
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&id};
        vkGetPhysicalDeviceProperties2(p,&properties);
        char hex[2*VK_UUID_SIZE+1]{};
        for(unsigned i=0;i<VK_UUID_SIZE;++i)std::snprintf(hex+2*i,3,"%02x",id.deviceUUID[i]);
        if(uuid==hex){require(!gpu,"Ambiguous device UUID");gpu=p;std::printf("GPU %s UUID %s\n",properties.properties.deviceName,hex);}
    }
    require(gpu,"Requested GPU absent");
    uint32_t ext_count=0;check(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&ext_count,nullptr),"Count extensions");
    std::vector<VkExtensionProperties> exts(ext_count);check(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&ext_count,exts.data()),"Read extensions");
    const char *ext=VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
    require(std::any_of(exts.begin(),exts.end(),[&](auto &e){return !std::strcmp(e.extensionName,ext);}),"No external semaphore fd extension");
    VkPhysicalDeviceExternalSemaphoreInfo esi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
    esi.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
    VkExternalSemaphoreProperties esp{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
    vkGetPhysicalDeviceExternalSemaphoreProperties(gpu,&esi,&esp);
    std::printf("SYNC_FD features=0x%x compatible=0x%x\n",esp.externalSemaphoreFeatures,esp.compatibleHandleTypes);
    require((esp.externalSemaphoreFeatures&VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT)&&(esp.compatibleHandleTypes&esi.handleType),"SYNC_FD export unsupported");
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
    auto it=std::find_if(families.begin(),families.end(),[](auto &q){return q.queueCount&&(q.queueFlags&VK_QUEUE_GRAPHICS_BIT);});
    require(it!=families.end(),"No graphics queue");uint32_t family=uint32_t(it-families.begin());
    float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.enabledExtensionCount=1;di.ppEnabledExtensionNames=&ext;
    check(vkCreateDevice(gpu,&di,nullptr,&f.device),"Create device");VkQueue queue{};vkGetDeviceQueue(f.device,family,0,&queue);
    auto export_fd=reinterpret_cast<PFN_vkGetSemaphoreFdKHR>(vkGetDeviceProcAddr(f.device,"vkGetSemaphoreFdKHR"));require(export_fd,"Missing semaphore export");
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pi.queueFamilyIndex=family;pi.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    check(vkCreateCommandPool(f.device,&pi,nullptr,&f.pool),"Create pool");
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=f.pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
    VkCommandBuffer cmd{};check(vkAllocateCommandBuffers(f.device,&ai,&cmd),"Allocate command");
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};check(vkCreateFence(f.device,&fc,nullptr,&f.fence),"Create fence");
    VkExportSemaphoreCreateInfo export_info{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};export_info.handleTypes=esi.handleType;
    VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&export_info};check(vkCreateSemaphore(f.device,&sc,nullptr,&f.semaphore),"Create exportable semaphore");
    constexpr VkDeviceSize bytes=4*1024*1024;
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=bytes;bc.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;bc.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(f.device,&bc,nullptr,&f.buffer),"Create buffer");
    VkMemoryRequirements req{};vkGetBufferMemoryRequirements(f.device,f.buffer,&req);
    VkPhysicalDeviceMemoryProperties mp{};vkGetPhysicalDeviceMemoryProperties(gpu,&mp);
    uint32_t type=UINT32_MAX;const auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for(unsigned i=0;i<mp.memoryTypeCount;++i)if((req.memoryTypeBits&(1u<<i))&&(mp.memoryTypes[i].propertyFlags&flags)==flags){type=i;break;}
    require(type!=UINT32_MAX,"No coherent host readback memory");
    VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ma.allocationSize=req.size;ma.memoryTypeIndex=type;
    check(vkAllocateMemory(f.device,&ma,nullptr,&f.memory),"Allocate memory");check(vkBindBufferMemory(f.device,f.buffer,f.memory,0),"Bind memory");
    unsigned descriptors=0,already=0,pending=0;
    for(unsigned i=1;i<=8;++i){
        if(i>1){check(vkResetCommandPool(f.device,f.pool,0),"Reset pool");check(vkResetFences(f.device,1,&f.fence),"Reset fence");}
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd,&begin),"Begin");
        const uint32_t pattern=0x13579bdfu*i;vkCmdFillBuffer(cmd,f.buffer,0,bytes,pattern);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(cmd),"End");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&f.semaphore;
        check(vkQueueSubmit(queue,1,&submit,f.fence),"Submit");
        auto status=vkGetFenceStatus(f.device,f.fence);require(status==VK_SUCCESS||status==VK_NOT_READY,"Fence status failed");pending+=status==VK_NOT_READY;
        // SYNC_FD export consumes the binary semaphore payload, not the separate completion fence.
        VkSemaphoreGetFdInfoKHR info{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};info.semaphore=f.semaphore;info.handleType=esi.handleType;
        Fd event;check(export_fd(f.device,&info,&event.fd),"Export sync_file");
        if(event.fd>=0){
            ++descriptors;pollfd p{event.fd,POLLIN,0};
            require(poll(&p,1,1000)==1&&(p.revents&POLLIN)&&!(p.revents&(POLLERR|POLLNVAL)),"Sync-file readiness failed");
            sync_file_info file{};require(ioctl(event.fd,SYNC_IOC_FILE_INFO,&file)==0&&file.status==1,"Sync-file status failed");
        }else{require(event.fd==-1,"Invalid signaled descriptor");++already;}
        // The native notification is only a hint: retain and verify the independent fence before touching GPU resources.
        check(vkWaitForFences(f.device,1,&f.fence,VK_TRUE,1000000000ull),"Independent fence completion");
        void *mapped=nullptr;check(vkMapMemory(f.device,f.memory,0,bytes,0,&mapped),"Map readback");
        auto *words=static_cast<const uint32_t*>(mapped);
        const bool exact=std::all_of(words,words+bytes/4,[&](uint32_t v){return v==pattern;});
        vkUnmapMemory(f.device,f.memory);require(exact,"GPU output pattern mismatch");
        std::printf("ASYNC_GPU_COPY %u exact=1\n",i);
    }
    require(descriptors>0,"No real sync_file descriptor exercised");
    std::printf("ASYNC_GPU_PASS copies=8 real_fds=%u signaled_sentinel=%u pending_at_submit=%u\n",descriptors,already,pending);
}
int main(int argc,char **argv){
    try{require(argc==2,"Provide exact 32-character device UUID without hyphens");run(argv[1]);return 0;}
    catch(const std::exception &e){std::fprintf(stderr,"ASYNC_GPU_FAIL %s\n",e.what());return 1;}
}
