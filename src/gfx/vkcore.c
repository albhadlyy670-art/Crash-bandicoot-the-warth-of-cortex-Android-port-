#include "gfx/vkcore.h"

#include <stdarg.h>

#define NO_SDL_VULKAN_TYPEDEFS /* the real Vulkan types come from vulkan.h */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

int nw_glsl_to_spirv(const char *source, int fragment, uint32_t **words, size_t *count, char *error, size_t error_size);
void nw_glsl_free(uint32_t *words);

NwVk nw_vk;

void nw_vk_log(const char *fmt, ...)
{
    char line[400];
    va_list args;
    va_start(args, fmt);
    SDL_vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    SDL_GetDefaultLogOutputFunction()(NULL, SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, line);
}

#define TRY(call)                                                                                                  \
    do {                                                                                                           \
        VkResult r_ = (call);                                                                                      \
        if (r_ != VK_SUCCESS) {                                                                                    \
            nw_vk_log("VK FAILED %s = %d (%s:%d)", #call, (int)r_, __FILE__, __LINE__);                            \
            return false;                                                                                          \
        }                                                                                                          \
    } while (0)

static void free_swapchain_views(void)
{
    for (uint32_t i = 0; i < 8; i++) {
        if (nw_vk.framebuffers[i]) {
            vkDestroyFramebuffer(nw_vk.device, nw_vk.framebuffers[i], NULL);
            nw_vk.framebuffers[i] = VK_NULL_HANDLE;
        }
        if (nw_vk.views[i]) {
            vkDestroyImageView(nw_vk.device, nw_vk.views[i], NULL);
            nw_vk.views[i] = VK_NULL_HANDLE;
        }
    }
}

static bool make_swapchain(void)
{
    VkSurfaceCapabilitiesKHR caps;
    TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(nw_vk.gpu, nw_vk.surface, &caps));
    uint32_t nfmt = 16;
    VkSurfaceFormatKHR fmts[16];
    VkResult got = vkGetPhysicalDeviceSurfaceFormatsKHR(nw_vk.gpu, nw_vk.surface, &nfmt, fmts);
    if ((got != VK_SUCCESS && got != VK_INCOMPLETE) || nfmt == 0) {
        nw_vk_log("VK FAILED no surface format");
        return false;
    }
    VkSurfaceFormatKHR chosen = fmts[0];
    for (uint32_t i = 0; i < nfmt; i++) {
        if (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM || fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) {
            chosen = fmts[i];
            break;
        }
    }
    vkDeviceWaitIdle(nw_vk.device);
    free_swapchain_views();
    VkSwapchainKHR old = nw_vk.swapchain;
    VkSwapchainCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = nw_vk.surface,
        .minImageCount = SDL_min(caps.minImageCount + 1, caps.maxImageCount ? caps.maxImageCount : 8u),
        .imageFormat = chosen.format,
        .imageColorSpace = chosen.colorSpace,
        .imageExtent = caps.currentExtent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
        .oldSwapchain = old,
    };
    TRY(vkCreateSwapchainKHR(nw_vk.device, &info, NULL, &nw_vk.swapchain));
    if (old) {
        vkDestroySwapchainKHR(nw_vk.device, old, NULL);
    }
    nw_vk.format = chosen.format;
    nw_vk.extent = caps.currentExtent;
    nw_vk.nimages = 8;
    TRY(vkGetSwapchainImagesKHR(nw_vk.device, nw_vk.swapchain, &nw_vk.nimages, nw_vk.images));

    if (!nw_vk.pass) {
        VkAttachmentDescription color = { .format = nw_vk.format, .samples = VK_SAMPLE_COUNT_1_BIT,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                          .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                          .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                          .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                          .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR };
        VkAttachmentReference ref = { .attachment = 0, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                                     .colorAttachmentCount = 1, .pColorAttachments = &ref };
        VkSubpassDependency dep = { .srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
                                    .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                    .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                    .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT };
        VkRenderPassCreateInfo rpi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
                                       .pAttachments = &color, .subpassCount = 1, .pSubpasses = &sub,
                                       .dependencyCount = 1, .pDependencies = &dep };
        TRY(vkCreateRenderPass(nw_vk.device, &rpi, NULL, &nw_vk.pass));
    }
    for (uint32_t i = 0; i < nw_vk.nimages; i++) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = nw_vk.images[i],
                                     .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = nw_vk.format,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        TRY(vkCreateImageView(nw_vk.device, &vi, NULL, &nw_vk.views[i]));
        VkFramebufferCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = nw_vk.pass,
                                       .attachmentCount = 1, .pAttachments = &nw_vk.views[i],
                                       .width = nw_vk.extent.width, .height = nw_vk.extent.height, .layers = 1 };
        TRY(vkCreateFramebuffer(nw_vk.device, &fi, NULL, &nw_vk.framebuffers[i]));
    }
    nw_vk_log("VK swapchain %ux%u, %u images", nw_vk.extent.width, nw_vk.extent.height, nw_vk.nimages);
    return true;
}

