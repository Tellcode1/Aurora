#include "../inc/pipeline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

aurora_err
aurora_pipeline_cache_create(aurora_device* dev, const char* load_path, aurora_pipeline_cache* dst)
{
  if (!dev) return -1;
  memset(dst, 0, sizeof(*dst));

  void* initial_data = NULL;
  usize initial_size = 0;

  if (load_path) {
    FILE* f = fopen(load_path, "rb");
    if (f) {
      fseek(f, 0, SEEK_END);
      long size = ftell(f);
      fseek(f, 0, SEEK_SET);

      if (size > 0) {
        initial_data = malloc((usize)size);
        if (fread(initial_data, 1, (usize)size, f) == (usize)size) {
          initial_size = (usize)size;
        } else {
          free(initial_data);
          initial_data = NULL;
        }
      }
      fclose(f);
    }
    /* failed. just make a new pipeline cache. */
  }

  VkPipelineCacheCreateInfo ci = { 0 };
  ci.sType                     = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  ci.initialDataSize           = initial_size;
  ci.pInitialData              = initial_data;

  VkResult res = vkCreatePipelineCache(dev->device, &ci, NULL, &dst->handle);
  free(initial_data);

  if (res != VK_SUCCESS) return -1;

  dst->device = dev;
  return AURORA_OK;
}

aurora_err
aurora_pipeline_cache_save(const aurora_pipeline_cache* cache, const char* path)
{
  if (!cache || !cache->handle || !path) return -1;

  usize size = 0;
  if (vkGetPipelineCacheData(cache->device->device, cache->handle, &size, NULL) != VK_SUCCESS || size == 0) return -1;

  void* data = malloc(size);
  if (vkGetPipelineCacheData(cache->device->device, cache->handle, &size, data) != VK_SUCCESS) {
    free(data);
    return -1;
  }

  FILE* f = fopen(path, "wb");
  if (!f) {
    free(data);
    return -1;
  }
  usize written = fwrite(data, 1, size, f);
  fclose(f);
  free(data);

  return written == size ? AURORA_OK : -1;
}

void
aurora_pipeline_cache_free(aurora_pipeline_cache* cache)
{
  if (!cache || !cache->device) return;
  if (cache->handle) vkDestroyPipelineCache(cache->device->device, cache->handle, NULL);
  memset(cache, 0, sizeof(*cache));
}

aurora_pipeline_desc
aurora_pipeline_desc_defaults(void)
{
  aurora_pipeline_desc desc = { 0 };

  desc.topology     = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  desc.polygon_mode = VK_POLYGON_MODE_FILL;
  desc.cull_mode    = VK_CULL_MODE_BACK_BIT;
  desc.front_face   = VK_FRONT_FACE_COUNTER_CLOCKWISE;

  desc.depth_test    = VK_TRUE;
  desc.depth_write   = VK_TRUE;
  desc.depth_compare = VK_COMPARE_OP_LESS;

  desc.blend_enable = VK_FALSE;
  desc.depth_format = VK_FORMAT_UNDEFINED;

  return desc;
}

