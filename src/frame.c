#include "../inc/frame.h"

#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan_core.h>

static aurora_err
create_frame(aurora_device* dev, aurora_frame* dst)
{
  VkCommandPoolCreateInfo pool_ci = { 0 };
  pool_ci.sType                   = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pool_ci.flags                   = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool_ci.queueFamilyIndex        = dev->graphics_family_index;

  if (vkCreateCommandPool(dev->device, &pool_ci, NULL, &dst->cmd_pool) != VK_SUCCESS) return -1;

  VkCommandBufferAllocateInfo cb_ai = { 0 };
  cb_ai.sType                       = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cb_ai.commandPool                 = dst->cmd_pool;
  cb_ai.level                       = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cb_ai.commandBufferCount          = 1;

  if (vkAllocateCommandBuffers(dev->device, &cb_ai, &dst->cmd) != VK_SUCCESS) return -1;

  VkSemaphoreCreateInfo sem_ci = { 0 };
  sem_ci.sType                 = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

  if (vkCreateSemaphore(dev->device, &sem_ci, NULL, &dst->image_available) != VK_SUCCESS) return -1;

  VkFenceCreateInfo fence_ci = { 0 };
  fence_ci.sType             = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  fence_ci.flags             = VK_FENCE_CREATE_SIGNALED_BIT; // signaled so the first frame doesn't block forever

  if (vkCreateFence(dev->device, &fence_ci, NULL, &dst->in_flight) != VK_SUCCESS) return -1;

  return AURORA_OK;
}

static void
destroy_frame(aurora_device* dev, aurora_frame* frame)
{
  if (frame->in_flight) vkDestroyFence(dev->device, frame->in_flight, NULL);
  if (frame->image_available) vkDestroySemaphore(dev->device, frame->image_available, NULL);
  if (frame->cmd_pool) vkDestroyCommandPool(dev->device, frame->cmd_pool, NULL);
  memset(frame, 0, sizeof(*frame));
}

aurora_err
aurora_frame_ring_create(aurora_device* dev, aurora_swapchain* swapchain, u32 frame_count, aurora_frame_ring* dst)
{
  memset(dst, 0, sizeof(*dst));
  if (!dev) return -1;

  dst->device      = dev;
  dst->swapchain   = swapchain;
  dst->frame_count = frame_count;

  dst->frames = calloc(frame_count, sizeof(aurora_frame));

  for (u32 i = 0; i < frame_count; i++) {
    if (create_frame(dev, &dst->frames[i]) != AURORA_OK) {
      for (u32 j = 0; j <= i; j++) destroy_frame(dev, &dst->frames[j]);
      memset(dst, 0, sizeof(*dst));
      return -1;
    }
  }

  return AURORA_OK;
}

void
aurora_frame_ring_free(aurora_frame_ring* ring)
{
  if (!ring || !ring->device) return;

  vkDeviceWaitIdle(ring->device->device);

  for (u32 i = 0; i < ring->frame_count; i++) destroy_frame(ring->device, &ring->frames[i]);
  free(ring->frames);

  memset(ring, 0, sizeof(*ring));
}

aurora_frame*
aurora_frame_ring_begin(aurora_frame_ring* ring)
{
  aurora_frame* frame = &ring->frames[ring->current];

  vkWaitForFences(ring->device->device, 1, &frame->in_flight, VK_TRUE, UINT64_MAX);
  vkResetCommandPool(ring->device->device, frame->cmd_pool, 0);

  return frame;
}

void
aurora_frame_ring_advance(aurora_frame_ring* ring)
{ ring->current = (ring->current + 1) % ring->frame_count; }