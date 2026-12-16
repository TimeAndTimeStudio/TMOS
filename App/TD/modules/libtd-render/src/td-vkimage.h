/* td-vkimage.h — Vulkan scanout image exported as a dma_buf (M1).
 *
 * Creates a VkImage tiled with a DRM format modifier, allocates memory exported
 * as a dma_buf (VK_EXT_external_memory_dma_buf + VK_KHR_external_memory_fd),
 * binds it, and reports the fd + plane layout.  The result feeds
 * td_scanout_buffer -> td_kms_prime_fd_to_handle -> ADDFB2 -> page-flip.
 *
 * Structs mirror the Vulkan ABI (values cross-checked with vulkan_core.h); the
 * ICD is dlopen'd, no Vulkan loader is linked.
 */
#ifndef TD_VKIMAGE_H
#define TD_VKIMAGE_H

#include <stdint.h>

#include "td-kms.h"
#include "td-scanout.h"
#include "td-vulkan.h"

/* Vulkan structure types (from vulkan_core.h) */
#define TD_VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO 14u
#define TD_VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO 5u
#define TD_VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO 1000072001u
#define TD_VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO 1000072002u
#define TD_VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO 1000127001u
#define TD_VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR 1000074002u
#define TD_VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT \
  1000158003u
#define TD_VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT 1000158001u

/* enum values (from vulkan_core.h) */
#define TD_VK_IMAGE_TYPE_2D 1u
#define TD_VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT 1000158000u
#define TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT 0x00000001u
#define TD_VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT 0x00000010u
#define TD_VK_SHARING_MODE_EXCLUSIVE 0u
#define TD_VK_IMAGE_LAYOUT_UNDEFINED 0u
#define TD_VK_IMAGE_LAYOUT_GENERAL 1u
#define TD_VK_SAMPLE_COUNT_1_BIT 0x00000001u
#define TD_VK_IMAGE_ASPECT_COLOR_BIT 0x00000001u
#define TD_VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT 0x00000200u

/* Vulkan formats we scan out */
#define TD_VK_FORMAT_R8G8B8A8_UNORM 37u
#define TD_VK_FORMAT_B8G8R8A8_UNORM 44u

/* Pure: map a Vulkan format to a DRM fourcc (0 when unsupported). */
uint32_t td_vk_format_to_drm_fourcc(uint32_t vk_format);

/* Device extensions the scanout path needs (NULL-terminated). */
const char *const *td_vk_scanout_device_extensions(void);

/* A scanout image bound to exported dma_buf memory. */
typedef struct {
  td_vk_image image;
  td_vk_device_memory memory;
  int dmabuf_fd;      /* exported dma_buf fd (-1 when not exported) */
  uint32_t width;
  uint32_t height;
  uint32_t vk_format;
  uint32_t drm_fourcc;
  uint32_t stride;    /* plane 0 row pitch from the subresource layout */
  uint32_t offset;    /* plane 0 offset */
  uint64_t modifier;  /* actual modifier reported by the driver */
} td_vk_scanout_image;

/* Create+bind+export one scanout image.  `modifiers` is the candidate list
 * (typically {LINEAR}); returns TD_OK on success. */
int td_vk_create_scanout_image(td_vk_icd *vk, td_vk_instance inst,
                               td_vk_physdev phys, td_vk_device dev,
                               uint32_t width, uint32_t height,
                               uint32_t vk_format, const uint64_t *modifiers,
                               uint32_t modifier_count,
                               td_vk_scanout_image *out);

/* Fill a td_scanout_buffer view over an exported scanout image. */
int td_vk_scanout_to_buffer(const td_vk_scanout_image *img,
                            td_scanout_buffer *out);

void td_vk_destroy_scanout_image(td_vk_icd *vk, td_vk_device dev,
                                 td_vk_scanout_image *img);

#endif /* TD_VKIMAGE_H */
