#ifndef AURORA_GPU_DEVICE_H
#define AURORA_GPU_DEVICE_H

#include "std.h"

#include <stdbool.h>
#include <vulkan/vulkan.h>

struct SDL_Window;

typedef struct aurora_device {
  VkInstance               instance;
  VkDevice                 device;
  VkPhysicalDevice         phys_device;
  VkSurfaceKHR             surface;
  struct SDL_Window*       window;
  VkDebugUtilsMessengerEXT debug_messenger;

  VkFormat swap_chain_image_format;
  u32      swap_chain_color_space;
  u32      swap_chain_image_count;
  u32      samples;

  u32 graphics_family_index;
  u32 present_family_index;
  u32 compute_family_index;
  u32 transfer_queue_index;
  u32 graphics_and_compute_family_index;

  VkQueue graphics_queue;
  VkQueue graphics_and_compute_queue;
  VkQueue present_queue;
  VkQueue compute_queue;
  VkQueue transfer_queue;

  bool supports_multisampling;
  u32  max_samples;
  f32  max_anisotropy;
} aurora_device;

typedef struct aurora_device_create_info {
  struct SDL_Window* window;
  const char*        app_name;
  u32                app_version;
  bool               enable_validation;
  bool               want_multisampling;
} aurora_device_create_info;

// Create a device
aurora_err aurora_device_init(aurora_device* dev, const aurora_device_create_info* info);
void       aurora_device_free(aurora_device* dev);

// Whether the surface capabilites changed and you need to recreate your swapchain
bool aurora_device_requery_swapchain_support(aurora_device* dev);

#endif // AURORA_GPU_DEVICE_H