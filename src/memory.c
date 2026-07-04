#include "../inc/memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_SIZE_DEFAULT (128ULL * 1024)

/* If size is greater than this, return a dedicated allocation */
#define ALLOCATION_SIZE_THRESHOLD (32ULL * 1024)

typedef struct mem_block {
  usize                      offset;
  usize                      size;
  bool                       is_free;
  struct aurora_memory_page* page;
  struct mem_block*          prev;
  struct mem_block*          next;
} mem_block;

typedef struct aurora_memory_page {
  VkDeviceMemory             vk_memory;
  usize                      size;
  usize                      free_bytes;
  void*                      mapped_ptr;
  u32                        memory_type_index;
  mem_block*                 blocks;
  aurora_allocator*          allocator;
  struct aurora_memory_page* next;
} aurora_memory_page;

typedef struct dedicated_alloc {
  VkDeviceMemory          vk_memory;
  void*                   mapped_ptr;
  usize                   size;
  struct dedicated_alloc* next;
} dedicated_alloc;

struct aurora_allocator {
  aurora_device*      device;
  aurora_memory_page* pages[VK_MAX_MEMORY_TYPES];
  dedicated_alloc*    dedicated;
  usize               page_size;
  usize               dedicated_threshold;
  u32                 page_count;
  u32                 allocation_count;
};

static usize
align_up(usize v, usize a)
{
  if (a == 0) return v;
  return (v + (a - 1)) & ~(a - 1);
}

static bool
find_memory_type_index(VkPhysicalDevice phys, u32 type_bits, VkMemoryPropertyFlags want, u32* out)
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

