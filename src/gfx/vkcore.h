/* Vulkan 1.1 core for the Android renderer: device, swapchain, frames, buffers and images. */
#ifndef NUWORLD_GFX_VKCORE_H
#define NUWORLD_GFX_VKCORE_H
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

struct SDL_Window;

typedef struct NwVk {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties memory;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkExtent2D extent;
    uint32_t nimages;
    VkImage images[8];
    VkImageView views[8];
    VkFramebuffer framebuffers[8];
    VkRenderPass pass; /* one colour attachment, cleared, presented */
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkSemaphore acquired, finished;
    VkFence fence;
    uint32_t image; /* the swapchain image of the current frame */
} NwVk;

typedef struct NwVkBuffer {
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize size;
    void *map; /* host-visible buffers stay mapped */
} NwVkBuffer;

typedef struct NwVkImage {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkFormat format;
    uint32_t width, height;
} NwVkImage;

extern NwVk nw_vk;

void nw_vk_log(const char *fmt, ...);
/* Creates the instance, device and swapchain for a window made with SDL_WINDOW_VULKAN. */
bool nw_vk_init(struct SDL_Window *window);
void nw_vk_shutdown(void);
/* Waits for the last frame, acquires an image and starts recording nw_vk.cmd. false: skip this frame. */
bool nw_vk_begin(void);
/* Ends nw_vk.cmd, submits it and presents. */
void nw_vk_end(void);

bool nw_vk_buffer(NwVkBuffer *b, VkDeviceSize size, VkBufferUsageFlags usage, bool host_visible);
void nw_vk_buffer_free(NwVkBuffer *b);
bool nw_vk_image(NwVkImage *i, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect);
void nw_vk_image_free(NwVkImage *i);
/* Runs commands recorded by fn on a one-off command buffer and waits for them. */
bool nw_vk_once(void (*fn)(VkCommandBuffer cmd, void *user), void *user);
/* GLSL to SPIR-V, with glslang (glsl.cpp). */
VkShaderModule nw_vk_shader(const char *glsl, bool fragment, const char *name);
#endif
