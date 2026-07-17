#include "../inc/device.h"

#include <SDL3/SDL_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan_core.h>

#define AURORA_MAX_QUEUE_FAMILIES 8
#define AURORA_INVALID_FAMILY UINT32_MAX

static const char* g_validation_layer = "VK_LAYER_KHRONOS_validation";

static const char* g_required_device_extensions[] = {
  VK_KHR_SWAPCHAIN_EXTENSION_NAME,
  VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
  VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
};

static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT      severity,
    VkDebugUtilsMessageTypeFlagsEXT             type,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void*                                       user_data)
{
  (void)type;
  (void)user_data;
  if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) { fprintf(stderr, "[vulkan] %s\n", data->pMessage); }
  return VK_FALSE;
}

static VkResult
create_debug_messenger(VkInstance instance, VkDebugUtilsMessengerEXT* out)
{
  PFN_vkCreateDebugUtilsMessengerEXT fn = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
  if (!fn) return VK_ERROR_EXTENSION_NOT_PRESENT;

  VkDebugUtilsMessengerCreateInfoEXT ci = { 0 };
  ci.sType                              = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
  ci.messageSeverity                    = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
      | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  ci.messageType =
      VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
  ci.pfnUserCallback = debug_callback;

  return fn(instance, &ci, NULL, out);
}

static void
destroy_debug_messenger(VkInstance instance, VkDebugUtilsMessengerEXT messenger)
{
  if (!messenger) return;
  PFN_vkDestroyDebugUtilsMessengerEXT fn = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT");
  if (fn) fn(instance, messenger, NULL);
}

static bool
validation_layer_supported(void)
{
  u32 count = 0;
  vkEnumerateInstanceLayerProperties(&count, NULL);
  VkLayerProperties* layers = malloc(sizeof(VkLayerProperties) * count);
  vkEnumerateInstanceLayerProperties(&count, layers);

  bool found = false;
  for (u32 i = 0; i < count; i++) {
    if (strcmp(layers[i].layerName, g_validation_layer) == 0) {
      found = true;
      break;
    }
  }
  free(layers);
  return found;
}

static bool
create_instance(aurora_device* dev, const aurora_device_create_info* info)
{
  bool want_validation = info->enable_validation;
  bool have_validation = validation_layer_supported();

  if (want_validation && !have_validation) {
    fprintf(stderr, "[aurora] Validation layers requested but aren't installed. Continuing without them\n");
  }

  u32                sdl_ext_count  = 0;
  const char* const* sdl_extensions = SDL_Vulkan_GetInstanceExtensions(&sdl_ext_count);
  if (!sdl_extensions) return false;

  u32          ext_count  = sdl_ext_count;
  const char** extensions = (const char**)malloc(sizeof(const char*) * (sdl_ext_count + 1));

  memcpy((void*)extensions, (void*)sdl_extensions, sizeof(const char**) * sdl_ext_count);
  if (want_validation) extensions[ext_count++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;

  VkApplicationInfo app_info  = { 0 };
  app_info.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app_info.pApplicationName   = info->app_name ? info->app_name : "aurora";
  app_info.applicationVersion = info->app_version;
  app_info.pEngineName        = "aurora";
  app_info.engineVersion      = VK_MAKE_VERSION(1, 0, 0);
  app_info.apiVersion         = VK_API_VERSION_1_3;

  VkInstanceCreateInfo ci    = { 0 };
  ci.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ci.pApplicationInfo        = &app_info;
  ci.enabledExtensionCount   = ext_count;
  ci.ppEnabledExtensionNames = extensions;

  VkDebugUtilsMessengerCreateInfoEXT debug_ci = { 0 };
  if (want_validation && have_validation) {
    ci.enabledLayerCount   = 1;
    ci.ppEnabledLayerNames = &g_validation_layer;

    debug_ci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;

    debug_ci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT
        | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;

    debug_ci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
        | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;

    debug_ci.pfnUserCallback = debug_callback;

    ci.pNext = &debug_ci;
  }

  VkResult res = vkCreateInstance(&ci, NULL, &dev->instance);
  free((void*)extensions);
  if (res != VK_SUCCESS) return false;

  if (want_validation && have_validation) {
    if (create_debug_messenger(dev->instance, &dev->debug_messenger) != VK_SUCCESS) {
      fprintf(stderr, "[aurora] [vulkan] Failed to create debug messenger. Continuing\n");
      dev->debug_messenger = VK_NULL_HANDLE; // keep going without it
    }
  }
  return true;
}

typedef struct queue_families {
  u32 graphics;
  u32 present;
  u32 compute;
  u32 transfer;
  u32 graphics_and_compute;
} queue_families;

static queue_families
find_queue_families(VkPhysicalDevice phys, VkSurfaceKHR surface)
{
  queue_families qf = {
    .graphics             = AURORA_INVALID_FAMILY,
    .present              = AURORA_INVALID_FAMILY,
    .compute              = AURORA_INVALID_FAMILY,
    .transfer             = AURORA_INVALID_FAMILY,
    .graphics_and_compute = AURORA_INVALID_FAMILY,
  };

  u32 count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &count, NULL);
  if (count > AURORA_MAX_QUEUE_FAMILIES) count = AURORA_MAX_QUEUE_FAMILIES;
  VkQueueFamilyProperties props[AURORA_MAX_QUEUE_FAMILIES];
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &count, props);

  for (u32 i = 0; i < count; i++) {
    VkQueueFlags flags = props[i].queueFlags;

    if (qf.graphics == AURORA_INVALID_FAMILY && (flags & VK_QUEUE_GRAPHICS_BIT)) { qf.graphics = i; }

    if (flags & VK_QUEUE_GRAPHICS_BIT && flags & VK_QUEUE_COMPUTE_BIT && qf.graphics_and_compute == AURORA_INVALID_FAMILY) {
      qf.graphics_and_compute = i;
    }

    // prefer a dedicated compute queue (compute but not graphics)
    if ((flags & VK_QUEUE_COMPUTE_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT)) { qf.compute = i; }

    // prefer a dedicated transfer queue (transfer only, no graphics/compute)
    if ((flags & VK_QUEUE_TRANSFER_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT) && !(flags & VK_QUEUE_COMPUTE_BIT)) { qf.transfer = i; }

    VkBool32 present_support = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, surface, &present_support);
    if (present_support && qf.present == AURORA_INVALID_FAMILY) { qf.present = i; }
  }

  if (qf.compute == AURORA_INVALID_FAMILY) qf.compute = qf.graphics_and_compute;
  if (qf.transfer == AURORA_INVALID_FAMILY) qf.transfer = qf.graphics;

  return qf;
}

