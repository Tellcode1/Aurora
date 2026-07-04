#ifndef AURORA_GPU_MEMORY_H
#define AURORA_GPU_MEMORY_H

#include "device.h"
#include "std.h"

#include <vulkan/vulkan.h>

typedef enum aurora_memory_usage {
  AURORA_MEMORY_USAGE_GPU_ONLY,   // not host visible
  AURORA_MEMORY_USAGE_CPU_TO_GPU, // host visible + GPU local/near GPU (ReBAR).
  AURORA_MEMORY_USAGE_GPU_TO_CPU, // host visible + near CPU
} aurora_memory_usage;

// Not always a handle!
// Mostly describes suballocations
typedef struct aurora_memory {
  aurora_device* device;
  VkDeviceMemory vk_memory;
  usize          offset;
  usize          size;
  usize          alignment;
  void*          mapped_ptr; // NULL if not host visible, correctly offset
  u32            memory_type_index;
  bool           dedicated;
  void*          _internal;
} aurora_memory;

/* Opaque. */
typedef struct aurora_allocator aurora_allocator;

aurora_err aurora_allocator_init(aurora_device* device, aurora_allocator** out);
void       aurora_allocator_free(aurora_allocator* allocator);

/* Ensure size, alignment and memory_type_bits come from vulkan and not your ass */
aurora_err
aurora_memory_alloc(aurora_allocator* allocator, usize size, usize alignment, u32 memory_type_bits, aurora_memory_usage usage, aurora_memory* dst);

/* Free the suballocation */
void aurora_memory_free(aurora_memory* mem);

VkDeviceMemory aurora_memory_handle(const aurora_memory* mem);
usize          aurora_memory_offset(const aurora_memory* mem);
void*          aurora_memory_mapped_ptr(const aurora_memory* mem);

typedef struct aurora_memory_stats {
  usize total_reserved; // bytes actually allocated
  usize total_used;     // bytes currently handed out to callers
  u32   page_count;
  u32   allocation_count;
} aurora_memory_stats;

void aurora_allocator_get_stats(const aurora_allocator* allocator, aurora_memory_stats* out);

#endif // AURORA_GPU_MEMORY_H