aurora_err
aurora_pipeline_create(aurora_device* dev, const aurora_pipeline_cache* cache, const aurora_pipeline_desc* desc, aurora_pipeline* dst)
{
  if (!dev || !desc || !dst) return -1;
  if (!desc->vertex_shader || !desc->fragment_shader) return -1;
  if (desc->color_format_count == 0 && desc->depth_format == VK_FORMAT_UNDEFINED) return -1;

  memset(dst, 0, sizeof(*dst));

  VkPipelineShaderStageCreateInfo stages[2] = { 0 };
  stages[0].sType                           = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage                           = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module                          = desc->vertex_shader->module;
  stages[0].pName                           = "main";

  stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = desc->fragment_shader->module;
  stages[1].pName  = "main";

  // ---- vertex input ----
  VkPipelineVertexInputStateCreateInfo vertex_input = { 0 };
  vertex_input.sType                                = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vertex_input.vertexBindingDescriptionCount        = desc->vertex_binding_count;
  vertex_input.pVertexBindingDescriptions           = desc->vertex_bindings;
  vertex_input.vertexAttributeDescriptionCount      = desc->vertex_attribute_count;
  vertex_input.pVertexAttributeDescriptions         = desc->vertex_attributes;

  // ---- input assembly ----
  VkPipelineInputAssemblyStateCreateInfo input_assembly = { 0 };
  input_assembly.sType                                  = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  input_assembly.topology                               = desc->topology;

  // ---- viewport/scissor: always dynamic, so pipelines never depend on window size ----
  VkPipelineViewportStateCreateInfo viewport_state = { 0 };
  viewport_state.sType                             = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport_state.viewportCount                     = 1;
  viewport_state.scissorCount                      = 1;

  // ---- rasterization ----
  VkPipelineRasterizationStateCreateInfo raster = { 0 };
  raster.sType                                  = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode                            = desc->polygon_mode;
  raster.cullMode                               = desc->cull_mode;
  raster.frontFace                              = desc->front_face;
  raster.lineWidth                              = 1.0F;

  VkPipelineMultisampleStateCreateInfo multisample = { 0 };
  multisample.sType                                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  multisample.rasterizationSamples                 = (VkSampleCountFlagBits)dev->samples;
  multisample.sampleShadingEnable                  = dev->supports_multisampling ? VK_TRUE : VK_FALSE;
  multisample.minSampleShading                     = dev->supports_multisampling ? 0.2F : 1.0F;

  VkPipelineDepthStencilStateCreateInfo depth_stencil = { 0 };
  depth_stencil.sType                                 = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  depth_stencil.depthTestEnable                       = desc->depth_test;
  depth_stencil.depthWriteEnable                      = desc->depth_write;
  depth_stencil.depthCompareOp                        = desc->depth_compare;

  VkPipelineColorBlendAttachmentState blend_attachments[8];
  u32                                 blend_count = desc->color_format_count < 8 ? desc->color_format_count : 8;

  for (u32 i = 0; i < blend_count; i++) {
    VkPipelineColorBlendAttachmentState* b = &blend_attachments[i];
    memset(b, 0, sizeof(*b));

    b->colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    b->blendEnable    = desc->blend_enable;

    if (desc->blend_enable) {
      b->srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      b->dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      b->colorBlendOp        = VK_BLEND_OP_ADD;
      b->srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      b->dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
      b->alphaBlendOp        = VK_BLEND_OP_ADD;
    }
  }

  VkPipelineColorBlendStateCreateInfo color_blend = { 0 };
  color_blend.sType                               = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  color_blend.attachmentCount                     = blend_count;
  color_blend.pAttachments                        = blend_attachments;

  VkDynamicState                   dynamic_states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
  VkPipelineDynamicStateCreateInfo dynamic_state    = { 0 };
  dynamic_state.sType                               = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic_state.dynamicStateCount                   = 2;
  dynamic_state.pDynamicStates                      = dynamic_states;

  VkPipelineRenderingCreateInfo rendering_ci = { 0 };
  rendering_ci.sType                         = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering_ci.colorAttachmentCount          = desc->color_format_count;
  rendering_ci.pColorAttachmentFormats       = desc->color_formats;
  rendering_ci.depthAttachmentFormat         = desc->depth_format;

  VkPipelineLayoutCreateInfo layout_ci = { 0 };
  layout_ci.sType                      = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout_ci.setLayoutCount             = desc->set_layout_count;
  layout_ci.pSetLayouts                = desc->set_layouts;
  layout_ci.pushConstantRangeCount     = desc->push_constant_range_count;
  layout_ci.pPushConstantRanges        = desc->push_constant_ranges;

  if (vkCreatePipelineLayout(dev->device, &layout_ci, NULL, &dst->layout) != VK_SUCCESS) return -1;

  VkGraphicsPipelineCreateInfo pipeline_ci = { 0 };
  pipeline_ci.sType                        = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  pipeline_ci.pNext                        = &rendering_ci;
  pipeline_ci.stageCount                   = 2;
  pipeline_ci.pStages                      = stages;
  pipeline_ci.pVertexInputState            = &vertex_input;
  pipeline_ci.pInputAssemblyState          = &input_assembly;
  pipeline_ci.pViewportState               = &viewport_state;
  pipeline_ci.pRasterizationState          = &raster;
  pipeline_ci.pMultisampleState            = &multisample;
  pipeline_ci.pDepthStencilState           = &depth_stencil;
  pipeline_ci.pColorBlendState             = &color_blend;
  pipeline_ci.pDynamicState                = &dynamic_state;
  pipeline_ci.layout                       = dst->layout;
  pipeline_ci.renderPass                   = VK_NULL_HANDLE; // we use dynamic rendering
  pipeline_ci.subpass                      = 0;

  VkPipelineCache cache_handle = cache ? cache->handle : VK_NULL_HANDLE;

  if (vkCreateGraphicsPipelines(dev->device, cache_handle, 1, &pipeline_ci, NULL, &dst->handle) != VK_SUCCESS) {
    vkDestroyPipelineLayout(dev->device, dst->layout, NULL);
    dst->layout = VK_NULL_HANDLE;
    return -1;
  }

  dst->device = dev;
  return AURORA_OK;
}

void
aurora_pipeline_free(aurora_pipeline* pipeline)
{
  if (!pipeline || !pipeline->device) return;
  if (pipeline->handle) vkDestroyPipeline(pipeline->device->device, pipeline->handle, NULL);
  if (pipeline->layout) vkDestroyPipelineLayout(pipeline->device->device, pipeline->layout, NULL);
  memset(pipeline, 0, sizeof(*pipeline));
}