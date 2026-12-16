/* td-vulkan.h — minimal Vulkan bootstrap via a dlopen'd ICD (no loader).
 *
 * Only the small subset M1 needs: create a VkInstance, enumerate physical
 * devices, pick a graphics queue family + memory type, and create a logical
 * device.  Image/dmabuf scanout is layered on top next.
 */
#ifndef TD_VULKAN_H
#define TD_VULKAN_H

#include <stdint.h>

#include "td-icd.h"

typedef int32_t td_vk_result;
typedef void *td_vk_instance;
typedef void *td_vk_physdev;
typedef void *td_vk_device;
typedef void *td_vk_queue;
typedef void *td_vk_image;
typedef void *td_vk_device_memory;

#define TD_VK_SUCCESS 0
#define TD_VK_INCOMPLETE 5

#define TD_VK_STRUCTURE_TYPE_APPLICATION_INFO 0u
#define TD_VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO 1u
#define TD_VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO 3u
#define TD_VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO 2u
#define TD_VK_API_VERSION_1_0 0x00400000u

/* queue flags / memory property flags we care about */
#define TD_VK_QUEUE_GRAPHICS_BIT 0x00000001u
#define TD_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT 0x00000001u
#define TD_VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT 0x00000002u

#define TD_VK_MAX_QUEUE_FAMILIES 16
#define TD_VK_MAX_MEMORY_TYPES 32
#define TD_VK_MAX_MEMORY_HEAPS 16

typedef struct {
  uint32_t sType;
  const void *pNext;
  const char *pApplicationName;
  uint32_t applicationVersion;
  const char *pEngineName;
  uint32_t engineVersion;
  uint32_t apiVersion;
} td_vk_application_info;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  const td_vk_application_info *pApplicationInfo;
  uint32_t enabledLayerCount;
  const char *const *ppEnabledLayerNames;
  uint32_t enabledExtensionCount;
  const char *const *ppEnabledExtensionNames;
} td_vk_instance_create_info;

/* VkQueueFamilyProperties (24 bytes) */
typedef struct {
  uint32_t flags;
  uint32_t queue_count;
  uint32_t timestamp_valid_bits;
  uint32_t min_image_transfer_granularity[3];
} td_vk_queue_family;

/* VkMemoryType (8) + VkMemoryHeap (16) + VkPhysicalDeviceMemoryProperties */
typedef struct {
  uint32_t property_flags;
  uint32_t heap_index;
} td_vk_memory_type;

typedef struct {
  uint64_t size;
  uint32_t flags;
} td_vk_memory_heap;

typedef struct {
  uint32_t memory_type_count;
  td_vk_memory_type types[TD_VK_MAX_MEMORY_TYPES];
  uint32_t memory_heap_count;
  td_vk_memory_heap heaps[TD_VK_MAX_MEMORY_HEAPS];
} td_vk_phys_memory;

/* VkDeviceQueueCreateInfo (40 bytes) */
typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  uint32_t queue_family_index;
  uint32_t queue_count;
  const float *pQueuePriorities;
} td_vk_device_queue_create_info;

/* VkDeviceCreateInfo (72 bytes) */
typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  uint32_t queue_create_info_count;
  const td_vk_device_queue_create_info *pQueueCreateInfos;
  uint32_t enabled_layer_count;
  const char *const *ppEnabledLayerNames;
  uint32_t enabled_extension_count;
  const char *const *ppEnabledExtensionNames;
  const void *pEnabledFeatures;
} td_vk_device_create_info;

/* PFN_vkGetInstanceProcAddr signature (ICD entry point). */
typedef void *(*td_vk_get_instance_proc_addr)(td_vk_instance instance,
                                              const char *name);
typedef td_vk_result (*td_vk_create_instance_fn)(
    const td_vk_instance_create_info *ci, const void *alloc, td_vk_instance *out);
typedef td_vk_result (*td_vk_enumerate_physdevs_fn)(td_vk_instance inst,
                                                    uint32_t *count,
                                                    td_vk_physdev *out);
typedef void (*td_vk_get_queue_family_props_fn)(td_vk_physdev dev,
                                                uint32_t *count,
                                                td_vk_queue_family *out);
typedef void (*td_vk_get_phys_memory_fn)(td_vk_physdev dev,
                                         td_vk_phys_memory *out);
typedef td_vk_result (*td_vk_create_device_fn)(
    td_vk_physdev dev, const td_vk_device_create_info *ci, const void *alloc,
    td_vk_device *out);
typedef void (*td_vk_destroy_device_fn)(td_vk_device dev, const void *alloc);
typedef void (*td_vk_get_device_queue_fn)(td_vk_device dev,
                                          uint32_t queue_family_index,
                                          uint32_t queue_index,
                                          td_vk_queue *out);

typedef struct {
  td_icd icd;
  td_vk_get_instance_proc_addr get_proc;
  td_vk_create_instance_fn create_instance;
  td_vk_instance instance; /* the most recent instance created via this ICD */
} td_vk_icd;

/* Load an ICD and resolve vkCreateInstance. */
int td_vk_load(const char *path, td_vk_icd *out);
void td_vk_unload(td_vk_icd *out);

/* Create a VkInstance (TD_OK on VK_SUCCESS). */
int td_vk_create_instance(td_vk_icd *vk, const char *app_name,
                          td_vk_instance *out);

/* Create a VkInstance with an explicit instance-extension list. */
int td_vk_create_instance_ext(td_vk_icd *vk, const char *app_name,
                              const char *const *extensions,
                              uint32_t extension_count,
                              td_vk_instance *out);
void td_vk_destroy_instance(td_vk_icd *vk, td_vk_instance inst);

/* Enumerate physical devices into `out` (cap entries); *count receives total. */
int td_vk_enumerate_physdevs(td_vk_icd *vk, td_vk_instance inst,
                             td_vk_physdev *out, uint32_t cap, uint32_t *count);

/* Pure: index of the first queue family with the graphics bit, or negative. */
int td_vk_pick_graphics_family(const td_vk_queue_family *fams, uint32_t count);

/* Pure: index of a memory type in `type_bits` that has every `required` flag
 * (prefer device-local).  Returns -1 when none matches. */
int td_vk_pick_memory_type(const td_vk_phys_memory *mem, uint32_t type_bits,
                           uint32_t required_flags);

/* Query queue family properties (up to cap; *count receives the true total). */
int td_vk_get_queue_family_props(td_vk_icd *vk, td_vk_physdev dev,
                                 td_vk_queue_family *out, uint32_t cap,
                                 uint32_t *count);
/* Query physical device memory properties. */
int td_vk_get_phys_memory(td_vk_icd *vk, td_vk_physdev dev,
                          td_vk_phys_memory *out);

/* Create a logical device with one graphics queue; also returns that queue. */
int td_vk_create_device(td_vk_icd *vk, td_vk_instance inst, td_vk_physdev dev,
                        const char *const *extensions, uint32_t ext_count,
                        td_vk_device *out_device, td_vk_queue *out_queue,
                        uint32_t *out_family);
void td_vk_destroy_device(td_vk_icd *vk, td_vk_device dev);

#endif /* TD_VULKAN_H */