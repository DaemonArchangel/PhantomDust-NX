#include "nv2a_vk_device.h"
#include <stdlib.h>
#include <string.h>

/* Optional extensions are used only when advertised, including portability
 * enumeration/subset for MoltenVK. No window-system extension is required. */
static int has_extension(VkPhysicalDevice p, const char *name)
{
    uint32_t n = 0;
    VkResult r = p ? vkEnumerateDeviceExtensionProperties(p, NULL, &n, NULL)
                   : vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
    if (r != VK_SUCCESS || !n) return 0;
    VkExtensionProperties *ext = calloc(n, sizeof *ext);
    if (!ext) return 0;
    r = p ? vkEnumerateDeviceExtensionProperties(p, NULL, &n, ext)
          : vkEnumerateInstanceExtensionProperties(NULL, &n, ext);
    int found = 0;
    if (r == VK_SUCCESS || r == VK_INCOMPLETE)
        for (uint32_t i = 0; i < n; ++i) if (!strcmp(ext[i].extensionName, name)) found = 1;
    free(ext);
    return found;
}
static int graphics_family(VkPhysicalDevice p, uint32_t *family)
{
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(p, &n, NULL);
    VkQueueFamilyProperties *q = calloc(n, sizeof *q);
    if (!q) return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(p, &n, q);
    int ok = 0;
    for (uint32_t i = 0; i < n; ++i)
        if (q[i].queueCount && (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            *family = i; ok = 1; break;
        }
    free(q);
    return ok;
}
VkResult nv2a_vk_device_init(Nv2aVkDevice *d)
{
    memset(d, 0, sizeof *d);
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "NV2A Vulkan", .apiVersion = VK_API_VERSION_1_0,
    };
    const char *port_enum = "VK_KHR_portability_enumeration";
    VkInstanceCreateInfo instance = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
#ifdef VK_KHR_portability_enumeration
    if (has_extension(VK_NULL_HANDLE, port_enum)) {
        instance.enabledExtensionCount = 1;
        instance.ppEnabledExtensionNames = &port_enum;
        instance.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
#else
    (void)port_enum;
#endif
    VkResult r = vkCreateInstance(&instance, NULL, &d->instance);
    if (r != VK_SUCCESS) return r;
    uint32_t n = 0;
    r = vkEnumeratePhysicalDevices(d->instance, &n, NULL);
    if (r != VK_SUCCESS || !n) { if (r == VK_SUCCESS) r = VK_ERROR_INITIALIZATION_FAILED; goto fail; }
    VkPhysicalDevice *list = calloc(n, sizeof *list);
    if (!list) { r = VK_ERROR_OUT_OF_HOST_MEMORY; goto fail; }
    r = vkEnumeratePhysicalDevices(d->instance, &n, list);
    int best = -1;
    if (r == VK_SUCCESS || r == VK_INCOMPLETE) for (uint32_t i=0; i<n; ++i) {
        uint32_t family;
        if (!graphics_family(list[i], &family)) continue;
        VkPhysicalDeviceProperties prop;
        vkGetPhysicalDeviceProperties(list[i], &prop);
        int score = prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 :
                    prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (score > best) {
            d->physical = list[i]; d->graphics_family = family;
            d->properties = prop; best = score;
        }
    }
    free(list);
    if (!d->physical) { r = VK_ERROR_INITIALIZATION_FAILED; goto fail; }
    vkGetPhysicalDeviceMemoryProperties(d->physical, &d->memory);
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = d->graphics_family, .queueCount = 1, .pQueuePriorities = &priority,
    };
    VkDeviceCreateInfo device = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue };
    const char *subset = "VK_KHR_portability_subset";
    if (has_extension(d->physical, subset)) {
        device.enabledExtensionCount = 1;
        device.ppEnabledExtensionNames = &subset;
    }
    r = vkCreateDevice(d->physical, &device, NULL, &d->device);
    if (r != VK_SUCCESS) goto fail;
    vkGetDeviceQueue(d->device, d->graphics_family, 0, &d->graphics);
    return VK_SUCCESS;
