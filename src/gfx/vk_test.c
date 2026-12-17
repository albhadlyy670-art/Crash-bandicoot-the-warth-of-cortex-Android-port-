/* Vulkan 1.1 test, stage 1: instance, device and swapchain, then an animated colour. Built only with
 * -DNW_VULKAN_TEST=ON, and it replaces the game, so the normal OpenGL ES build is untouched. */
#include <stdarg.h>
#include <vulkan/vulkan.h>

#define NO_SDL_VULKAN_TYPEDEFS /* the real Vulkan types are included above */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#define VK_TRY(call)                                                                                               \
    do {                                                                                                           \
        VkResult r_ = (call);                                                                                      \
        if (r_ != VK_SUCCESS) {                                                                                    \
            vk_log("VKTEST FAILED %s = %d (line %d)", #call, (int)r_, __LINE__);                                   \
            return 1;                                                                                              \
        }                                                                                                          \
    } while (0)

static void vk_log(const char *fmt, ...)
{
    char line[300];
    va_list args;
    va_start(args, fmt);
    SDL_vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    /* straight to logcat, as the game redirects SDL_Log */
    SDL_GetDefaultLogOutputFunction()(NULL, SDL_LOG_CATEGORY_APPLICATION, SDL_LOG_PRIORITY_INFO, line);
}

static VkInstance instance;
static VkPhysicalDevice gpu;
static VkDevice device;
static VkQueue queue;
static uint32_t family;
static VkSurfaceKHR surface;
static VkSwapchainKHR swapchain;
static VkImage images[8];
static uint32_t nimages;

static int make_swapchain(void)
{
    VkSurfaceCapabilitiesKHR caps;
    VK_TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
    uint32_t nfmt = 0;
    VkSurfaceFormatKHR fmts[16];
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &nfmt, NULL);
    nfmt = SDL_min(nfmt, 16u);
    VK_TRY(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &nfmt, fmts));
    VkSwapchainKHR old = swapchain;
    VkSwapchainCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = SDL_min(caps.minImageCount + 1, caps.maxImageCount ? caps.maxImageCount : 8u),
        .imageFormat = fmts[0].format,
        .imageColorSpace = fmts[0].colorSpace,
        .imageExtent = caps.currentExtent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
        .oldSwapchain = old,
    };
    VK_TRY(vkCreateSwapchainKHR(device, &info, NULL, &swapchain));
    if (old) {
        vkDestroySwapchainKHR(device, old, NULL);
    }
    nimages = 8;
    VK_TRY(vkGetSwapchainImagesKHR(device, swapchain, &nimages, images));
    vk_log("VKTEST swapchain %ux%u, %u images", caps.currentExtent.width, caps.currentExtent.height, nimages);
    return 0;
}