static bool
queue_families_complete(queue_families qf)
{
  return qf.graphics != AURORA_INVALID_FAMILY && qf.present != AURORA_INVALID_FAMILY && qf.compute != AURORA_INVALID_FAMILY
      && qf.transfer != AURORA_INVALID_FAMILY;
}

static bool
device_has_required_extensions(VkPhysicalDevice phys)
{
  u32 count = 0;
  vkEnumerateDeviceExtensionProperties(phys, NULL, &count, NULL);
  VkExtensionProperties* ext = malloc(sizeof(VkExtensionProperties) * count);
  vkEnumerateDeviceExtensionProperties(phys, NULL, &count, ext);

  for (u32 i = 0; i < AURORA_ARRLEN(g_required_device_extensions); i++) {
    bool found = false;
    for (u32 j = 0; j < count; j++) {
      if (strcmp(ext[j].extensionName, g_required_device_extensions[i]) == 0) {
        found = true;
        break;
      }
    }

    if (!found) {
      free(ext);
      return false;
    }
  }

  free(ext);
  return true;
}

static bool
device_supports_dynamic_rendering(VkPhysicalDevice phys)
{
  VkPhysicalDeviceSynchronization2Features sync2_feat = {
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES,
  };
  VkPhysicalDeviceDynamicRenderingFeatures dyn_feat = {
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES,
    .pNext = &sync2_feat,
  };
  VkPhysicalDeviceFeatures2 feat2 = {
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
    .pNext = &dyn_feat,
  };

  vkGetPhysicalDeviceFeatures2(phys, &feat2);
  return dyn_feat.dynamicRendering && sync2_feat.synchronization2;
}

static VkSampleCountFlagBits
max_usable_sample_count(VkPhysicalDeviceProperties props)
{
  VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
  if (counts & VK_SAMPLE_COUNT_64_BIT) return VK_SAMPLE_COUNT_64_BIT;
  if (counts & VK_SAMPLE_COUNT_32_BIT) return VK_SAMPLE_COUNT_32_BIT;
  if (counts & VK_SAMPLE_COUNT_16_BIT) return VK_SAMPLE_COUNT_16_BIT;
  if (counts & VK_SAMPLE_COUNT_8_BIT) return VK_SAMPLE_COUNT_8_BIT;
  if (counts & VK_SAMPLE_COUNT_4_BIT) return VK_SAMPLE_COUNT_4_BIT;
  if (counts & VK_SAMPLE_COUNT_2_BIT) return VK_SAMPLE_COUNT_2_BIT;
  return VK_SAMPLE_COUNT_1_BIT;
}