bool nw_vk_init(SDL_Window *window)
{
    if (!SDL_Vulkan_LoadLibrary(NULL)) {
        nw_vk_log("VK FAILED loading Vulkan: %s", SDL_GetError());
        return false;
    }
    Uint32 next = 0;
    const char *const *ext = SDL_Vulkan_GetInstanceExtensions(&next);
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "NuWorld",
                              .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                                 .enabledExtensionCount = next, .ppEnabledExtensionNames = ext };
    TRY(vkCreateInstance(&ici, NULL, &nw_vk.instance));
    if (!SDL_Vulkan_CreateSurface(window, nw_vk.instance, NULL, &nw_vk.surface)) {
        nw_vk_log("VK FAILED surface: %s", SDL_GetError());
        return false;
    }
    uint32_t ngpu = 1;
    VkResult listed = vkEnumeratePhysicalDevices(nw_vk.instance, &ngpu, &nw_vk.gpu);
    if ((listed != VK_SUCCESS && listed != VK_INCOMPLETE) || ngpu == 0) {
        nw_vk_log("VK FAILED no device");
        return false;
    }
    vkGetPhysicalDeviceProperties(nw_vk.gpu, &nw_vk.props);
    vkGetPhysicalDeviceMemoryProperties(nw_vk.gpu, &nw_vk.memory);
    nw_vk_log("VK device %s, Vulkan %u.%u", nw_vk.props.deviceName, VK_API_VERSION_MAJOR(nw_vk.props.apiVersion),
              VK_API_VERSION_MINOR(nw_vk.props.apiVersion));
    uint32_t nfam = 16;
    VkQueueFamilyProperties fams[16];
    vkGetPhysicalDeviceQueueFamilyProperties(nw_vk.gpu, &nfam, fams);
    nw_vk.family = UINT32_MAX;
    for (uint32_t i = 0; i < nfam && nw_vk.family == UINT32_MAX; i++) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(nw_vk.gpu, i, nw_vk.surface, &present);
        if ((fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
            nw_vk.family = i;
        }
    }
    if (nw_vk.family == UINT32_MAX) {
        nw_vk_log("VK FAILED no graphics queue");
        return false;
    }
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                    .queueFamilyIndex = nw_vk.family, .queueCount = 1, .pQueuePriorities = &priority };
    const char *dev_ext[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
                               .pQueueCreateInfos = &qci, .enabledExtensionCount = 1,
                               .ppEnabledExtensionNames = dev_ext };
    TRY(vkCreateDevice(nw_vk.gpu, &dci, NULL, &nw_vk.device));
    vkGetDeviceQueue(nw_vk.device, nw_vk.family, 0, &nw_vk.queue);
    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = nw_vk.family };
    TRY(vkCreateCommandPool(nw_vk.device, &pci, NULL, &nw_vk.pool));
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = nw_vk.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                        .commandBufferCount = 1 };
    TRY(vkAllocateCommandBuffers(nw_vk.device, &cai, &nw_vk.cmd));
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    TRY(vkCreateSemaphore(nw_vk.device, &sci, NULL, &nw_vk.acquired));
    TRY(vkCreateSemaphore(nw_vk.device, &sci, NULL, &nw_vk.finished));
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT };
    TRY(vkCreateFence(nw_vk.device, &fci, NULL, &nw_vk.fence));
    return make_swapchain();
}

void nw_vk_shutdown(void)
{
    if (nw_vk.device) {
        vkDeviceWaitIdle(nw_vk.device);
    }
    SDL_memset(&nw_vk, 0, sizeof(nw_vk));
}

bool nw_vk_begin(void)
{
    vkWaitForFences(nw_vk.device, 1, &nw_vk.fence, VK_TRUE, UINT64_MAX);
    VkResult got = vkAcquireNextImageKHR(nw_vk.device, nw_vk.swapchain, UINT64_MAX, nw_vk.acquired, VK_NULL_HANDLE,
                                         &nw_vk.image);
    if (got == VK_ERROR_OUT_OF_DATE_KHR || got == VK_SUBOPTIMAL_KHR) {
        make_swapchain();
        return false;
    }
    if (got != VK_SUCCESS) {
        nw_vk_log("VK FAILED acquire = %d", (int)got);
        return false;
    }
    vkResetFences(nw_vk.device, 1, &nw_vk.fence);
    vkResetCommandBuffer(nw_vk.cmd, 0);
    VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(nw_vk.cmd, &begin);
    return true;
}

