#include "inc/device.h"
#include "inc/frame.h"
#include "inc/pipeline.h"
#include "inc/shader.h"
#include "inc/swapchain.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan_core.h>

#define CLAMP(x, min, max) ((x) < (min) ? (min) : ((x) > (max) ? (max) : (x)))

static const u32 g_frames_in_flight = 2;

static VkExtent2D
query_win_size(aurora_device* dev)
{
  VkSurfaceCapabilitiesKHR caps;
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dev->phys_device, dev->surface, &caps);

  int width  = 0;
  int height = 0;
  SDL_GetWindowSizeInPixels(dev->window, &width, &height);

  VkExtent2D extent;

  if (caps.currentExtent.width != UINT32_MAX) {
    // surface is forcing us to use this size
    extent = caps.currentExtent;
  } else {
    extent.width  = CLAMP(width, caps.minImageExtent.width, caps.maxImageExtent.width);
    extent.height = CLAMP(height, caps.minImageExtent.height, caps.maxImageExtent.height);
  }

  return extent;
}

static int
read_file(const char* path, u32** out_data, usize* out_size)
{
  FILE* file = fopen(path, "rb");
  if (!file) return 1;

  fseek(file, 0, SEEK_END);
  long long file_size = ftell(file);
  fseek(file, 0, SEEK_SET);

  char* buffer = malloc(file_size + 1);
  if (!buffer) {
    fclose(file);
    return 1;
  }

  usize bytes_read   = fread(buffer, 1, file_size, file);
  buffer[bytes_read] = 0;

  fclose(file);

  *out_data = (u32*)buffer;
  *out_size = bytes_read;

  return 0;
}

static void
record_frame(aurora_frame* frame, aurora_swapchain* swapchain, aurora_pipeline* pipeline, u32 image_index)
{
  if (swapchain->image_in_flight[image_index] != VK_NULL_HANDLE) {
    vkWaitForFences(swapchain->dev->device, 1, &swapchain->image_in_flight[image_index], VK_TRUE, UINT64_MAX);
  }

  swapchain->image_in_flight[image_index] = frame->in_flight;

  VkCommandBufferBeginInfo begin_info = { 0 };
  begin_info.sType                    = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  vkBeginCommandBuffer(frame->cmd, &begin_info);

  VkImage swapchain_image = swapchain->images[image_index];

  VkImageMemoryBarrier2 to_attachment = { 0 };
  to_attachment.sType                 = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  to_attachment.srcStageMask          = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
  to_attachment.srcAccessMask         = 0;
  to_attachment.dstStageMask          = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  to_attachment.dstAccessMask         = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  to_attachment.oldLayout             = VK_IMAGE_LAYOUT_UNDEFINED;
  to_attachment.newLayout             = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  to_attachment.image                 = swapchain_image;
  to_attachment.subresourceRange      = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

  VkDependencyInfo dep        = { 0 };
  dep.sType                   = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dep.imageMemoryBarrierCount = 1;
  dep.pImageMemoryBarriers    = &to_attachment;
  vkCmdPipelineBarrier2(frame->cmd, &dep);

  VkRenderingAttachmentInfo color_attachment = { 0 };
  color_attachment.sType                     = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  color_attachment.imageView                 = swapchain->image_views[image_index];
  color_attachment.imageLayout               = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color_attachment.loadOp                    = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color_attachment.storeOp                   = VK_ATTACHMENT_STORE_OP_STORE;
  color_attachment.clearValue                = (VkClearValue){ .color = { { 0.02F, 0.02F, 0.03F, 1.0F } } };

  VkRenderingInfo rendering_info      = { 0 };
  rendering_info.sType                = VK_STRUCTURE_TYPE_RENDERING_INFO;
  rendering_info.renderArea           = (VkRect2D){ .offset = { 0, 0 }, .extent = swapchain->extent };
  rendering_info.layerCount           = 1;
  rendering_info.colorAttachmentCount = 1;
  rendering_info.pColorAttachments    = &color_attachment;

  vkCmdBeginRendering(frame->cmd, &rendering_info);

  VkViewport viewport = { 0.0F, 0.0F, (float)swapchain->extent.width, (float)swapchain->extent.height, 0.0F, 1.0F };
  VkRect2D   scissor  = { .offset = { 0, 0 }, .extent = swapchain->extent };
  vkCmdSetViewport(frame->cmd, 0, 1, &viewport);
  vkCmdSetScissor(frame->cmd, 0, 1, &scissor);

  /* TEST */
  vkCmdBindPipeline(frame->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle);
  vkCmdDraw(frame->cmd, 3, 1, 0, 0);

  vkCmdEndRendering(frame->cmd);

  VkImageMemoryBarrier2 to_present = { 0 };
  to_present.sType                 = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
  to_present.srcStageMask          = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  to_present.srcAccessMask         = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  to_present.dstStageMask          = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
  to_present.dstAccessMask         = 0;
  to_present.oldLayout             = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  to_present.newLayout             = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  to_present.image                 = swapchain_image;
  to_present.subresourceRange      = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

  dep.pImageMemoryBarriers = &to_present;
  vkCmdPipelineBarrier2(frame->cmd, &dep);

  vkEndCommandBuffer(frame->cmd);
}