static bool
device_swapchain_adequate(VkPhysicalDevice phys, VkSurfaceKHR surface)
{
  u32 format_count       = 0;
  u32 present_mode_count = 0;

  vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &format_count, NULL);
  vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &present_mode_count, NULL);

  return format_count > 0 && present_mode_count > 0;
}

static bool
pick_physical_device(aurora_device* dev)
{
  u32 count = 0;
  vkEnumeratePhysicalDevices(dev->instance, &count, NULL);
  if (count == 0) return false;
  VkPhysicalDevice* devices = (VkPhysicalDevice*)malloc(sizeof(VkPhysicalDevice) * count);
  vkEnumeratePhysicalDevices(dev->instance, &count, devices);

  VkPhysicalDevice best       = VK_NULL_HANDLE;
  int              best_score = -1;

  for (u32 i = 0; i < count; i++) {
    VkPhysicalDevice phys = devices[i];

    if (!device_has_required_extensions(phys)) continue;
    if (!device_supports_dynamic_rendering(phys)) continue;
    if (!device_swapchain_adequate(phys, dev->surface)) continue;

    queue_families qf = find_queue_families(phys, dev->surface);
    if (!queue_families_complete(qf)) continue;

    VkPhysicalDeviceFeatures features;
    vkGetPhysicalDeviceFeatures(phys, &features);

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);

    int score = 0;
    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score += 1000;
    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score += 100;
    if (features.samplerAnisotropy) score += 10;
    score += (int)(max_usable_sample_count(props));

    if (score > best_score) {
      best_score = score;
      best       = phys;
    }
  }

  free((void*)devices);
  if (best == VK_NULL_HANDLE) return false;

  dev->phys_device = best;
  return true;
}

static void
query_swapchain_support(aurora_device* dev)
{
  VkSurfaceCapabilitiesKHR caps;
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dev->phys_device, dev->surface, &caps);

  u32 count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(dev->phys_device, dev->surface, &count, NULL);
  VkSurfaceFormatKHR* formats = malloc(sizeof(VkSurfaceFormatKHR) * count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(dev->phys_device, dev->surface, &count, formats);

  VkSurfaceFormatKHR chosen = formats[0];
  for (u32 i = 0; i < count; i++) {
    if ((formats[i].format == VK_FORMAT_B8G8R8A8_SRGB && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
        || (formats[i].format == VK_FORMAT_R8G8B8A8_SRGB && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)) {
      chosen = formats[i];
      break;
    }
  }
  free(formats);

  dev->swap_chain_image_format = chosen.format;
  dev->swap_chain_color_space  = (u32)chosen.colorSpace;

  u32 image_count = caps.minImageCount + 1;
  if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) { image_count = caps.maxImageCount; }
  dev->swap_chain_image_count = image_count;
}

static u32
push_unique(u32* arr, u32 count, u32 value)
{
  for (u32 i = 0; i < count; i++) {
    if (arr[i] == value) return count;
  }
  arr[count] = value;
  return count + 1;
}

