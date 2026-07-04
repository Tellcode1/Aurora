#ifndef AURORA_FRAME_H
#define AURORA_FRAME_H

#include "device.h"
#include "std.h"
#include "swapchain.h"

#include <vulkan/vulkan.h>

typedef struct aurora_frame {
  VkCommandPool   cmd_pool;
  VkCommandBuffer cmd;
  VkSemaphore     image_available; /* signaled when the acquired swapchain image is ready to draw into */
  VkFence         in_flight;       /* signaled when the GPU has finished this frame's submission */
} aurora_frame;

typedef struct aurora_frame_ring {
  aurora_frame*     frames;
  aurora_device*    device;
  aurora_swapchain* swapchain;

  u32 frame_count;
  u32 current; /* current frame */
} aurora_frame_ring;

aurora_err aurora_frame_ring_create(aurora_device* dev, aurora_swapchain* swapchain, u32 frame_count, aurora_frame_ring* dst);
void       aurora_frame_ring_free(aurora_frame_ring* ring);

// call this before acquiring a new image.
aurora_frame* aurora_frame_ring_begin(aurora_frame_ring* ring);

// advances to the next ring slot. call once per loop iteration after submit.
void aurora_frame_ring_advance(aurora_frame_ring* ring);

#endif // AURORA_FRAME_H