static bool
memory_type_is_host_visible(VkPhysicalDevice phys, u32 type_index)
{
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(phys, &props);

  return (props.memoryTypes[type_index].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
}

static mem_block*
find_free_block(aurora_memory_page* page, usize size, usize alignment, usize* out_aligned_offset)
{
  for (mem_block* b = page->blocks; b; b = b->next) {
    if (!b->is_free) continue;

    usize aligned = align_up(b->offset, alignment);
    if (aligned + size <= b->offset + b->size) {
      *out_aligned_offset = aligned;
      return b;
    }
  }
  return NULL;
}

static void
split_block(aurora_memory_page* page, mem_block* b, usize aligned_offset, usize size)
{
  usize block_end = b->offset + b->size;
  usize used_end  = aligned_offset + size;
  usize consumed  = used_end - b->offset;
  usize remainder = block_end - used_end;

  b->is_free = false;
  b->size    = consumed;
  page->free_bytes -= consumed;

  if (remainder > 0) {
    mem_block* rem = malloc(sizeof(mem_block));

    rem->offset  = used_end;
    rem->size    = remainder;
    rem->is_free = true;
    rem->page    = page;
    rem->prev    = b;
    rem->next    = b->next;

    if (b->next) b->next->prev = rem;
    b->next = rem;
  }
}

static mem_block*
coalesce(mem_block* b)
{
  if (b->next && b->next->is_free) {
    mem_block* n = b->next;
    b->size += n->size;
    b->next = n->next;
    if (n->next) n->next->prev = b;
    free(n);
  }
  if (b->prev && b->prev->is_free) {
    mem_block* p = b->prev;
    p->size += b->size;
    p->next = b->next;
    if (b->next) b->next->prev = p;
    free(b);
    b = p;
  }
  return b;
}

static aurora_memory_page*
create_page(aurora_allocator* allocator, u32 type_index, usize min_size)
{
  usize page_size = min_size > allocator->page_size ? min_size : allocator->page_size;

  VkMemoryAllocateInfo ai = { 0 };
  ai.sType                = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocationSize       = page_size;
  ai.memoryTypeIndex      = type_index;

  VkDeviceMemory vk_mem;
  if (vkAllocateMemory(allocator->device->device, &ai, NULL, &vk_mem) != VK_SUCCESS) return NULL;

  void* mapped = NULL;
  if (memory_type_is_host_visible(allocator->device->phys_device, type_index)) {
    if (vkMapMemory(allocator->device->device, vk_mem, 0, page_size, 0, &mapped) != VK_SUCCESS) {
      vkFreeMemory(allocator->device->device, vk_mem, NULL);
      return NULL;
    }
  }

  aurora_memory_page* page = malloc(sizeof(aurora_memory_page));

  page->vk_memory         = vk_mem;
  page->size              = page_size;
  page->free_bytes        = page_size;
  page->mapped_ptr        = mapped;
  page->memory_type_index = type_index;
  page->allocator         = allocator;

  mem_block* block = malloc(sizeof(mem_block));

  block->offset  = 0;
  block->size    = page_size;
  block->is_free = true;
  block->page    = page;
  block->prev    = NULL;
  block->next    = NULL;

  page->blocks = block;
  page->next   = allocator->pages[type_index];

  allocator->pages[type_index] = page;
  allocator->page_count++;

  return page;
}

static void
destroy_page(aurora_allocator* allocator, aurora_memory_page* page)
{
  mem_block* b = page->blocks;
  while (b) {
    mem_block* next = b->next;
    free(b);
    b = next;
  }
  if (page->mapped_ptr) vkUnmapMemory(allocator->device->device, page->vk_memory);
  vkFreeMemory(allocator->device->device, page->vk_memory, NULL);
  free(page);
}

static void
maybe_reclaim_page(aurora_allocator* allocator, aurora_memory_page* page)
{
  if (!(page->blocks->is_free && page->blocks->next == NULL)) return;

  u32 type_index    = page->memory_type_index;
  u32 pages_of_type = 0;
  for (aurora_memory_page* p = allocator->pages[type_index]; p; p = p->next) pages_of_type++;
  if (pages_of_type <= 1) return;

  aurora_memory_page** link = &allocator->pages[type_index];
  while (*link != page) link = &(*link)->next;
  *link = page->next;

  destroy_page(allocator, page);
  allocator->page_count--;
}

static void
track_dedicated(aurora_allocator* allocator, VkDeviceMemory vk_mem, void* mapped, usize size)
{
  dedicated_alloc* node = malloc(sizeof(dedicated_alloc));
  node->vk_memory       = vk_mem;
  node->mapped_ptr      = mapped;
  node->size            = size;
  node->next            = allocator->dedicated;
  allocator->dedicated  = node;
}

static void
untrack_dedicated(aurora_allocator* allocator, VkDeviceMemory vk_mem)
{
  dedicated_alloc** link = &allocator->dedicated;
  while (*link) {
    if ((*link)->vk_memory == vk_mem) {
      dedicated_alloc* node = *link;
      *link                 = node->next;
      free(node);
      return;
    }
    link = &(*link)->next;
  }
}

static aurora_err
alloc_dedicated(aurora_allocator* allocator, usize size, u32 type_index, aurora_memory* dst)
{
  VkMemoryAllocateInfo ai = { 0 };
  ai.sType                = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocationSize       = size;
  ai.memoryTypeIndex      = type_index;

  VkDeviceMemory vk_mem;
  if (vkAllocateMemory(allocator->device->device, &ai, NULL, &vk_mem) != VK_SUCCESS) return -1;

  void* mapped = NULL;
  if (memory_type_is_host_visible(allocator->device->phys_device, type_index)) {
    if (vkMapMemory(allocator->device->device, vk_mem, 0, size, 0, &mapped) != VK_SUCCESS) {
      vkFreeMemory(allocator->device->device, vk_mem, NULL);
      return -1;
    }
  }

  track_dedicated(allocator, vk_mem, mapped, size);

  dst->device            = allocator->device;
  dst->vk_memory         = vk_mem;
  dst->offset            = 0;
  dst->size              = size;
  dst->alignment         = 0;
  dst->mapped_ptr        = mapped;
  dst->memory_type_index = type_index;
  dst->dedicated         = true;
  dst->_internal         = allocator;

  allocator->allocation_count++;
  return AURORA_OK;
}

static aurora_err
alloc_pooled(aurora_allocator* allocator, usize size, usize alignment, u32 type_index, aurora_memory* dst)
{
  usize               aligned_offset = 0;
  mem_block*          found          = NULL;
  aurora_memory_page* found_page     = NULL;

  for (aurora_memory_page* p = allocator->pages[type_index]; p; p = p->next) {
    mem_block* b = find_free_block(p, size, alignment, &aligned_offset);
    if (b) {
      found      = b;
      found_page = p;
      break;
    }
  }

  if (!found) {
    found_page = create_page(allocator, type_index, size);
    if (!found_page) return -1;

    found = find_free_block(found_page, size, alignment, &aligned_offset);
    if (!found) return -1; // alignment larger than a fresh page. Just fuck off...
  }

  split_block(found_page, found, aligned_offset, size);

  dst->device            = allocator->device;
  dst->vk_memory         = found_page->vk_memory;
  dst->offset            = aligned_offset;
  dst->size              = size;
  dst->alignment         = alignment;
  dst->mapped_ptr        = found_page->mapped_ptr ? (u8*)found_page->mapped_ptr + aligned_offset : NULL;
  dst->memory_type_index = type_index;
  dst->dedicated         = false;
  dst->_internal         = found;

  allocator->allocation_count++;
  return AURORA_OK;
}

aurora_err
aurora_allocator_init(aurora_device* device, aurora_allocator** out)
{
  if (!device || !out) return -1;

  aurora_allocator* allocator = calloc(1, sizeof(aurora_allocator));
  if (!allocator) return -1;

  allocator->device              = device;
  allocator->page_size           = PAGE_SIZE_DEFAULT;
  allocator->dedicated_threshold = ALLOCATION_SIZE_THRESHOLD;

  *out = allocator;
  return AURORA_OK;
}

void
aurora_allocator_free(aurora_allocator* allocator)
{
  if (!allocator) return;

#if AURORA_DEBUG_CHECKS_ENABLED
  if (allocator->allocation_count != 0) {
    fprintf(stderr, "[aurora_memory] destroying allocator with %u outstanding allocation(s)\n", allocator->allocation_count);
  }
#endif

  for (u32 t = 0; t < VK_MAX_MEMORY_TYPES; t++) {
    aurora_memory_page* page = allocator->pages[t];
    while (page) {
      aurora_memory_page* next = page->next;
      destroy_page(allocator, page);
      page = next;
    }
  }

  dedicated_alloc* d = allocator->dedicated;
  while (d) {
    dedicated_alloc* next = d->next;

    if (d->mapped_ptr) vkUnmapMemory(allocator->device->device, d->vk_memory);
    vkFreeMemory(allocator->device->device, d->vk_memory, NULL);

    free(d);
    d = next;
  }

  free(allocator);
}

aurora_err
aurora_memory_alloc(aurora_allocator* allocator, usize size, usize alignment, u32 memory_type_bits, aurora_memory_usage usage, aurora_memory* dst)
{
  memset(dst, 0, sizeof(*dst));
  if (!allocator || !dst || size == 0) return -1;

  VkMemoryPropertyFlags preferred;
  VkMemoryPropertyFlags fallback;
  switch (usage) {
    case AURORA_MEMORY_USAGE_GPU_ONLY:
      preferred = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
      fallback  = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
      break;
    case AURORA_MEMORY_USAGE_CPU_TO_GPU:
      preferred = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
      fallback  = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
      break;
    case AURORA_MEMORY_USAGE_GPU_TO_CPU:
      preferred = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
      fallback  = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
      break;
    default: return -1;
  }

  u32 type_index;
  if (!find_memory_type_index(allocator->device->phys_device, memory_type_bits, preferred, &type_index)
      && !find_memory_type_index(allocator->device->phys_device, memory_type_bits, fallback, &type_index)) {
    return -1;
  }

  if (size >= allocator->dedicated_threshold) { return alloc_dedicated(allocator, size, type_index, dst); }
  return alloc_pooled(allocator, size, alignment, type_index, dst);
}

void
aurora_memory_free(aurora_memory* mem)
{
  if (!mem || !mem->device) return;

  if (mem->dedicated) {
    aurora_allocator* allocator = (aurora_allocator*)mem->_internal;

    if (mem->mapped_ptr) vkUnmapMemory(mem->device->device, mem->vk_memory);
    vkFreeMemory(mem->device->device, mem->vk_memory, NULL);

    if (allocator) {
      untrack_dedicated(allocator, mem->vk_memory);
      allocator->allocation_count--;
    }

    memset(mem, 0, sizeof(*mem));
    return;
  }

  mem_block*          b         = (mem_block*)mem->_internal;
  aurora_memory_page* page      = b->page;
  aurora_allocator*   allocator = page->allocator;

  b->is_free = true;
  page->free_bytes += b->size;
  b = coalesce(b);

  maybe_reclaim_page(allocator, page);

  allocator->allocation_count--;
  memset(mem, 0, sizeof(*mem));
}

VkDeviceMemory
aurora_memory_handle(const aurora_memory* mem)
{ return mem ? mem->vk_memory : VK_NULL_HANDLE; }

usize
aurora_memory_offset(const aurora_memory* mem)
{ return mem ? mem->offset : 0; }

void*
aurora_memory_mapped_ptr(const aurora_memory* mem)
{ return mem ? mem->mapped_ptr : NULL; }

void
aurora_allocator_get_stats(const aurora_allocator* allocator, aurora_memory_stats* out)
{
  memset(out, 0, sizeof(*out));
  if (!allocator) return;

  out->allocation_count = allocator->allocation_count;
  out->page_count       = allocator->page_count;

  for (u32 t = 0; t < VK_MAX_MEMORY_TYPES; t++) {
    for (aurora_memory_page* p = allocator->pages[t]; p; p = p->next) {
      out->total_reserved += p->size;
      out->total_used += p->size - p->free_bytes;
    }
  }

  for (dedicated_alloc* d = allocator->dedicated; d; d = d->next) {
    out->total_reserved += d->size;
    out->total_used += d->size;
  }
}