static bool
create_logical_device(aurora_device* dev, const aurora_device_create_info* info, queue_families qf)
{
  u32 unique[5]    = { 0 };
  u32 unique_count = 0;
  unique_count     = push_unique(unique, unique_count, qf.graphics);
  unique_count     = push_unique(unique, unique_count, qf.present);
  unique_count     = push_unique(unique, unique_count, qf.compute);
  unique_count     = push_unique(unique, unique_count, qf.transfer);
  unique_count     = push_unique(unique, unique_count, qf.graphics_and_compute);

  f32                     priority     = 1.0F;
  VkDeviceQueueCreateInfo queue_cis[5] = { 0 };
  for (u32 i = 0; i < unique_count; i++) {
    queue_cis[i].sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_cis[i].queueFamilyIndex = unique[i];
    queue_cis[i].queueCount       = 1;
    queue_cis[i].pQueuePriorities = &priority;
  }

  VkPhysicalDeviceFeatures avail_features;
  vkGetPhysicalDeviceFeatures(dev->phys_device, &avail_features);

  VkPhysicalDeviceFeatures enable_features = { 0 };
  enable_features.samplerAnisotropy        = avail_features.samplerAnisotropy;
  enable_features.sampleRateShading        = avail_features.sampleRateShading;

  VkPhysicalDeviceSynchronization2Features sync2_enable = {
    .sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES,
    .synchronization2 = VK_TRUE,
  };
  VkPhysicalDeviceDynamicRenderingFeatures dyn_enable = {
    .sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES,
    .pNext            = &sync2_enable,
    .dynamicRendering = VK_TRUE,
  };

  VkDeviceCreateInfo ci      = { 0 };
  ci.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  ci.pNext                   = &dyn_enable;
  ci.pQueueCreateInfos       = queue_cis;
  ci.queueCreateInfoCount    = unique_count;
  ci.pEnabledFeatures        = &enable_features;
  ci.enabledExtensionCount   = AURORA_ARRLEN(g_required_device_extensions);
  ci.ppEnabledExtensionNames = g_required_device_extensions;

  if (vkCreateDevice(dev->phys_device, &ci, NULL, &dev->device) != VK_SUCCESS) return false;

  vkGetDeviceQueue(dev->device, qf.graphics, 0, &dev->graphics_queue);
  vkGetDeviceQueue(dev->device, qf.present, 0, &dev->present_queue);
  vkGetDeviceQueue(dev->device, qf.compute, 0, &dev->compute_queue);
  vkGetDeviceQueue(dev->device, qf.transfer, 0, &dev->transfer_queue);
  vkGetDeviceQueue(dev->device, qf.graphics_and_compute, 0, &dev->graphics_and_compute_queue);

  dev->graphics_family_index             = qf.graphics;
  dev->present_family_index              = qf.present;
  dev->compute_family_index              = qf.compute;
  dev->transfer_queue_index              = qf.transfer;
  dev->graphics_and_compute_family_index = qf.graphics_and_compute;

  return true;
}

aurora_err
aurora_device_init(aurora_device* dev, const aurora_device_create_info* info)
{
  memset(dev, 0, sizeof(*dev));
  dev->window = info->window;

  u32 vk_version = 0;
  vkEnumerateInstanceVersion(&vk_version);

  if (VK_VERSION_MINOR(vk_version) < 2) {
    fprintf(
        stderr,
        "Vulkan driver only has vulkan %i.%i! Need a minimum of vulkan 1.2. Aborting\n",
        VK_VERSION_MAJOR(vk_version),
        VK_VERSION_MINOR(vk_version));
    goto fail;
  }

  if (!create_instance(dev, info)) goto fail;
  if (!SDL_Vulkan_CreateSurface(info->window, dev->instance, NULL, &dev->surface)) goto fail;
  if (!pick_physical_device(dev)) goto fail;

  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(dev->phys_device, &props);

  VkPhysicalDeviceFeatures features;
  vkGetPhysicalDeviceFeatures(dev->phys_device, &features);

  VkSampleCountFlagBits max_samples = max_usable_sample_count(props);
  dev->max_samples                  = (u32)max_samples;
  dev->supports_multisampling       = info->want_multisampling && max_samples > VK_SAMPLE_COUNT_1_BIT;
  dev->samples                      = dev->supports_multisampling ? (u32)max_samples : (u32)VK_SAMPLE_COUNT_1_BIT;
  dev->max_anisotropy               = features.samplerAnisotropy ? props.limits.maxSamplerAnisotropy : 1.0F;

  queue_families qf = find_queue_families(dev->phys_device, dev->surface);
  if (!queue_families_complete(qf)) goto fail;
  if (!create_logical_device(dev, info, qf)) goto fail;

  query_swapchain_support(dev);

  return AURORA_OK;

fail:
  aurora_device_free(dev);
  return -1;
}

bool
aurora_device_requery_swapchain_support(aurora_device* dev)
{
  if (!dev->phys_device || !dev->surface) return false;
  query_swapchain_support(dev);
  return true;
}

void
aurora_device_free(aurora_device* dev)
{
  if (dev->device) vkDeviceWaitIdle(dev->device);

  if (dev->device) vkDestroyDevice(dev->device, NULL);
  if (dev->instance && dev->debug_messenger) destroy_debug_messenger(dev->instance, dev->debug_messenger);
  if (dev->instance && dev->surface) vkDestroySurfaceKHR(dev->instance, dev->surface, NULL);
  if (dev->instance) vkDestroyInstance(dev->instance, NULL);

  memset(dev, 0, sizeof(*dev));
}