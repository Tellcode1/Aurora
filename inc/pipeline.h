#ifndef AURORA_PIPELINE_H
#define AURORA_PIPELINE_H

#include "device.h"
#include "shader.h"
#include "std.h"

#include <vulkan/vulkan.h>

typedef struct aurora_pipeline_cache {
  VkPipelineCache handle;
  aurora_device*  device;
} aurora_pipeline_cache;

aurora_err aurora_pipeline_cache_create(aurora_device* dev, const char* load_path, aurora_pipeline_cache* dst);
aurora_err aurora_pipeline_cache_save(const aurora_pipeline_cache* cache, const char* path);
void       aurora_pipeline_cache_free(aurora_pipeline_cache* cache);

typedef struct aurora_pipeline {
  VkPipeline       handle;
  VkPipelineLayout layout;
  aurora_device*   device;
} aurora_pipeline;

typedef struct aurora_pipeline_desc {
  aurora_shader* vertex_shader;
  aurora_shader* fragment_shader;

  const VkVertexInputBindingDescription*   vertex_bindings;
  u32                                      vertex_binding_count;
  const VkVertexInputAttributeDescription* vertex_attributes;
  u32                                      vertex_attribute_count;

  VkPrimitiveTopology topology;
  VkPolygonMode       polygon_mode;
  VkCullModeFlags     cull_mode;
  VkFrontFace         front_face;

  VkBool32    depth_test;
  VkBool32    depth_write;
  VkCompareOp depth_compare;

  VkBool32 blend_enable;

  const VkFormat* color_formats;
  u32             color_format_count;
  VkFormat        depth_format; // VK_FORMAT_UNDEFINED if this pipeline doesn't write depth

  const VkDescriptorSetLayout* set_layouts;
  u32                          set_layout_count;
  const VkPushConstantRange*   push_constant_ranges;
  u32                          push_constant_range_count;
} aurora_pipeline_desc;

// opaque triangle list, depth tested, backface culling, no blending.
// override whichever fields your pipeline needs to differ from that.
aurora_pipeline_desc aurora_pipeline_desc_defaults(void);

// cache may be NULL.
aurora_err aurora_pipeline_create(aurora_device* dev, const aurora_pipeline_cache* cache, const aurora_pipeline_desc* desc, aurora_pipeline* dst);
void       aurora_pipeline_free(aurora_pipeline* pipeline);

#endif // AURORA_PIPELINE_H