int nw_vk_test_main(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) || !SDL_Vulkan_LoadLibrary(NULL)) {
        vk_log("VKTEST FAILED SDL/Vulkan load: %s", SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("Vulkan test", 1280, 720, SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
    if (!window) {
        vk_log("VKTEST FAILED window: %s", SDL_GetError());
        return 1;
    }

    Uint32 next = 0;
    const char *const *sdl_ext = SDL_Vulkan_GetInstanceExtensions(&next);
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                 .pApplicationInfo = &app,
                                 .enabledExtensionCount = next,
                                 .ppEnabledExtensionNames = sdl_ext };
    VK_TRY(vkCreateInstance(&ici, NULL, &instance));
    if (!SDL_Vulkan_CreateSurface(window, instance, NULL, &surface)) {
        vk_log("VKTEST FAILED surface: %s", SDL_GetError());
        return 1;
    }

    uint32_t ngpu = 1;
    VkResult enumerated = vkEnumeratePhysicalDevices(instance, &ngpu, &gpu);
    if ((enumerated != VK_SUCCESS && enumerated != VK_INCOMPLETE) || ngpu == 0) {
        vk_log("VKTEST FAILED no Vulkan device (%d)", (int)enumerated);
        return 1;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    vk_log("VKTEST device %s, Vulkan %u.%u.%u, driver %u", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
           VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion), props.driverVersion);
    if (props.apiVersion < VK_API_VERSION_1_1) {
        vk_log("VKTEST FAILED this phone's Vulkan is older than 1.1");
        return 1;
    }

    uint32_t nfam = 16;
    VkQueueFamilyProperties fams[16];
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nfam, fams);
    family = UINT32_MAX;
    for (uint32_t i = 0; i < nfam && family == UINT32_MAX; i++) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present);
        if ((fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
            family = i;
        }
    }
    if (family == UINT32_MAX) {
        vk_log("VKTEST FAILED no graphics queue that can present");
        return 1;
    }
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                    .queueFamilyIndex = family,
                                    .queueCount = 1,
                                    .pQueuePriorities = &priority };
    const char *dev_ext[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                               .queueCreateInfoCount = 1,
                               .pQueueCreateInfos = &qci,
                               .enabledExtensionCount = 1,
                               .ppEnabledExtensionNames = dev_ext };
    VK_TRY(vkCreateDevice(gpu, &dci, NULL, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    if (make_swapchain()) {
        return 1;
    }

    VkCommandPool pool;
    VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = family };
    VK_TRY(vkCreateCommandPool(device, &pci, NULL, &pool));
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                        .commandPool = pool,
                                        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                        .commandBufferCount = 1 };
    VK_TRY(vkAllocateCommandBuffers(device, &cai, &cmd));
    VkSemaphore acquired, finished;
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VK_TRY(vkCreateSemaphore(device, &sci, NULL, &acquired));
    VK_TRY(vkCreateSemaphore(device, &sci, NULL, &finished));
    VkFence fence;
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT };
    VK_TRY(vkCreateFence(device, &fci, NULL, &fence));

    vk_log("VKTEST ready: drawing colours, close the app to stop");
    bool running = true;
    Uint64 start = SDL_GetTicks(), last_log = start;
    int frames = 0;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }
        }
        vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
        uint32_t index;
        VkResult got = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
        if (got == VK_ERROR_OUT_OF_DATE_KHR || got == VK_SUBOPTIMAL_KHR) {
            vkDeviceWaitIdle(device);
            if (make_swapchain()) {
                return 1;
            }
            continue;
        }
        if (got != VK_SUCCESS) {
            vk_log("VKTEST FAILED acquire = %d", (int)got);
            return 1;
        }
        vkResetFences(device, 1, &fence);
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        vkBeginCommandBuffer(cmd, &begin);
        VkImageSubresourceRange all = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1 };
        VkImageMemoryBarrier to_clear = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                          .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                          .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                          .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                          .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                          .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                          .image = images[index],
                                          .subresourceRange = all };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                             NULL, 1, &to_clear);
        float t = (float)(SDL_GetTicks() - start) / 1000.0f;
        VkClearColorValue color = { .float32 = { 0.5f + 0.5f * SDL_sinf(t), 0.5f + 0.5f * SDL_sinf(t * 1.3f + 2.0f),
                                                 0.5f + 0.5f * SDL_sinf(t * 1.7f + 4.0f), 1.0f } };
        vkCmdClearColorImage(cmd, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &all);
        VkImageMemoryBarrier to_present = to_clear;
        to_present.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_present.dstAccessMask = 0;
        to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                             NULL, 1, &to_present);
        vkEndCommandBuffer(cmd);

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                .waitSemaphoreCount = 1,
                                .pWaitSemaphores = &acquired,
                                .pWaitDstStageMask = &wait_stage,
                                .commandBufferCount = 1,
                                .pCommandBuffers = &cmd,
                                .signalSemaphoreCount = 1,
                                .pSignalSemaphores = &finished };
        VK_TRY(vkQueueSubmit(queue, 1, &submit, fence));
        VkPresentInfoKHR present = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                                     .waitSemaphoreCount = 1,
                                     .pWaitSemaphores = &finished,
                                     .swapchainCount = 1,
                                     .pSwapchains = &swapchain,
                                     .pImageIndices = &index };
        VkResult shown = vkQueuePresentKHR(queue, &present);
        if (shown == VK_ERROR_OUT_OF_DATE_KHR) {
            vkDeviceWaitIdle(device);
            if (make_swapchain()) {
                return 1;
            }
        }
        frames++;
        if (SDL_GetTicks() - last_log >= 3000) {
            vk_log("VKTEST %.1f fps", frames * 1000.0 / (double)(SDL_GetTicks() - last_log));
            last_log = SDL_GetTicks();
            frames = 0;
        }
    }
    vkDeviceWaitIdle(device);
    return 0;
}