static void
submit_and_present(aurora_device* dev, aurora_swapchain* swapchain, aurora_frame* frame, u32 image_index)
{
  VkSemaphoreSubmitInfo wait_sem = { 0 };
  wait_sem.sType                 = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  wait_sem.semaphore             = frame->image_available;
  wait_sem.stageMask             = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

  VkSemaphoreSubmitInfo signal_sem = { 0 };
  signal_sem.sType                 = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
  signal_sem.semaphore             = swapchain->render_finished_semaphores[image_index];
  signal_sem.stageMask             = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;

  VkCommandBufferSubmitInfo cmd_submit = { 0 };
  cmd_submit.sType                     = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
  cmd_submit.commandBuffer             = frame->cmd;

  VkSubmitInfo2 submit            = { 0 };
  submit.sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
  submit.waitSemaphoreInfoCount   = 1;
  submit.pWaitSemaphoreInfos      = &wait_sem;
  submit.commandBufferInfoCount   = 1;
  submit.pCommandBufferInfos      = &cmd_submit;
  submit.signalSemaphoreInfoCount = 1;
  submit.pSignalSemaphoreInfos    = &signal_sem;

  vkResetFences(dev->device, 1, &frame->in_flight);
  vkQueueSubmit2(dev->graphics_queue, 1, &submit, frame->in_flight);

  VkPresentInfoKHR present_info   = { 0 };
  present_info.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  present_info.waitSemaphoreCount = 1;
  present_info.pWaitSemaphores    = &swapchain->render_finished_semaphores[image_index];
  present_info.swapchainCount     = 1;
  present_info.pSwapchains        = &swapchain->swapchain;
  present_info.pImageIndices      = &image_index;

  VkResult present_res = vkQueuePresentKHR(dev->present_queue, &present_info);
  if (present_res == VK_ERROR_OUT_OF_DATE_KHR || present_res == VK_SUBOPTIMAL_KHR) { aurora_swapchain_recreate(query_win_size(dev), swapchain); }
}

int
main(void)
{
  SDL_Window*       win       = NULL;
  aurora_device     dev       = { 0 };
  aurora_swapchain  swapchain = { 0 };
  aurora_shader     vert      = { 0 };
  aurora_shader     frag      = { 0 };
  aurora_pipeline   pipeline  = { 0 };
  aurora_frame_ring frames    = { 0 };

  u32*  vert_data = NULL;
  u32*  frag_data = NULL;
  usize vert_size = 0;
  usize frag_size = 0;

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    fprintf(stderr, "Failed to initialize SDL: %s\n", SDL_GetError());
    goto RET;
  }

  win = SDL_CreateWindow("Testbed", 800, 600, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
  if (!win) {
    fprintf(stderr, "Failed to open window: %s\n", SDL_GetError());
    goto RET;
  }

  aurora_device_create_info dev_ci = {
    .app_name           = "Testbed",
    .app_version        = 0,
    .enable_validation  = true,
    .want_multisampling = false,
    .window             = win,
  };

  if (aurora_device_init(&dev, &dev_ci)) {
    fprintf(stderr, "Device creation failed\n");
    goto RET;
  }

  aurora_swapchain_create_info swp_ci = {
    .extent        = query_win_size(&dev),
    .present_mode  = VK_PRESENT_MODE_FIFO_KHR,
    .image_count   = dev.swap_chain_image_count,
    .old_swapchain = VK_NULL_HANDLE,
  };

  if (aurora_swapchain_init(&dev, &swp_ci, &swapchain)) {
    fprintf(stderr, "Swapchain creation failed\n");
    goto RET;
  }

  if (read_file("build/test.vert.spv", &vert_data, &vert_size) != 0) {
    fprintf(stderr, "Failed to read vertex shader\n");
    goto RET;
  }
  if (read_file("build/test.frag.spv", &frag_data, &frag_size) != 0) {
    fprintf(stderr, "Failed to read fragment shader\n");
    goto RET;
  }

  if (aurora_shader_init(&dev, vert_data, vert_size, &vert)) {
    fprintf(stderr, "Failed to create vertex shader module\n");
    goto RET;
  }
  if (aurora_shader_init(&dev, frag_data, frag_size, &frag)) {
    fprintf(stderr, "Failed to create fragment shader module\n");
    goto RET;
  }

  aurora_pipeline_desc pipeline_desc = aurora_pipeline_desc_defaults();
  pipeline_desc.vertex_shader        = &vert;
  pipeline_desc.fragment_shader      = &frag;
  pipeline_desc.color_formats        = &swapchain.image_format;
  pipeline_desc.color_format_count   = 1;

  if (aurora_pipeline_create(&dev, NULL, &pipeline_desc, &pipeline)) {
    fprintf(stderr, "Pipeline creation failed\n");
    goto RET;
  }

  if (aurora_frame_ring_create(&dev, &swapchain, g_frames_in_flight, &frames)) {
    fprintf(stderr, "Frame ring creation failed\n");
    goto RET;
  }

  bool running = true;
  while (running) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if ((ev.type == SDL_EVENT_QUIT) || (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE)) running = false;
    }

    aurora_frame* frame = aurora_frame_ring_begin(&frames);

    u32      image_index = 0;
    VkResult acquire_res = vkAcquireNextImageKHR(dev.device, swapchain.swapchain, UINT64_MAX, frame->image_available, VK_NULL_HANDLE, &image_index);

    if (acquire_res == VK_ERROR_OUT_OF_DATE_KHR) {
      aurora_swapchain_recreate(query_win_size(&dev), &swapchain);
      continue;
    }

    record_frame(frame, &swapchain, &pipeline, image_index);
    submit_and_present(&dev, &swapchain, frame, image_index);

    aurora_frame_ring_advance(&frames);
  }

RET:
  aurora_frame_ring_free(&frames);
  aurora_pipeline_free(&pipeline);
  aurora_shader_free(&vert);
  aurora_shader_free(&frag);
  free(vert_data);
  free(frag_data);
  aurora_swapchain_free(&swapchain);
  aurora_device_free(&dev);
  if (win) SDL_DestroyWindow(win);
  SDL_Quit();

  return 0;
}
