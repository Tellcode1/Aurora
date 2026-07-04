#ifndef AURORA_BUFFER_H
#define AURORA_BUFFER_H

#include "device.h"
#include "memory.h"
#include "std.h"

#include <vulkan/vulkan.h>

typedef enum aurora_buffer_type_bits {
  AURORA_BUFFER_TYPE_VERTEX   = 1 << 0,
  AURORA_BUFFER_TYPE_INDEX    = 1 << 1,
  AURORA_BUFFER_TYPE_UNIFORM  = 1 << 2,
  AURORA_BUFFER_TYPE_STORAGE  = 1 << 3,
  AURORA_BUFFER_TYPE_INDIRECT = 1 << 4,
} aurora_buffer_type_bits;
typedef u32 aurora_buffer_type;

typedef struct aurora_buffer {
  VkBuffer           handle;
  usize              size;   /* Excludes the alignment bytes. Actual size of buffer is align_up(size, align) */
  usize              offset; /* Offset in the memory */
  usize              alignment;
  aurora_buffer_type type;
  aurora_memory*     memory;
  aurora_device*     device;
} aurora_buffer;

aurora_err aurora_buffer_init(aurora_device* device, usize size, usize alignment, uint32_t usage, aurora_buffer* dst);
void       aurora_buffer_free(aurora_buffer* buffer);

/**
 * Write to the buffer.
 * This either goes thru the PCIe bus (for host visible memories)
 * or a staging buffer is needed.
 */
aurora_err aurora_buffer_write(aurora_buffer* buffer, usize size, void* data, usize offset);
aurora_err aurora_buffer_readback_blocking(const aurora_buffer* buffer, void* dst, usize dst_size);

aurora_err aurora_buffer_bind_to_memory(aurora_memory* mem, usize offset, aurora_buffer* buffer);

usize    aurora_buffer_get_size(const aurora_buffer* buffer);
usize    aurora_buffer_get_offset(const aurora_buffer* buffer);
bool     aurora_buffer_is_bound(const aurora_buffer* buffer);
VkBuffer aurora_buffer_get_handle(const aurora_buffer* buffer);

#endif // AURORA_BUFFER_H