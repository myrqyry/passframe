#include <vulkan/vulkan.h>
#include <stdio.h>
int main(void) {
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="AppBridge i386 probe",.apiVersion=VK_API_VERSION_1_1};
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    VkInstance instance;
    VkResult r=vkCreateInstance(&ci,NULL,&instance);
    if(r!=VK_SUCCESS){fprintf(stderr,"vkCreateInstance: %d\n",r);return 1;}
    uint32_t n=0;r=vkEnumeratePhysicalDevices(instance,&n,NULL);
    printf("Vulkan instance created; %u physical devices, result=%d\n",n,r);
    vkDestroyInstance(instance,NULL);
    return r!=VK_SUCCESS||n==0;
}
