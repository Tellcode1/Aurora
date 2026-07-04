#include "../inc/buffer.h"

#include <string.h>

static VkBufferUsageFlags
buffer_type_to_usage(aurora_buffer_type type)
{
  // transfer src/dst always on so write()/readback_blocking() can stage
  VkBufferUsageFlags flags = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

  if (type & AURORA_BUFFER_TYPE_VERTEX) flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  if (type & AURORA_BUFFER_TYPE_INDEX) flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  if (type & AURORA_BUFFER_TYPE_UNIFORM) flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  if (type & AURORA_BUFFER_TYPE_STORAGE) flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  if (type & AURORA_BUFFER_TYPE_INDIRECT) flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;

  return flags;
}

static bool
find_memory_type(VkPhysicalDevice phys, u32 type_bits, VkMemoryPropertyFlags want, u32* out)
{
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(phys, &props);

  for (u32 i = 0; i < props.memoryTypeCount; i++) {
    if ((type_bits & (1U << i)) && (props.memoryTypes[i].propertyFlags & want) == want) {
      *out = i;
      return true;
    }
  }
  return false;
}

static aurora_err
staged_copy(aurora_device* device, VkBuffer target, usize target_offset, void* host_ptr, usize size, bool to_target)
{
  VkBufferCreateInfo buf_ci = { 0 };
  buf_ci.sType              = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buf_ci.size               = size;
  buf_ci.usage              = to_target ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  buf_ci.sharingMode        = VK_SHARING_MODE_EXCLUSIVE;

  VkBuffer staging;
  if (vkCreateBuffer(device->device, &buf_ci, NULL, &staging) != VK_SUCCESS) return -1;

  VkMemoryRequirements reqs;
  vkGetBufferMemoryRequirements(device->device, staging, &reqs);

  u32 mem_type;
  if (!find_memory_type(
          device->phys_device, reqs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &mem_type)) {
    vkDestroyBuffer(device->device, staging, NULL);
    return -1;
  }

  VkMemoryAllocateInfo alloc_info = { 0 };
  alloc_info.sType                = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  alloc_info.allocationSize       = reqs.size;
  alloc_info.memoryTypeIndex      = mem_type;

  VkDeviceMemory staging_mem;
  if (vkAllocateMemory(device->device, &alloc_info, NULL, &staging_mem) != VK_SUCCESS) {
    vkDestroyBuffer(device->device, staging, NULL);
    return -1;
  }
  vkBindBufferMemory(device->device, staging, staging_mem, 0);

  if (to_target) {
    void* mapped;
    vkMapMemory(device->device, staging_mem, 0, size, 0, &mapped);
    memcpy(mapped, host_ptr, size);
    vkUnmapMemory(device->device, staging_mem);
  }

  VkCommandPoolCreateInfo pool_ci = { 0 };
  pool_ci.sType                   = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pool_ci.flags                   = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pool_ci.queueFamilyIndex        = device->transfer_queue_index;

  VkCommandPool pool;
  if (vkCreateCommandPool(device->device, &pool_ci, NULL, &pool) != VK_SUCCESS) {
    vkFreeMemory(device->device, staging_mem, NULL);
    vkDestroyBuffer(device->device, staging, NULL);
    return -1;
  }

  VkCommandBufferAllocateInfo cb_ai = { 0 };
  cb_ai.sType                       = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cb_ai.commandPool                 = pool;
  cb_ai.level                       = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cb_ai.commandBufferCount          = 1;

  VkCommandBuffer cmd;
  vkAllocateCommandBuffers(device->device, &cb_ai, &cmd);

  VkCommandBufferBeginInfo begin_info = { 0 };
  begin_info.sType                    = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin_info.flags                    = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cmd, &begin_info);

  VkBufferCopy region = { 0 };
  region.size         = size;
  if (to_target) {
    region.srcOffset = 0;
    region.dstOffset = target_offset;
    vkCmdCopyBuffer(cmd, staging, target, 1, &region);
  } else {
    region.srcOffset = target_offset;
    region.dstOffset = 0;
    vkCmdCopyBuffer(cmd, target, staging, 1, &region);
  }

  vkEndCommandBuffer(cmd);

  VkSubmitInfo submit       = { 0 };
  submit.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers    = &cmd;

  vkQueueSubmit(device->transfer_queue, 1, &submit, VK_NULL_HANDLE);
  vkQueueWaitIdle(device->transfer_queue); // blocking, as advertised

  if (!to_target) {
    void* mapped;
    vkMapMemory(device->device, staging_mem, 0, size, 0, &mapped);
    memcpy(host_ptr, mapped, size);
    vkUnmapMemory(device->device, staging_mem);
  }

  vkFreeCommandBuffers(device->device, pool, 1, &cmd);
  vkDestroyCommandPool(device->device, pool, NULL);
  vkFreeMemory(device->device, staging_mem, NULL);
  vkDestroyBuffer(device->device, staging, NULL);

  return AURORA_OK;
}