fail:
    nv2a_vk_device_destroy(d);
    return r;
}
void nv2a_vk_device_destroy(Nv2aVkDevice *d)
{
    if (d->device) { vkDeviceWaitIdle(d->device); vkDestroyDevice(d->device, NULL); }
    if (d->instance) vkDestroyInstance(d->instance, NULL);
    memset(d, 0, sizeof *d);
}
uint32_t nv2a_vk_memory_type(const Nv2aVkDevice *d, uint32_t bits, VkMemoryPropertyFlags required)
{
    for (uint32_t i=0; i<d->memory.memoryTypeCount; ++i)
        if ((bits & (1u<<i)) && (d->memory.memoryTypes[i].propertyFlags & required) == required) return i;
    return UINT32_MAX;
}

/* Validate queue submission, image barriers and transfer to a host-visible
 * staging allocation. A known color is checked byte-for-byte on readback. */
VkResult nv2a_vk_transfer_probe(const Nv2aVkDevice *d)
{
    const uint32_t side = 16, bytes = 16*16*4;
    VkImage image = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory imem = VK_NULL_HANDLE, bmem = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd;
    VkFence fence = VK_NULL_HANDLE;
    VkResult r;
#define TRY(call) do { r = (call); if (r != VK_SUCCESS) goto end; } while (0)
    VkImageCreateInfo ic = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {side,side,1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    TRY(vkCreateImage(d->device, &ic, NULL, &image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(d->device, image, &req);
    uint32_t type = nv2a_vk_memory_type(d, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) type = nv2a_vk_memory_type(d, req.memoryTypeBits, 0);
    if (type == UINT32_MAX) { r=VK_ERROR_FEATURE_NOT_PRESENT; goto end; }
    VkMemoryAllocateInfo ma = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = type };
    TRY(vkAllocateMemory(d->device, &ma, NULL, &imem));
    TRY(vkBindImageMemory(d->device, image, imem, 0));
    VkBufferCreateInfo bc = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    TRY(vkCreateBuffer(d->device, &bc, NULL, &buffer));
    vkGetBufferMemoryRequirements(d->device, buffer, &req);
    type = nv2a_vk_memory_type(d, req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type == UINT32_MAX) { r=VK_ERROR_FEATURE_NOT_PRESENT; goto end; }
    ma.allocationSize = req.size; ma.memoryTypeIndex = type;
    TRY(vkAllocateMemory(d->device, &ma, NULL, &bmem));
    TRY(vkBindBufferMemory(d->device, buffer, bmem, 0));
    VkCommandPoolCreateInfo pc = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = d->graphics_family };
    TRY(vkCreateCommandPool(d->device, &pc, NULL, &pool));
    VkCommandBufferAllocateInfo ca = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    TRY(vkAllocateCommandBuffers(d->device, &ca, &cmd));
    VkCommandBufferBeginInfo cb = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    TRY(vkBeginCommandBuffer(cmd, &cb));
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageMemoryBarrier bar = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = range };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
        0,NULL,0,NULL,1,&bar);
    VkClearColorValue color = { .float32 = {1, 0, 1, 1} };
    vkCmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
        0,NULL,0,NULL,1,&bar);
    VkBufferImageCopy region = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT,0,0,1 },
        .imageExtent = {side,side,1} };
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
    VkBufferMemoryBarrier host = { .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = buffer, .size = VK_WHOLE_SIZE };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,0,NULL,1,&host,0,NULL);
    TRY(vkEndCommandBuffer(cmd));
    VkFenceCreateInfo fc = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    TRY(vkCreateFence(d->device, &fc, NULL, &fence));
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
    TRY(vkQueueSubmit(d->graphics, 1, &si, fence));
    TRY(vkWaitForFences(d->device, 1, &fence, VK_TRUE, 5000000000ULL));
    void *map;
    TRY(vkMapMemory(d->device, bmem, 0, bytes, 0, &map));
    const uint8_t *p=map;
    for (uint32_t i=0; i<bytes; i+=4)
        if (p[i]!=255 || p[i+1]!=0 || p[i+2]!=255 || p[i+3]!=255) { r=VK_ERROR_UNKNOWN; break; }
    vkUnmapMemory(d->device, bmem);
end:
    if (fence) { vkDeviceWaitIdle(d->device); vkDestroyFence(d->device, fence, NULL); }
    if (pool) vkDestroyCommandPool(d->device, pool, NULL);
    if (buffer) vkDestroyBuffer(d->device, buffer, NULL);
    if (image) vkDestroyImage(d->device, image, NULL);
    if (bmem) vkFreeMemory(d->device, bmem, NULL);
    if (imem) vkFreeMemory(d->device, imem, NULL);
    return r;
#undef TRY
}
