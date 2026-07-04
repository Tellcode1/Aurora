#include "../inc/swapchain.h"

#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan_core.h>

static bool
get_swapchain_image_format_and_color_space(VkPhysicalDevice physDevice, VkSurfaceKHR surface, VkFormat* dstFormat, VkColorSpaceKHR* dstColorSpace)
{
  u32 formatCount = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(physDevice, surface, &formatCount, VK_NULL_HANDLE);
  VkSurfaceFormatKHR* surfaceFormats = malloc(sizeof(VkSurfaceFormatKHR) * formatCount);
  vkGetPhysicalDeviceSurfaceFormatsKHR(physDevice, surface, &formatCount, surfaceFormats);

  VkSurfaceFormatKHR selectedFormat = { VK_FORMAT_MAX_ENUM, VK_COLOR_SPACE_MAX_ENUM_KHR };

  const VkSurfaceFormatKHR desired_formats[] = { { VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
                                                 { VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR } };

  for (u32 i = 0; i < formatCount; i++) {
    const VkSurfaceFormatKHR* surfaceFormat = &surfaceFormats[i];

    for (u32 j = 0; j < (sizeof(desired_formats) / sizeof(desired_formats[0])); j++) {
      if (surfaceFormat->format == desired_formats[j].format && surfaceFormat->colorSpace == desired_formats[j].colorSpace) {
        selectedFormat.format     = surfaceFormat->format;
        selectedFormat.colorSpace = surfaceFormat->colorSpace;
      }
    }
  }

  free(surfaceFormats);
  if (selectedFormat.format == VK_FORMAT_MAX_ENUM || selectedFormat.colorSpace == VK_COLOR_SPACE_MAX_ENUM_KHR) { return VK_FALSE; }

  *dstFormat     = selectedFormat.format;
  *dstColorSpace = selectedFormat.colorSpace;

  return VK_TRUE;
}

aurora_err
aurora_swapchain_init(aurora_device* dev, aurora_swapchain_create_info const* pCreateInfo, aurora_swapchain* dstSwapchain)
{
  dstSwapchain->dev          = dev;
  dstSwapchain->extent       = pCreateInfo->extent;
  dstSwapchain->present_mode = pCreateInfo->present_mode;

  VkImage*     swapchainImages = NULL;
  VkImageView* views           = NULL;
  VkSemaphore* semaphores      = NULL;
  VkFence*     fences          = NULL;

  VkFormat        image_format;
  VkColorSpaceKHR colorspace;
  if (!get_swapchain_image_format_and_color_space(dev->phys_device, dev->surface, &image_format, &colorspace)) {
    fprintf(stderr, "Failed to get a good swapchain image format\n");
    goto FAILURE;
  }

  VkSwapchainCreateInfoKHR swapChainCreateInfo = { 0 };
  swapChainCreateInfo.sType                    = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  swapChainCreateInfo.surface                  = dev->surface;
  swapChainCreateInfo.imageExtent              = pCreateInfo->extent;
  swapChainCreateInfo.minImageCount            = pCreateInfo->image_count;
  swapChainCreateInfo.imageFormat              = image_format;
  swapChainCreateInfo.imageColorSpace          = colorspace;
  swapChainCreateInfo.imageArrayLayers         = 1;
  swapChainCreateInfo.imageUsage               = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  swapChainCreateInfo.preTransform             = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  swapChainCreateInfo.compositeAlpha           = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  swapChainCreateInfo.clipped                  = VK_TRUE;
  swapChainCreateInfo.presentMode              = pCreateInfo->present_mode;
  swapChainCreateInfo.oldSwapchain             = pCreateInfo->old_swapchain;
  swapChainCreateInfo.imageSharingMode         = VK_SHARING_MODE_EXCLUSIVE;

  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  if (vkCreateSwapchainKHR(dev->device, &swapChainCreateInfo, NULL, &swapchain) != VK_SUCCESS) { goto FAILURE; }

  dstSwapchain->swapchain = swapchain;

  u32 image_count = 0;
  vkGetSwapchainImagesKHR(dev->device, dstSwapchain->swapchain, &image_count, NULL);
  swapchainImages = (VkImage*)calloc(image_count, sizeof(VkImage));
  vkGetSwapchainImagesKHR(dev->device, dstSwapchain->swapchain, &image_count, swapchainImages);

  dstSwapchain->images      = swapchainImages;
  dstSwapchain->image_count = image_count;

  dstSwapchain->image_format      = image_format;
  dstSwapchain->image_color_space = colorspace;

  views = (VkImageView*)calloc(image_count, sizeof(VkImageView));
  for (u32 i = 0; i < image_count; i++) {
    VkImageViewCreateInfo imageViewCreateInfo           = { 0 };
    imageViewCreateInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    imageViewCreateInfo.image                           = swapchainImages[i];
    imageViewCreateInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    imageViewCreateInfo.format                          = image_format;
    imageViewCreateInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    imageViewCreateInfo.subresourceRange.baseMipLevel   = 0;
    imageViewCreateInfo.subresourceRange.levelCount     = 1;
    imageViewCreateInfo.subresourceRange.baseArrayLayer = 0;
    imageViewCreateInfo.subresourceRange.layerCount     = 1;

    if (vkCreateImageView(dev->device, &imageViewCreateInfo, NULL, &views[i]) != VK_SUCCESS) { goto FAILURE; }
  }

  dstSwapchain->image_views = views;
  semaphores                = (VkSemaphore*)calloc(image_count, sizeof(VkSemaphore));
  fences                    = (VkFence*)calloc(image_count, sizeof(VkFence));

  for (u32 i = 0; i < image_count; i++) {
    VkSemaphoreCreateInfo sem_ci = { 0 };
    sem_ci.sType                 = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (vkCreateSemaphore(dev->device, &sem_ci, NULL, &semaphores[i]) != VK_SUCCESS) goto FAILURE;
  }

  dstSwapchain->render_finished_semaphores = semaphores;
  dstSwapchain->image_in_flight            = fences;

  return AURORA_OK;

FAILURE:
  free((void*)swapchainImages);
  free((void*)views);
  if (semaphores) {
    for (u32 i = 0; i < image_count; i++) {
      if (semaphores[i] != VK_NULL_HANDLE) { vkDestroySemaphore(dev->device, semaphores[i], NULL); }
    }
  }
  free((void*)semaphores);
  free((void*)fences);
  if (dstSwapchain->swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(dev->device, dstSwapchain->swapchain, NULL);
  return -1;
}

aurora_err
aurora_swapchain_recreate(VkExtent2D new_extent, aurora_swapchain* swapchain)
{
  if (!swapchain) return -1;

  vkDeviceWaitIdle(swapchain->dev->device);

  aurora_swapchain new_swapchain = { 0 };

  aurora_swapchain_create_info ci = {
    .extent        = new_extent,
    .image_count   = swapchain->image_count,
    .present_mode  = swapchain->present_mode,
    .old_swapchain = swapchain->swapchain,
  };

  if (aurora_swapchain_init(swapchain->dev, &ci, &new_swapchain) != AURORA_OK) return -1;

  for (u32 i = 0; i < swapchain->image_count; i++) {
    if (swapchain->image_views[i] != VK_NULL_HANDLE) vkDestroyImageView(swapchain->dev->device, swapchain->image_views[i], NULL);
    if (swapchain->render_finished_semaphores[i] != VK_NULL_HANDLE)
      vkDestroySemaphore(swapchain->dev->device, swapchain->render_finished_semaphores[i], NULL);
  }

  free((void*)swapchain->image_views);
  free((void*)swapchain->images);
  free((void*)swapchain->image_in_flight);
  free((void*)swapchain->render_finished_semaphores);

  vkDestroySwapchainKHR(swapchain->dev->device, swapchain->swapchain, NULL);

  *swapchain = new_swapchain;

  return AURORA_OK;
}

void
aurora_swapchain_free(aurora_swapchain* swapchain)
{
  if (!swapchain) return;

  for (u32 i = 0; i < swapchain->image_count; i++) {
    if (swapchain->image_views[i] != VK_NULL_HANDLE) { vkDestroyImageView(swapchain->dev->device, swapchain->image_views[i], NULL); }
    if (swapchain->render_finished_semaphores[i] != VK_NULL_HANDLE)
      vkDestroySemaphore(swapchain->dev->device, swapchain->render_finished_semaphores[i], NULL);
  }

  free((void*)swapchain->render_finished_semaphores);
  free((void*)swapchain->image_views);
  free((void*)swapchain->images);
  free((void*)swapchain->image_in_flight);

  if (swapchain->swapchain != VK_NULL_HANDLE) { vkDestroySwapchainKHR(swapchain->dev->device, swapchain->swapchain, NULL); }
}