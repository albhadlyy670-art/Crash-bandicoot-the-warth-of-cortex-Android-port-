/* Vulkan 1.1 test, stage 1: instance, device and swapchain, then an animated colour. Built only with
 * -DNW_VULKAN_TEST=ON, and it replaces the game, so the normal OpenGL ES build is untouched. */
#include <stdarg.h>
#include <vulkan/vulkan.h>
#include <shaderc/shaderc.h>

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
static VkFormat format;
static VkExtent2D extent;
static VkRenderPass pass;
static VkImageView views[8];
static VkFramebuffer framebuffers[8];
static VkPipelineLayout layout;
static VkPipeline pipeline;

static const char *vert_src =
    "#version 450\n"
    "layout(push_constant) uniform P { float t; float aspect; } p;\n"
    "layout(location = 0) out vec3 col;\n"
    "void main() {\n"
    "  vec2 pos[3] = vec2[](vec2(0.0, -0.6), vec2(0.6, 0.6), vec2(-0.6, 0.6));\n"
    "  vec3 c[3] = vec3[](vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0));\n"
    "  mat2 r = mat2(cos(p.t), -sin(p.t), sin(p.t), cos(p.t));\n"
    "  vec2 q = r * pos[gl_VertexIndex];\n"
    "  gl_Position = vec4(q.x * p.aspect, q.y, 0.0, 1.0);\n"
    "  col = c[gl_VertexIndex];\n"
    "}\n";
static const char *frag_src =
    "#version 450\n"
    "layout(location = 0) in vec3 col;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(col, 1.0); }\n";

/* GLSL to SPIR-V on the phone, with the shader compiler that ships in the NDK. */
static VkShaderModule compile(shaderc_compiler_t compiler, const char *src, shaderc_shader_kind kind, const char *name)
{
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler, src, SDL_strlen(src), kind, name, "main", options);
    shaderc_compile_options_release(options);
    VkShaderModule module = VK_NULL_HANDLE;
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
        vk_log("VKTEST FAILED shader %s: %s", name, shaderc_result_get_error_message(result));
    } else {
        VkShaderModuleCreateInfo info = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                          .codeSize = shaderc_result_get_length(result),
                                          .pCode = (const uint32_t *)shaderc_result_get_bytes(result) };
        if (vkCreateShaderModule(device, &info, NULL, &module) != VK_SUCCESS) {
            module = VK_NULL_HANDLE;
        }
        vk_log("VKTEST shader %s compiled, %u bytes of SPIR-V", name, (unsigned)shaderc_result_get_length(result));
    }
    shaderc_result_release(result);
    return module;
}

static int make_pipeline(void)
{
    shaderc_compiler_t compiler = shaderc_compiler_initialize();
    VkShaderModule vs = compile(compiler, vert_src, shaderc_glsl_vertex_shader, "tri.vert");
    VkShaderModule fs = compile(compiler, frag_src, shaderc_glsl_fragment_shader, "tri.frag");
    shaderc_compiler_release(compiler);
    if (!vs || !fs) {
        return 1;
    }
    VkPushConstantRange range = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .size = 8 };
    VkPipelineLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .pushConstantRangeCount = 1,
                                       .pPushConstantRanges = &range };
    VK_TRY(vkCreatePipelineLayout(device, &lci, NULL, &layout));
    VkPipelineShaderStageCreateInfo stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
          .module = vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
          .module = fs, .pName = "main" },
    };
    VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                  .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                  .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState att = { .colorWriteMask = 0xF };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &att };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                            .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkGraphicsPipelineCreateInfo gpi = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2, .pStages = stages, .pVertexInputState = &vin,
                                         .pInputAssemblyState = &ia, .pViewportState = &vp,
                                         .pRasterizationState = &rs, .pMultisampleState = &ms,
                                         .pColorBlendState = &cb, .pDynamicState = &ds, .layout = layout,
                                         .renderPass = pass };
    VK_TRY(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpi, NULL, &pipeline));
    vkDestroyShaderModule(device, vs, NULL);
    vkDestroyShaderModule(device, fs, NULL);
    vk_log("VKTEST pipeline created");
    return 0;
}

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
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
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
    format = fmts[0].format;
    extent = caps.currentExtent;
    if (!pass) {
        VkAttachmentDescription color = { .format = format, .samples = VK_SAMPLE_COUNT_1_BIT,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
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
        VK_TRY(vkCreateRenderPass(device, &rpi, NULL, &pass));
    }
    for (uint32_t i = 0; i < 8; i++) {
        if (framebuffers[i]) {
            vkDestroyFramebuffer(device, framebuffers[i], NULL);
            vkDestroyImageView(device, views[i], NULL);
            framebuffers[i] = VK_NULL_HANDLE;
        }
    }
    for (uint32_t i = 0; i < nimages; i++) {
        VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i],
                                     .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
                                     .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        VK_TRY(vkCreateImageView(device, &vi, NULL, &views[i]));
        VkFramebufferCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass,
                                       .attachmentCount = 1, .pAttachments = &views[i], .width = extent.width,
                                       .height = extent.height, .layers = 1 };
        VK_TRY(vkCreateFramebuffer(device, &fi, NULL, &framebuffers[i]));
    }
    vk_log("VKTEST swapchain %ux%u, %u images", extent.width, extent.height, nimages);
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

    if (make_pipeline()) {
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

    vk_log("VKTEST ready: drawing a triangle, close the app to stop");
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
        float t = (float)(SDL_GetTicks() - start) / 1000.0f;
        VkClearValue clear = { .color = { .float32 = { 0.05f, 0.08f, 0.16f, 1.0f } } };
        VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass,
                                      .framebuffer = framebuffers[index], .renderArea = { { 0, 0 }, extent },
                                      .clearValueCount = 1, .pClearValues = &clear };
        vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        VkViewport viewport = { 0, 0, (float)extent.width, (float)extent.height, 0.0f, 1.0f };
        VkRect2D scissor = { { 0, 0 }, extent };
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        float push[2] = { t, (float)extent.height / (float)extent.width };
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
        vkEndCommandBuffer(cmd);

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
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
