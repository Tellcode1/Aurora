#ifndef AURORA_SHADER_H
#define AURORA_SHADER_H

#include "std.h"

#include <vulkan/vulkan.h>

struct aurora_device;

typedef struct aurora_shader {
  struct aurora_device* dev;
  VkShaderModule        module;
} aurora_shader;

aurora_err aurora_shader_init(struct aurora_device* dev, const u32* code, usize code_size, aurora_shader* dst);
void       aurora_shader_free(aurora_shader* shader);

#endif // AURORA_SHADER_H
