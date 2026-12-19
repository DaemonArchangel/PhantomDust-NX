#include "nv2a_vk_device.h"
#include <stdio.h>
int main(void)
{
    Nv2aVkDevice d;
    VkResult r = nv2a_vk_device_init(&d);
    if (r != VK_SUCCESS) { fprintf(stderr, "Vulkan device init failed: %d\n", r); return 1; }
    printf("Vulkan device: %s, queue family %u, version %u.%u.%u\n", d.properties.deviceName,
        d.graphics_family, VK_VERSION_MAJOR(d.properties.apiVersion),
        VK_VERSION_MINOR(d.properties.apiVersion), VK_VERSION_PATCH(d.properties.apiVersion));
    r = nv2a_vk_transfer_probe(&d);
    nv2a_vk_device_destroy(&d);
    if (r != VK_SUCCESS) { fprintf(stderr, "Vulkan image readback failed: %d\n", r); return 2; }
    puts("Vulkan: image allocation, clear, barriers, queue, fence and readback PASS");
    return 0;
}
