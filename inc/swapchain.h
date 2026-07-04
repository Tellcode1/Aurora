#ifndef AURORA_SWAPCHAIN_H
#define AURORA_SWAPCHAIN_H

#include "device.h"
#include "memory.h"
#include "std.h"

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_core.h>

typedef struct aurora_swapchain_create_info {
  VkExtent2D       extent;
  VkPresentModeKHR present_mode;
  u32              image_count;
  VkSwapchainKHR   old_swapchain;
} aurora_swapchain_create_info;

typedef struct aurora_swapchain {
  aurora_device* dev;

  VkSwapchainKHR swapchain;
  VkImageView*   image_views;
  VkImage*       images;
  VkSemaphore*   render_finished_semaphores;
  VkFence*       image_in_flight;

  VkExtent2D       extent;
  VkPresentModeKHR present_mode;

  VkColorSpaceKHR image_color_space;
  VkFormat        image_format;
  u32             image_count;
} aurora_swapchain;

aurora_err aurora_swapchain_init(aurora_device* dev, aurora_swapchain_create_info const* pCreateInfo, aurora_swapchain* dstSwapchain);
void       aurora_swapchain_free(aurora_swapchain* swapchain);

aurora_err aurora_swapchain_recreate(VkExtent2D new_extent, aurora_swapchain* dstSwapchain);

#endif // AURORA_SWAPCHAIN_H