/*
 * <wtl> project: xegfx | author: watchthelight </wtl>
 * A Vulkan driver that breaks at one call, for check_vk_tools.sh: VK_FAIL names the call that fails, or is "types" for a
 * device without a usable memory type. Every function the tools use and this file does not define aborts
 * (the script writes those), so a tool that goes on after the failure is noticed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static int fails(const char *what) { const char *e = getenv("VK_FAIL"); return e && !strcmp(e, what); }
static char mem[1 << 16];
#define H(t) ((t)(uintptr_t)0x1000)

VkResult vkCreateInstance(const VkInstanceCreateInfo *c, const VkAllocationCallbacks *a, VkInstance *i) { *i = H(VkInstance); return VK_SUCCESS; }
VkResult vkEnumeratePhysicalDevices(VkInstance i, uint32_t *n, VkPhysicalDevice *p) { *n = 1; if (p) p[0] = H(VkPhysicalDevice); return VK_SUCCESS; }
void vkGetPhysicalDeviceProperties(VkPhysicalDevice p, VkPhysicalDeviceProperties *o) { memset(o, 0, sizeof *o); }
void vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice p, VkPhysicalDeviceMemoryProperties *o)
{
    memset(o, 0, sizeof *o);
    o->memoryTypeCount = 1;
    o->memoryTypes[0].propertyFlags = fails("types") ? 0 : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
}
VkResult vkCreateDevice(VkPhysicalDevice p, const VkDeviceCreateInfo *c, const VkAllocationCallbacks *a, VkDevice *d) { *d = H(VkDevice); return VK_SUCCESS; }
void vkGetDeviceQueue(VkDevice d, uint32_t f, uint32_t i, VkQueue *q) { *q = H(VkQueue); }
VkResult vkCreateBuffer(VkDevice d, const VkBufferCreateInfo *c, const VkAllocationCallbacks *a, VkBuffer *b) { *b = H(VkBuffer); return VK_SUCCESS; }
VkResult vkCreateImage(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *i) { *i = H(VkImage); return VK_SUCCESS; }
void vkGetBufferMemoryRequirements(VkDevice d, VkBuffer b, VkMemoryRequirements *r) { r->size = sizeof mem; r->alignment = 1; r->memoryTypeBits = 1; }
void vkGetImageMemoryRequirements(VkDevice d, VkImage b, VkMemoryRequirements *r) { r->size = sizeof mem; r->alignment = 1; r->memoryTypeBits = 1; }
VkResult vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *a, VkDeviceMemory *m)
{
    if (i->memoryTypeIndex != 0) { fprintf(stderr, "memory type %u does not exist\n", i->memoryTypeIndex); abort(); }
    if (fails("vkAllocateMemory")) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *m = H(VkDeviceMemory);
    return VK_SUCCESS;
}
VkResult vkBindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o) { return VK_SUCCESS; }
VkResult vkBindImageMemory(VkDevice d, VkImage b, VkDeviceMemory m, VkDeviceSize o) { return VK_SUCCESS; }
VkResult vkCreateImageView(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *v) { *v = H(VkImageView); return VK_SUCCESS; }
VkResult vkCreateRenderPass(VkDevice d, const VkRenderPassCreateInfo *c, const VkAllocationCallbacks *a, VkRenderPass *v) { *v = H(VkRenderPass); return VK_SUCCESS; }
VkResult vkCreateFramebuffer(VkDevice d, const VkFramebufferCreateInfo *c, const VkAllocationCallbacks *a, VkFramebuffer *v) { *v = H(VkFramebuffer); return VK_SUCCESS; }
VkResult vkMapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize o, VkDeviceSize s, VkMemoryMapFlags f, void **p) { *p = mem; return VK_SUCCESS; }
VkResult vkCreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo *c, const VkAllocationCallbacks *a, VkShaderModule *s) { return VK_ERROR_OUT_OF_HOST_MEMORY; }
void vkDestroyShaderModule(VkDevice d, VkShaderModule s, const VkAllocationCallbacks *a)
{
    if (s != VK_NULL_HANDLE) { fprintf(stderr, "a shader module that was never made is destroyed\n"); abort(); }
}
void vkDestroyDevice(VkDevice d, const VkAllocationCallbacks *a) {}
void vkDestroyInstance(VkInstance i, const VkAllocationCallbacks *a) {}