aurora_err
aurora_buffer_init(aurora_device* device, usize size, usize alignment, uint32_t usage, aurora_buffer* dst)
{
  memset(dst, 0, sizeof(*dst));
  if (!device || !dst || size == 0) return -1;

  VkBufferCreateInfo ci = { 0 };
  ci.sType              = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  ci.size               = size;
  ci.usage              = buffer_type_to_usage((aurora_buffer_type)usage);
  ci.sharingMode        = VK_SHARING_MODE_EXCLUSIVE;

  VkBuffer handle;
  if (vkCreateBuffer(device->device, &ci, NULL, &handle) != VK_SUCCESS) return -1;

  VkMemoryRequirements reqs;
  vkGetBufferMemoryRequirements(device->device, handle, &reqs);

  /* whichever alignment's higher. This check is crucial. */
  usize real_alignment = alignment > (usize)reqs.alignment ? alignment : (usize)reqs.alignment;

  dst->handle    = handle;
  dst->size      = size;
  dst->offset    = 0;
  dst->alignment = real_alignment;
  dst->type      = (aurora_buffer_type)usage;
  dst->memory    = NULL;
  dst->device    = device;

  return AURORA_OK;
}

void
aurora_buffer_free(aurora_buffer* buffer)
{
  if (!buffer || !buffer->device) return;
  if (buffer->handle) vkDestroyBuffer(buffer->device->device, buffer->handle, NULL);

  memset(buffer, 0, sizeof(*buffer));
}

aurora_err
aurora_buffer_bind_to_memory(aurora_memory* mem, usize offset, aurora_buffer* buffer)
{
  if (!mem || !buffer || !buffer->handle || !buffer->device) return -1;

  VkResult res = vkBindBufferMemory(buffer->device->device, buffer->handle, aurora_memory_handle(mem), aurora_memory_offset(mem) + offset);
  if (res != VK_SUCCESS) return -1;

  buffer->memory = mem;
  buffer->offset = offset;
  return AURORA_OK;
}

aurora_err
aurora_buffer_write(aurora_buffer* buffer, usize size, void* data, usize offset)
{
  if (!buffer || !buffer->memory || !data) return -1;
  if (offset + size > buffer->size) return -1;

  void* mapped_base = aurora_memory_mapped_ptr(buffer->memory);
  if (mapped_base) {
    memcpy((u8*)mapped_base + buffer->offset + offset, data, size);

    return AURORA_OK;
  }

  return staged_copy(buffer->device, buffer->handle, buffer->offset + offset, data, size, true);
}

aurora_err
aurora_buffer_readback_blocking(const aurora_buffer* buffer, void* dst, usize dst_size)
{
  if (!buffer || !buffer->memory || !dst) return -1;
  if (dst_size > buffer->size) return -1;

  void* mapped_base = aurora_memory_mapped_ptr(buffer->memory);
  if (mapped_base) {
    memcpy(dst, (u8*)mapped_base + buffer->offset, dst_size);
    return AURORA_OK;
  }

  return staged_copy(buffer->device, buffer->handle, buffer->offset, dst, dst_size, false);
}

usize
aurora_buffer_get_size(const aurora_buffer* buffer)
{ return buffer ? buffer->size : 0; }

usize
aurora_buffer_get_offset(const aurora_buffer* buffer)
{ return buffer ? buffer->offset : 0; }

bool
aurora_buffer_is_bound(const aurora_buffer* buffer)
{ return buffer && buffer->memory != NULL; }

VkBuffer
aurora_buffer_get_handle(const aurora_buffer* buffer)
{ return buffer ? buffer->handle : VK_NULL_HANDLE; }