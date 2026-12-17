/* Vulkan 1.1 test: a spinning triangle through the same core the game renderer uses. Built only with
 * -DNW_VULKAN_TEST=ON, and it replaces the game, so the normal OpenGL ES build is untouched. */
#include <vulkan/vulkan.h>

#define NO_SDL_VULKAN_TYPEDEFS
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "gfx/vkcore.h"

#define VK_TRY(call)                                                                                               \
    do {                                                                                                           \
        VkResult r_ = (call);                                                                                      \
        if (r_ != VK_SUCCESS) {                                                                                    \
            nw_vk_log("VKTEST FAILED %s = %d (line %d)", #call, (int)r_, __LINE__);                                \
            return 1;                                                                                              \
        }                                                                                                          \
    } while (0)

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

int nw_glsl_to_spirv(const char *source, int fragment, uint32_t **words, size_t *count, char *error, size_t error_size);
void nw_glsl_free(uint32_t *words);

static int make_pipeline(void)
{
    VkShaderModule vs = nw_vk_shader(vert_src, false, "tri.vert");
    VkShaderModule fs = nw_vk_shader(frag_src, true, "tri.frag");
    if (!vs || !fs) {
        return 1;
    }
    VkPushConstantRange range = { .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, .size = 8 };
    VkPipelineLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                       .pushConstantRangeCount = 1,
                                       .pPushConstantRanges = &range };
    VK_TRY(vkCreatePipelineLayout(nw_vk.device, &lci, NULL, &layout));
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
                                         .renderPass = nw_vk.pass };
    VK_TRY(vkCreateGraphicsPipelines(nw_vk.device, VK_NULL_HANDLE, 1, &gpi, NULL, &pipeline));
    vkDestroyShaderModule(nw_vk.device, vs, NULL);
    vkDestroyShaderModule(nw_vk.device, fs, NULL);
    nw_vk_log("VKTEST pipeline created");
    return 0;
}

int nw_vk_test_main(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        nw_vk_log("VKTEST FAILED SDL: %s", SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("Vulkan test", 1280, 720, SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
    if (!window || !nw_vk_init(window) || make_pipeline()) {
        nw_vk_log("VKTEST FAILED to start");
        return 1;
    }
    nw_vk_log("VKTEST ready: drawing a triangle with the game's Vulkan core");
    bool running = true;
    Uint64 start = SDL_GetTicks();
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            running = running && event.type != SDL_EVENT_QUIT;
        }
        if (!nw_vk_begin()) {
            continue;
        }
        VkClearValue clear = { .color = { .float32 = { 0.05f, 0.08f, 0.16f, 1.0f } } };
        VkRenderPassBeginInfo rbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = nw_vk.pass,
                                      .framebuffer = nw_vk.framebuffers[nw_vk.image],
                                      .renderArea = { { 0, 0 }, nw_vk.extent }, .clearValueCount = 1,
                                      .pClearValues = &clear };
        VkCommandBuffer cmd = nw_vk.cmd;
        vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        VkViewport viewport = { 0, 0, (float)nw_vk.extent.width, (float)nw_vk.extent.height, 0.0f, 1.0f };
        VkRect2D scissor = { { 0, 0 }, nw_vk.extent };
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        float push[2] = { (float)(SDL_GetTicks() - start) / 1000.0f,
                          (float)nw_vk.extent.height / (float)nw_vk.extent.width };
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
        nw_vk_end();
    }
    nw_vk_shutdown();
    return 0;
}