void nw_vk_end(void)
{
    vkEndCommandBuffer(nw_vk.cmd);
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1,
                            .pWaitSemaphores = &nw_vk.acquired, .pWaitDstStageMask = &wait_stage,
                            .commandBufferCount = 1, .pCommandBuffers = &nw_vk.cmd, .signalSemaphoreCount = 1,
                            .pSignalSemaphores = &nw_vk.finished };
    vkQueueSubmit(nw_vk.queue, 1, &submit, nw_vk.fence);
    VkPresentInfoKHR present = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                                 .pWaitSemaphores = &nw_vk.finished, .swapchainCount = 1,
                                 .pSwapchains = &nw_vk.swapchain, .pImageIndices = &nw_vk.image };
    if (vkQueuePresentKHR(nw_vk.queue, &present) == VK_ERROR_OUT_OF_DATE_KHR) {
        make_swapchain();
    }
}

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < nw_vk.memory.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (nw_vk.memory.memoryTypes[i].propertyFlags & want) == want) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool nw_vk_buffer(NwVkBuffer *b, VkDeviceSize size, VkBufferUsageFlags usage, bool host_visible)
{
    SDL_memset(b, 0, sizeof(*b));
    b->size = size;
    VkBufferCreateInfo info = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage,
                                .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    TRY(vkCreateBuffer(nw_vk.device, &info, NULL, &b->buffer));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(nw_vk.device, b->buffer, &need);
    VkMemoryPropertyFlags want = host_visible ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
                                              : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    uint32_t type = memory_type(need.memoryTypeBits, want);
    if (type == UINT32_MAX) {
        nw_vk_log("VK FAILED no memory type for a buffer");
        return false;
    }
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size,
                                   .memoryTypeIndex = type };
    TRY(vkAllocateMemory(nw_vk.device, &alloc, NULL, &b->memory));
    TRY(vkBindBufferMemory(nw_vk.device, b->buffer, b->memory, 0));
    if (host_visible) {
        TRY(vkMapMemory(nw_vk.device, b->memory, 0, VK_WHOLE_SIZE, 0, &b->map));
    }
    return true;
}

void nw_vk_buffer_free(NwVkBuffer *b)
{
    if (b->buffer) {
        vkDestroyBuffer(nw_vk.device, b->buffer, NULL);
        vkFreeMemory(nw_vk.device, b->memory, NULL);
    }
    SDL_memset(b, 0, sizeof(*b));
}

bool nw_vk_image(NwVkImage *i, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
    SDL_memset(i, 0, sizeof(*i));
    i->width = w;
    i->height = h;
    i->format = format;
    VkImageCreateInfo info = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                               .format = format, .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1,
                               .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                               .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    TRY(vkCreateImage(nw_vk.device, &info, NULL, &i->image));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(nw_vk.device, i->image, &need);
    uint32_t type = memory_type(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) {
        nw_vk_log("VK FAILED no memory type for an image");
        return false;
    }
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size,
                                   .memoryTypeIndex = type };
    TRY(vkAllocateMemory(nw_vk.device, &alloc, NULL, &i->memory));
    TRY(vkBindImageMemory(nw_vk.device, i->image, i->memory, 0));
    VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i->image,
                                 .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
                                 .subresourceRange = { aspect, 0, 1, 0, 1 } };
    TRY(vkCreateImageView(nw_vk.device, &vi, NULL, &i->view));
    return true;
}

void nw_vk_image_free(NwVkImage *i)
{
    if (i->image) {
        vkDestroyImageView(nw_vk.device, i->view, NULL);
        vkDestroyImage(nw_vk.device, i->image, NULL);
        vkFreeMemory(nw_vk.device, i->memory, NULL);
    }
    SDL_memset(i, 0, sizeof(*i));
}

bool nw_vk_once(void (*fn)(VkCommandBuffer cmd, void *user), void *user)
{
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = nw_vk.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                        .commandBufferCount = 1 };
    TRY(vkAllocateCommandBuffers(nw_vk.device, &cai, &cmd));
    VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                       .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    vkBeginCommandBuffer(cmd, &begin);
    fn(cmd, user);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
    VkResult sent = vkQueueSubmit(nw_vk.queue, 1, &submit, VK_NULL_HANDLE);
    if (sent == VK_SUCCESS) {
        vkQueueWaitIdle(nw_vk.queue);
    }
    vkFreeCommandBuffers(nw_vk.device, nw_vk.pool, 1, &cmd);
    return sent == VK_SUCCESS;
}

VkShaderModule nw_vk_shader(const char *glsl, bool fragment, const char *name)
{
    uint32_t *words = NULL;
    size_t count = 0;
    char error[800] = "";
    if (nw_glsl_to_spirv(glsl, fragment, &words, &count, error, sizeof(error))) {
        nw_vk_log("VK FAILED shader %s: %s", name, error);
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo info = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = count * 4,
                                      .pCode = words };
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(nw_vk.device, &info, NULL, &module) != VK_SUCCESS) {
        module = VK_NULL_HANDLE;
    }
    nw_glsl_free(words);
    return module;
}
