#include "../inc/shader.h"

#include "../inc/device.h"

aurora_err
aurora_shader_init(struct aurora_device* dev, const u32* code, usize code_size, aurora_shader* dst)
{
  const VkShaderModuleCreateInfo info = {
    .sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
    .codeSize = code_size,
    .pCode    = code,
  };

  dst->dev = dev;
  if (vkCreateShaderModule(dev->device, &info, NULL, &dst->module) != VK_SUCCESS) return -1;

  return AURORA_OK;
}

void
aurora_shader_free(aurora_shader* shader)
{
  if (!shader) return;

  vkDestroyShaderModule(shader->dev->device, shader->module, NULL);
}
