#ifndef NV2A_VK_DEVICE_H
#define NV2A_VK_DEVICE_H
#include <vulkan/vulkan.h>

/* Surface-independent Vulkan core. The future NV2A implementation owns one
 * of these; SDL/Wayland/X11/NVK surface factories stay outside it. */
typedef struct {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue graphics;
    uint32_t graphics_family;
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceMemoryProperties memory;
} Nv2aVkDevice;

VkResult nv2a_vk_device_init(Nv2aVkDevice *d);
void nv2a_vk_device_destroy(Nv2aVkDevice *d);
uint32_t nv2a_vk_memory_type(const Nv2aVkDevice *d, uint32_t bits, VkMemoryPropertyFlags required);
VkResult nv2a_vk_transfer_probe(const Nv2aVkDevice *d);
#endif
