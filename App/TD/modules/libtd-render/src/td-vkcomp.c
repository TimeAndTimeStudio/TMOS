/* td-vkcomp.c — transfer-only Vulkan compositor (dlopen'd ICD, no loader).
 *
 * Composition = clear the output image, then vkCmdBlitImage each layer in
 * bottom->top order, then copy the output image back to a host buffer.
 * dma-buf layers are imported with VK_EXT_external_memory_dma_buf +
 * VK_EXT_image_drm_format_modifier (LINEAR); shm layers are uploaded from CPU
 * memory through a staging buffer.
 *
 * This keeps the Vulkan surface small (no shaders, pipelines, descriptors or
 * samplers) while still placing/staking real client buffers on the GPU.
 */
#include "td-vkcomp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"
#include "td-icd.h"
#include "td-render.h"
#include "td-vkimage.h" /* TD_DRM_FORMAT_MOD_LINEAR */
#include "td-vulkan.h"

/* --- extra Vulkan constants ---------------------------------------------- */

#define VK_MAX_PHYS 8
#define VK_IMAGE_USAGE_TRANSFER_DST_BIT 0x2u
#define VK_BUFFER_USAGE_TRANSFER_SRC_BIT 0x1u
#define VK_BUFFER_USAGE_TRANSFER_DST_BIT 0x2u
#define VK_ACCESS_TRANSFER_READ_BIT 0x800u
#define VK_ACCESS_TRANSFER_WRITE_BIT 0x1000u
#define VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT 0x1u
#define VK_PIPELINE_STAGE_TRANSFER_BIT 0x1000u
#define VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL 6u
#define VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL 7u
#define VK_IMAGE_TILING_OPTIMAL 0u
#define VK_QUEUE_FAMILY_IGNORED 0xFFFFFFFFu
#define VK_MEMORY_PROPERTY_HOST_COHERENT_BIT 0x4u
#define VK_FORMAT_FEATURE_BLIT_SRC_BIT 0x400u
#define VK_FORMAT_FEATURE_BLIT_DST_BIT 0x800u
#define VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT 0x2u
#define VK_COMMAND_BUFFER_LEVEL_PRIMARY 0u
#define VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT 0x1u
#define VK_FILTER_NEAREST 0u
#define VK_IMAGE_ASPECT_COLOR_BIT 0x1u
#define VK_PHYSICAL_DEVICE_TYPE_CPU 4u

#define VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR 1000074000u
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO 42u
#define VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER 45u
#define VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO 12u
#define VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO 39u
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO 40u
#define VK_STRUCTURE_TYPE_SUBMIT_INFO 4u

#define VK_EXT_DMA_BUF_HANDLE 0x200u /* VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT */

/* --- Vulkan ABI mirrors --------------------------------------------------- */

typedef void *td_vk_buffer;
typedef void *td_vk_cmd_pool;
typedef void *td_vk_cmd_buffer;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  uint64_t size;
  uint32_t usage;
  uint32_t sharing_mode;
  uint32_t queue_family_index_count;
  const uint32_t *p_queue_family_indices;
} vk_buffer_ci_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  uint32_t image_type;
  uint32_t format;
  uint32_t extent[3];
  uint32_t mip_levels;
  uint32_t array_layers;
  uint32_t samples;
  uint32_t tiling;
  uint32_t usage;
  uint32_t sharing_mode;
  uint32_t queue_family_index_count;
  const uint32_t *p_queue_family_indices;
  uint32_t initial_layout;
} vk_image_ci_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t handle_types;
} vk_external_image_ci_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t modifier_count;
  const uint64_t *p_modifiers;
} vk_drm_modifier_list_t;

typedef struct {
  uint64_t size;
  uint64_t alignment;
  uint32_t memory_type_bits;
} vk_memory_req_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint64_t allocation_size;
  uint32_t memory_type_index;
} vk_memory_alloc_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  td_vk_image image;
  void *buffer;
} vk_dedicated_alloc_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t handle_type;
  int fd;
} vk_import_mem_t;

typedef struct {
  uint32_t aspect_mask;
  uint32_t mip_level;
  uint32_t base_array_layer;
  uint32_t layer_count;
} vk_subresource_layers_t;

typedef struct {
  int32_t x;
  int32_t y;
  int32_t z;
} vk_offset3d_t;

typedef struct {
  uint32_t width;
  uint32_t height;
  uint32_t depth;
} vk_extent3d_t;

typedef struct {
  uint32_t aspect_mask;
  uint32_t base_mip_level;
  uint32_t level_count;
  uint32_t base_array_layer;
  uint32_t layer_count;
} vk_subresource_range_t;

typedef struct {
  td_vk_image image;
  uint32_t old_layout;
  uint32_t new_layout;
  uint32_t src_access;
  uint32_t dst_access;
  uint32_t src_stage;
  uint32_t dst_stage;
} vk_image_barrier_args_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t src_access_mask;
  uint32_t dst_access_mask;
  uint32_t old_layout;
  uint32_t new_layout;
  uint32_t src_queue_family_index;
  uint32_t dst_queue_family_index;
  td_vk_image image;
  vk_subresource_range_t subresource_range;
} vk_image_mem_barrier_t;

typedef struct {
  uint64_t buffer_offset;
  uint32_t buffer_row_length;
  uint32_t buffer_image_height;
  vk_subresource_layers_t image_subresource;
  vk_offset3d_t image_offset;
  vk_extent3d_t image_extent;
} vk_buffer_image_copy_t;

typedef struct {
  vk_subresource_layers_t src_subresource;
  vk_offset3d_t src_offsets[2];
  vk_subresource_layers_t dst_subresource;
  vk_offset3d_t dst_offsets[2];
} vk_image_blit_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  uint32_t queue_family_index;
} vk_cmd_pool_ci_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  td_vk_cmd_pool command_pool;
  uint32_t level;
  uint32_t command_buffer_count;
} vk_cmd_alloc_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t flags;
  const void *inheritance;
} vk_cmd_begin_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t wait_count;
  const void *wait_semaphores;
  const void *wait_stages;
  uint32_t cmd_count;
  const td_vk_cmd_buffer *cmd_buffers;
  uint32_t signal_count;
  const void *signal_semaphores;
} vk_submit_t;

typedef union {
  float float32[4];
  int32_t int32[4];
  uint32_t uint32[4];
} vk_clear_color_t;

typedef struct {
  uint32_t linear_tiling_features;
  uint32_t optimal_tiling_features;
  uint32_t buffer_features;
} vk_format_props_t;

typedef struct {
  char name[256];
  uint32_t spec_version;
} vk_ext_props_t;

/* --- function pointers ---------------------------------------------------- */

typedef td_vk_result (*pf_enum_ext_props)(const char *, uint32_t *,
                                          vk_ext_props_t *);
typedef td_vk_result (*pf_enum_dev_ext_props)(td_vk_physdev, const char *,
                                              uint32_t *, vk_ext_props_t *);
typedef void (*pf_get_phys_props)(td_vk_physdev, void *);
typedef void (*pf_get_format_props)(td_vk_physdev, uint32_t,
                                    vk_format_props_t *);
typedef td_vk_result (*pf_create_image)(td_vk_device, const vk_image_ci_t *,
                                        const void *, td_vk_image *);
typedef void (*pf_destroy_image)(td_vk_device, td_vk_image, const void *);
typedef void (*pf_image_mem_req)(td_vk_device, td_vk_image, vk_memory_req_t *);
typedef td_vk_result (*pf_allocate_memory)(td_vk_device,
                                           const vk_memory_alloc_t *,
                                           const void *,
                                           td_vk_device_memory *);
typedef void (*pf_free_memory)(td_vk_device, td_vk_device_memory, const void *);
typedef td_vk_result (*pf_bind_image)(td_vk_device, td_vk_image,
                                      td_vk_device_memory, uint64_t);
typedef td_vk_result (*pf_create_buffer)(td_vk_device, const vk_buffer_ci_t *,
                                         const void *, td_vk_buffer *);
typedef void (*pf_destroy_buffer)(td_vk_device, td_vk_buffer, const void *);
typedef void (*pf_buffer_mem_req)(td_vk_device, td_vk_buffer,
                                  vk_memory_req_t *);
typedef td_vk_result (*pf_bind_buffer)(td_vk_device, td_vk_buffer,
                                       td_vk_device_memory, uint64_t);
typedef td_vk_result (*pf_map_memory)(td_vk_device, td_vk_device_memory,
                                      uint64_t, uint64_t, uint32_t, void **);
typedef void (*pf_unmap_memory)(td_vk_device, td_vk_device_memory);
typedef td_vk_result (*pf_create_cmd_pool)(td_vk_device,
                                           const vk_cmd_pool_ci_t *,
                                           const void *, td_vk_cmd_pool *);
typedef void (*pf_destroy_cmd_pool)(td_vk_device, td_vk_cmd_pool,
                                    const void *);
typedef td_vk_result (*pf_alloc_cmd_buffers)(td_vk_device,
                                             const vk_cmd_alloc_t *,
                                             td_vk_cmd_buffer *);
typedef void (*pf_free_cmd_buffers)(td_vk_device, td_vk_cmd_pool, uint32_t,
                                    const td_vk_cmd_buffer *);
typedef td_vk_result (*pf_begin_cmd)(td_vk_cmd_buffer, const vk_cmd_begin_t *);
typedef td_vk_result (*pf_end_cmd)(td_vk_cmd_buffer);
typedef void (*pf_cmd_pipeline_barrier)(td_vk_cmd_buffer, uint32_t, uint32_t,
                                        uint32_t, uint32_t, const void *,
                                        uint32_t, const void *, uint32_t,
                                        const vk_image_mem_barrier_t *);
typedef void (*pf_cmd_clear_color)(td_vk_cmd_buffer, td_vk_image, uint32_t,
                                   const vk_clear_color_t *,
                                   uint32_t, const vk_subresource_range_t *);
typedef void (*pf_cmd_blit)(td_vk_cmd_buffer, td_vk_image, uint32_t,
                            td_vk_image, uint32_t, uint32_t,
                            const vk_image_blit_t *, uint32_t);
typedef void (*pf_cmd_buf_to_image)(td_vk_cmd_buffer, td_vk_buffer,
                                    td_vk_image, uint32_t, uint32_t,
                                    const vk_buffer_image_copy_t *);
typedef void (*pf_cmd_image_to_buf)(td_vk_cmd_buffer, td_vk_image, uint32_t,
                                    td_vk_buffer, uint32_t,
                                    const vk_buffer_image_copy_t *);
typedef td_vk_result (*pf_queue_submit)(td_vk_queue, uint32_t,
                                        const vk_submit_t *, void *);
typedef td_vk_result (*pf_queue_wait_idle)(td_vk_queue);
typedef td_vk_result (*pf_device_wait_idle)(td_vk_device);

struct vk_fn {
  pf_enum_ext_props enum_instance_ext;
  pf_enum_dev_ext_props enum_device_ext;
  pf_get_phys_props get_phys_props;
  pf_get_format_props get_format_props;
  pf_create_image create_image;
  pf_destroy_image destroy_image;
  pf_image_mem_req image_mem_req;
  pf_allocate_memory allocate_memory;
  pf_free_memory free_memory;
  pf_bind_image bind_image;
  pf_create_buffer create_buffer;
  pf_destroy_buffer destroy_buffer;
  pf_buffer_mem_req buffer_mem_req;
  pf_bind_buffer bind_buffer;
  pf_map_memory map_memory;
  pf_unmap_memory unmap_memory;
  pf_create_cmd_pool create_cmd_pool;
  pf_destroy_cmd_pool destroy_cmd_pool;
  pf_alloc_cmd_buffers alloc_cmd_buffers;
  pf_free_cmd_buffers free_cmd_buffers;
  pf_begin_cmd begin_cmd;
  pf_end_cmd end_cmd;
  pf_cmd_pipeline_barrier cmd_pipeline_barrier;
  pf_cmd_clear_color cmd_clear_color;
  pf_cmd_blit cmd_blit;
  pf_cmd_buf_to_image cmd_buf_to_image;
  pf_cmd_image_to_buf cmd_image_to_buf;
  pf_queue_submit queue_submit;
  pf_queue_wait_idle queue_wait_idle;
  pf_device_wait_idle device_wait_idle;
};

struct td_vkcomp {
  td_vk_icd vk;
  td_vk_instance inst;
  td_vk_physdev phys;
  td_vk_device dev;
  td_vk_queue queue;
  uint32_t family;
  char device_name[256];
  int software;
  struct vk_fn fn;
};

struct td_vkcomp_frame {
  int32_t width;
  int32_t height;
  uint8_t *pixels; /* RGBA8, tightly packed */
};

/* --- pure helpers --------------------------------------------------------- */

uint32_t td_vkcomp_shm_vk_format(uint32_t shm_format) {
  /* wl_shm ARGB8888/XRGB8888 are BGRA byte order in memory. */
  if (shm_format == 0u || shm_format == 1u) {
    return TD_VK_FORMAT_B8G8R8A8_UNORM;
  }
  return 0;
}

uint32_t td_vkcomp_drm_vk_format(uint32_t drm_format) {
  switch (drm_format) {
    case TD_KMS_FORMAT_ARGB8888:
    case TD_KMS_FORMAT_XRGB8888:
      return TD_VK_FORMAT_B8G8R8A8_UNORM;
    case TD_KMS_FORMAT_ABGR8888:
    case TD_KMS_FORMAT_XBGR8888:
      return TD_VK_FORMAT_R8G8B8A8_UNORM;
    default:
      return 0;
  }
}

int td_vkcomp_clip_rect(const td_vkcomp_rect *in, int32_t out_width,
                        int32_t out_height, td_vkcomp_rect *out) {
  if (in == NULL || out == NULL || out_width <= 0 || out_height <= 0) {
    return TD_ERR_INVALID;
  }
  if (in->width <= 0 || in->height <= 0) {
    return TD_ERR_NOTFOUND;
  }
  int64_t x0 = in->x;
  int64_t y0 = in->y;
  int64_t x1 = (int64_t)in->x + in->width;
  int64_t y1 = (int64_t)in->y + in->height;
  if (x0 < 0) {
    x0 = 0;
  }
  if (y0 < 0) {
    y0 = 0;
  }
  if (x1 > out_width) {
    x1 = out_width;
  }
  if (y1 > out_height) {
    y1 = out_height;
  }
  if (x1 <= x0 || y1 <= y0) {
    return TD_ERR_NOTFOUND;
  }
  out->x = (int32_t)x0;
  out->y = (int32_t)y0;
  out->width = (int32_t)(x1 - x0);
  out->height = (int32_t)(y1 - y0);
  return TD_OK;
}

/* --- device/function setup ------------------------------------------------ */

static int resolve_device_fns(td_vkcomp *ctx) {
  void *gdp = ctx->vk.get_proc(ctx->inst, "vkGetDeviceProcAddr");
  if (gdp == NULL) {
    return TD_ERR_NOTFOUND;
  }
  void *(*get_dev_proc_fn)(td_vk_device, const char *) = gdp;
  ctx->fn.enum_instance_ext = (pf_enum_ext_props)ctx->vk.get_proc(
      NULL, "vkEnumerateInstanceExtensionProperties");
  ctx->fn.enum_device_ext = (pf_enum_dev_ext_props)ctx->vk.get_proc(
      ctx->inst, "vkEnumerateDeviceExtensionProperties");
  ctx->fn.get_phys_props = (pf_get_phys_props)ctx->vk.get_proc(
      ctx->inst, "vkGetPhysicalDeviceProperties");
  ctx->fn.get_format_props = (pf_get_format_props)ctx->vk.get_proc(
      ctx->inst, "vkGetPhysicalDeviceFormatProperties");

  /* Device-level entry points must come from vkGetDeviceProcAddr. */
#define GET_DEV(field, name)                                              \
  do {                                                                    \
    ctx->fn.field = (void *)get_dev_proc_fn(ctx->dev, name);              \
    if (ctx->fn.field == NULL) {                                         \
      return TD_ERR_NOTFOUND;                                            \
    }                                                                     \
  } while (0)

  GET_DEV(create_image, "vkCreateImage");
  GET_DEV(destroy_image, "vkDestroyImage");
  GET_DEV(image_mem_req, "vkGetImageMemoryRequirements");
  GET_DEV(allocate_memory, "vkAllocateMemory");
  GET_DEV(free_memory, "vkFreeMemory");
  GET_DEV(bind_image, "vkBindImageMemory");
  GET_DEV(create_buffer, "vkCreateBuffer");
  GET_DEV(destroy_buffer, "vkDestroyBuffer");
  GET_DEV(buffer_mem_req, "vkGetBufferMemoryRequirements");
  GET_DEV(bind_buffer, "vkBindBufferMemory");
  GET_DEV(map_memory, "vkMapMemory");
  GET_DEV(unmap_memory, "vkUnmapMemory");
  GET_DEV(create_cmd_pool, "vkCreateCommandPool");
  GET_DEV(destroy_cmd_pool, "vkDestroyCommandPool");
  GET_DEV(alloc_cmd_buffers, "vkAllocateCommandBuffers");
  GET_DEV(free_cmd_buffers, "vkFreeCommandBuffers");
  GET_DEV(begin_cmd, "vkBeginCommandBuffer");
  GET_DEV(end_cmd, "vkEndCommandBuffer");
  GET_DEV(cmd_pipeline_barrier, "vkCmdPipelineBarrier");
  GET_DEV(cmd_clear_color, "vkCmdClearColorImage");
  GET_DEV(cmd_blit, "vkCmdBlitImage");
  GET_DEV(cmd_buf_to_image, "vkCmdCopyBufferToImage");
  GET_DEV(cmd_image_to_buf, "vkCmdCopyImageToBuffer");
  GET_DEV(queue_submit, "vkQueueSubmit");
  GET_DEV(queue_wait_idle, "vkQueueWaitIdle");
  GET_DEV(device_wait_idle, "vkDeviceWaitIdle");
#undef GET_DEV
  return TD_OK;
}

static int ext_supported(const vk_ext_props_t *exts, uint32_t count,
                         const char *name) {
  for (uint32_t i = 0; i < count; i++) {
    if (strcmp(exts[i].name, name) == 0) {
      return 1;
    }
  }
  return 0;
}

static int has_required_device_exts(const vk_ext_props_t *exts,
                                    uint32_t count) {
  return ext_supported(exts, count, "VK_KHR_external_memory") &&
         ext_supported(exts, count, "VK_KHR_external_memory_fd") &&
         ext_supported(exts, count, "VK_EXT_external_memory_dma_buf") &&
         ext_supported(exts, count, "VK_EXT_image_drm_format_modifier");
}

static void read_phys_props(td_vkcomp *ctx, td_vk_physdev phys,
                            char name[256], uint32_t *type) {
  /* VkPhysicalDeviceProperties is large; use a generously sized, 8-aligned
   * buffer and read only the fixed leading fields (deviceType at 16,
   * deviceName at 20). */
  uint64_t buf[1024];
  memset(buf, 0, sizeof(buf));
  ctx->fn.get_phys_props(phys, buf);
  const uint8_t *p = (const uint8_t *)buf;
  memcpy(type, p + 16, sizeof(*type));
  memcpy(name, p + 20, 256);
  name[255] = '\0';
}

static int format_blittable(td_vkcomp *ctx, uint32_t vk_format) {
  vk_format_props_t fp;
  memset(&fp, 0, sizeof(fp));
  ctx->fn.get_format_props(ctx->phys, vk_format, &fp);
  uint32_t need = VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                  VK_FORMAT_FEATURE_BLIT_DST_BIT;
  return (fp.optimal_tiling_features & need) == need;
}

static void ctx_teardown(td_vkcomp *ctx) {
  if (ctx->dev != NULL) {
    td_vk_destroy_device(&ctx->vk, ctx->dev);
    ctx->dev = NULL;
  }
  if (ctx->inst != NULL) {
    td_vk_destroy_instance(&ctx->vk, ctx->inst);
    ctx->inst = NULL;
  }
  td_vk_unload(&ctx->vk);
}

static int try_icd(const char *path, td_vkcomp *ctx) {
  memset(ctx, 0, sizeof(*ctx));
  if (td_vk_load(path, &ctx->vk) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }

  /* Instance: VK_EXT_external_memory_dma_buf needs the capabilities ext. */
  const char *iexts[2];
  uint32_t iext_count = 0;
  if (ctx->vk.get_proc != NULL) {
    pf_enum_ext_props enum_fn = (pf_enum_ext_props)ctx->vk.get_proc(
        NULL, "vkEnumerateInstanceExtensionProperties");
    uint32_t n = 0;
    if (enum_fn != NULL && enum_fn(NULL, &n, NULL) == TD_VK_SUCCESS && n > 0) {
      vk_ext_props_t *props = calloc(n, sizeof(*props));
      if (props == NULL) {
        ctx_teardown(ctx);
        return TD_ERR_NOMEM;
      }
      if (enum_fn(NULL, &n, props) != TD_VK_SUCCESS) {
        n = 0;
      }
      if (ext_supported(props, n, "VK_KHR_external_memory_capabilities")) {
        iexts[iext_count++] = "VK_KHR_external_memory_capabilities";
      }
      if (ext_supported(props, n, "VK_KHR_get_physical_device_properties2")) {
        iexts[iext_count++] = "VK_KHR_get_physical_device_properties2";
      }
      free(props);
    }
  }
  if (iext_count == 0) {
    ctx_teardown(ctx);
    return TD_ERR_NOTFOUND;
  }
  if (td_vk_create_instance_ext(&ctx->vk, "td-vkcomp", iexts, iext_count,
                                &ctx->inst) != TD_OK) {
    ctx_teardown(ctx);
    return TD_ERR_NOTFOUND;
  }

  td_vk_physdev phys[VK_MAX_PHYS];
  uint32_t nphys = 0;
  if (td_vk_enumerate_physdevs(&ctx->vk, ctx->inst, phys, VK_MAX_PHYS,
                               &nphys) != TD_OK ||
      nphys == 0) {
    ctx_teardown(ctx);
    return TD_ERR_NOTFOUND;
  }

  void *gdp = ctx->vk.get_proc(ctx->inst, "vkGetDeviceProcAddr");
  if (gdp == NULL) {
    ctx_teardown(ctx);
    return TD_ERR_NOTFOUND;
  }

  const char *dexts[] = {"VK_KHR_external_memory",
                         "VK_KHR_external_memory_fd",
                         "VK_EXT_external_memory_dma_buf",
                         "VK_EXT_image_drm_format_modifier"};
  const uint32_t dext_count = 4;

  for (uint32_t i = 0; i < nphys; i++) {
    pf_enum_dev_ext_props enum_dev = (pf_enum_dev_ext_props)ctx->vk.get_proc(
        ctx->inst, "vkEnumerateDeviceExtensionProperties");
    if (enum_dev == NULL) {
      continue;
    }
    uint32_t en = 0;
    if (enum_dev(phys[i], NULL, &en, NULL) != TD_VK_SUCCESS || en == 0) {
      continue;
    }
    vk_ext_props_t *props = calloc(en, sizeof(*props));
    if (props == NULL) {
      continue;
    }
    if (enum_dev(phys[i], NULL, &en, props) != TD_VK_SUCCESS) {
      en = 0;
    }
    int ok = has_required_device_exts(props, en);
    free(props);
    if (!ok) {
      continue;
    }

    td_vk_device dev = NULL;
    td_vk_queue queue = NULL;
    uint32_t family = 0;
    if (td_vk_create_device(&ctx->vk, ctx->inst, phys[i], dexts, dext_count,
                            &dev, &queue, &family) != TD_OK ||
        dev == NULL || queue == NULL) {
      continue;
    }
    ctx->phys = phys[i];
    ctx->dev = dev;
    ctx->queue = queue;
    ctx->family = family;

    /* Leading fields of VkPhysicalDeviceProperties. */
    void *gpp = ctx->vk.get_proc(ctx->inst, "vkGetPhysicalDeviceProperties");
    if (gpp == NULL) {
      ctx_teardown(ctx);
      return TD_ERR_NOTFOUND;
    }
    ctx->fn.get_phys_props = (pf_get_phys_props)gpp;
    uint32_t type = 0;
    read_phys_props(ctx, ctx->phys, ctx->device_name, &type);
    ctx->software = (type == VK_PHYSICAL_DEVICE_TYPE_CPU) ||
                    (strstr(ctx->device_name, "llvmpipe") != NULL) ||
                    (strstr(ctx->device_name, "lavapipe") != NULL);

    ctx->fn.get_format_props = (pf_get_format_props)ctx->vk.get_proc(
        ctx->inst, "vkGetPhysicalDeviceFormatProperties");
    if (ctx->fn.get_format_props == NULL) {
      ctx_teardown(ctx);
      return TD_ERR_NOTFOUND;
    }
    if (resolve_device_fns(ctx) != TD_OK) {
      ctx_teardown(ctx);
      return TD_ERR_NOTFOUND;
    }
    if (!format_blittable(ctx, TD_VK_FORMAT_B8G8R8A8_UNORM) ||
        !format_blittable(ctx, TD_VK_FORMAT_R8G8B8A8_UNORM)) {
      ctx_teardown(ctx);
      return TD_ERR_NOTFOUND;
    }
    return TD_OK;
  }

  ctx_teardown(ctx);
  return TD_ERR_NOTFOUND;
}

int td_vkcomp_create(td_vkcomp **out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  const char *const *candidates = td_render_icd_candidates();
  if (candidates == NULL) {
    return TD_ERR_NOTFOUND;
  }
  for (size_t i = 0; candidates[i] != NULL; i++) {
    td_vkcomp *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
      return TD_ERR_NOMEM;
    }
    if (try_icd(candidates[i], ctx) == TD_OK) {
      *out = ctx;
      return TD_OK;
    }
    free(ctx);
  }
  return TD_ERR_NOTFOUND;
}

void td_vkcomp_destroy(td_vkcomp *c) {
  if (c == NULL) {
    return;
  }
  ctx_teardown(c);
  free(c);
}

const char *td_vkcomp_device_name(const td_vkcomp *c) {
  return c != NULL ? c->device_name : "";
}

int td_vkcomp_is_software(const td_vkcomp *c) {
  return c != NULL && c->software;
}

/* --- resource helpers ----------------------------------------------------- */

static int create_image(td_vkcomp *ctx, uint32_t width, uint32_t height,
                        uint32_t format, uint32_t tiling, uint32_t usage,
                        const void *pnext, td_vk_image *out_image) {
  vk_image_ci_t ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = TD_VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ci.pNext = pnext;
  ci.image_type = TD_VK_IMAGE_TYPE_2D;
  ci.format = format;
  ci.extent[0] = width;
  ci.extent[1] = height;
  ci.extent[2] = 1;
  ci.mip_levels = 1;
  ci.array_layers = 1;
  ci.samples = TD_VK_SAMPLE_COUNT_1_BIT;
  ci.tiling = tiling;
  ci.usage = usage;
  ci.sharing_mode = TD_VK_SHARING_MODE_EXCLUSIVE;
  ci.initial_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;
  *out_image = NULL;
  if (ctx->fn.create_image(ctx->dev, &ci, NULL, out_image) != TD_VK_SUCCESS ||
      *out_image == NULL) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int alloc_image_memory(td_vkcomp *ctx, td_vk_image image,
                              const void *alloc_pnext,
                              td_vk_device_memory *out_mem) {
  vk_memory_req_t req;
  memset(&req, 0, sizeof(req));
  ctx->fn.image_mem_req(ctx->dev, image, &req);

  td_vk_phys_memory mem;
  memset(&mem, 0, sizeof(mem));
  if (td_vk_get_phys_memory(&ctx->vk, ctx->phys, &mem) != TD_OK) {
    return TD_ERR_IO;
  }
  int type_index = td_vk_pick_memory_type(&mem, req.memory_type_bits,
                                          TD_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (type_index < 0) {
    type_index = td_vk_pick_memory_type(&mem, req.memory_type_bits, 0);
  }
  if (type_index < 0) {
    return TD_ERR_NOTFOUND;
  }
  vk_memory_alloc_t ai;
  memset(&ai, 0, sizeof(ai));
  ai.sType = TD_VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.pNext = alloc_pnext;
  ai.allocation_size = req.size;
  ai.memory_type_index = (uint32_t)type_index;
  *out_mem = NULL;
  if (ctx->fn.allocate_memory(ctx->dev, &ai, NULL, out_mem) != TD_VK_SUCCESS ||
      *out_mem == NULL) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int import_image(td_vkcomp *ctx, int fd, uint32_t width, uint32_t height,
                        uint32_t vk_format, uint64_t modifier,
                        td_vk_image *out_image,
                        td_vk_device_memory *out_mem) {
  uint64_t mods[1] = {modifier};
  vk_drm_modifier_list_t mod_list;
  memset(&mod_list, 0, sizeof(mod_list));
  mod_list.sType =
      TD_VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT;
  mod_list.modifier_count = 1;
  mod_list.p_modifiers = mods;

  vk_external_image_ci_t ext;
  memset(&ext, 0, sizeof(ext));
  ext.sType = TD_VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
  ext.pNext = &mod_list;
  ext.handle_types = VK_EXT_DMA_BUF_HANDLE;

  int rc = create_image(ctx, width, height, vk_format,
                        TD_VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
                        TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &ext, out_image);
  if (rc != TD_OK) {
    return rc;
  }

  vk_dedicated_alloc_t dedicated;
  memset(&dedicated, 0, sizeof(dedicated));
  dedicated.sType = TD_VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
  dedicated.image = *out_image;

  vk_import_mem_t import;
  memset(&import, 0, sizeof(import));
  import.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
  import.pNext = &dedicated;
  import.handle_type = VK_EXT_DMA_BUF_HANDLE;
  import.fd = fd;

  rc = alloc_image_memory(ctx, *out_image, &import, out_mem);
  if (rc != TD_OK) {
    ctx->fn.destroy_image(ctx->dev, *out_image, NULL);
    *out_image = NULL;
    return rc;
  }
  if (ctx->fn.bind_image(ctx->dev, *out_image, *out_mem, 0) !=
      TD_VK_SUCCESS) {
    ctx->fn.free_memory(ctx->dev, *out_mem, NULL);
    *out_mem = NULL;
    ctx->fn.destroy_image(ctx->dev, *out_image, NULL);
    *out_image = NULL;
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int create_host_buffer(td_vkcomp *ctx, uint64_t size, uint32_t usage,
                              td_vk_buffer *out_buf,
                              td_vk_device_memory *out_mem) {
  vk_buffer_ci_t ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  ci.size = size;
  ci.usage = usage;
  ci.sharing_mode = TD_VK_SHARING_MODE_EXCLUSIVE;
  *out_buf = NULL;
  if (ctx->fn.create_buffer(ctx->dev, &ci, NULL, out_buf) != TD_VK_SUCCESS ||
      *out_buf == NULL) {
    return TD_ERR_IO;
  }
  vk_memory_req_t req;
  memset(&req, 0, sizeof(req));
  ctx->fn.buffer_mem_req(ctx->dev, *out_buf, &req);

  td_vk_phys_memory mem;
  memset(&mem, 0, sizeof(mem));
  if (td_vk_get_phys_memory(&ctx->vk, ctx->phys, &mem) != TD_OK) {
    return TD_ERR_IO;
  }
  int type_index = td_vk_pick_memory_type(
      &mem, req.memory_type_bits,
      TD_VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (type_index < 0) {
    return TD_ERR_NOTFOUND;
  }
  vk_memory_alloc_t ai;
  memset(&ai, 0, sizeof(ai));
  ai.sType = TD_VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocation_size = req.size;
  ai.memory_type_index = (uint32_t)type_index;
  *out_mem = NULL;
  if (ctx->fn.allocate_memory(ctx->dev, &ai, NULL, out_mem) != TD_VK_SUCCESS ||
      *out_mem == NULL) {
    return TD_ERR_IO;
  }
  if (ctx->fn.bind_buffer(ctx->dev, *out_buf, *out_mem, 0) != TD_VK_SUCCESS) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static void destroy_image_mem(td_vkcomp *ctx, td_vk_image *image,
                              td_vk_device_memory *mem) {
  if (*mem != NULL) {
    ctx->fn.free_memory(ctx->dev, *mem, NULL);
    *mem = NULL;
  }
  if (*image != NULL) {
    ctx->fn.destroy_image(ctx->dev, *image, NULL);
    *image = NULL;
  }
}

static void destroy_buffer_mem(td_vkcomp *ctx, td_vk_buffer *buf,
                               td_vk_device_memory *mem) {
  if (*mem != NULL) {
    ctx->fn.free_memory(ctx->dev, *mem, NULL);
    *mem = NULL;
  }
  if (*buf != NULL) {
    ctx->fn.destroy_buffer(ctx->dev, *buf, NULL);
    *buf = NULL;
  }
}

static void cmd_image_barrier(td_vkcomp *ctx, td_vk_cmd_buffer cmd,
                              const vk_image_barrier_args_t *a) {
  vk_image_mem_barrier_t b;
  memset(&b, 0, sizeof(b));
  b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  b.src_access_mask = a->src_access;
  b.dst_access_mask = a->dst_access;
  b.old_layout = a->old_layout;
  b.new_layout = a->new_layout;
  b.src_queue_family_index = VK_QUEUE_FAMILY_IGNORED;
  b.dst_queue_family_index = VK_QUEUE_FAMILY_IGNORED;
  b.image = a->image;
  b.subresource_range.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
  b.subresource_range.level_count = 1;
  b.subresource_range.layer_count = 1;
  ctx->fn.cmd_pipeline_barrier(cmd, a->src_stage, a->dst_stage, 0, 0, NULL, 0,
                               NULL, 1, &b);
}

/* --- one prepared layer --------------------------------------------------- */

struct prep_layer {
  int active;
  td_vkcomp_layer_kind kind;
  td_vkcomp_rect dst;   /* clipped destination */
  int32_t src_x;        /* source offset after clipping */
  int32_t src_y;
  int32_t src_w;
  int32_t src_h;
  int solid;
  vk_clear_color_t clear;

  td_vk_image image;
  td_vk_device_memory mem;
  td_vk_buffer staging; /* shm upload buffer */
  td_vk_device_memory staging_mem;
  uint32_t staging_row_texels;
  uint32_t staging_rows;
};

static void prep_cleanup(td_vkcomp *ctx, struct prep_layer *p) {
  destroy_buffer_mem(ctx, &p->staging, &p->staging_mem);
  destroy_image_mem(ctx, &p->image, &p->mem);
}

static int prep_shm(td_vkcomp *ctx, const td_vkcomp_layer *l,
                    struct prep_layer *p) {
  if (l->pixels == NULL || l->stride <= 0 || l->src_width <= 0 ||
      l->src_height <= 0) {
    return TD_ERR_INVALID;
  }
  uint32_t vk_format = td_vkcomp_shm_vk_format(l->shm_format);
  if (vk_format == 0) {
    return TD_ERR_INVALID;
  }
  uint64_t size = (uint64_t)l->stride * (uint64_t)l->src_height;
  int rc = create_host_buffer(ctx, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                              &p->staging, &p->staging_mem);
  if (rc != TD_OK) {
    return rc;
  }
  void *map = NULL;
  if (ctx->fn.map_memory(ctx->dev, p->staging_mem, 0, size, 0, &map) !=
          TD_VK_SUCCESS ||
      map == NULL) {
    return TD_ERR_IO;
  }
  memcpy(map, l->pixels, (size_t)size);
  ctx->fn.unmap_memory(ctx->dev, p->staging_mem);

  rc = create_image(ctx, (uint32_t)l->src_width, (uint32_t)l->src_height,
                    vk_format, VK_IMAGE_TILING_OPTIMAL,
                    TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    NULL, &p->image);
  if (rc != TD_OK) {
    return rc;
  }
  rc = alloc_image_memory(ctx, p->image, NULL, &p->mem);
  if (rc != TD_OK) {
    return rc;
  }
  if (ctx->fn.bind_image(ctx->dev, p->image, p->mem, 0) != TD_VK_SUCCESS) {
    return TD_ERR_IO;
  }
  p->staging_row_texels = (uint32_t)l->stride / 4u;
  p->staging_rows = (uint32_t)l->src_height;
  return TD_OK;
}

static int prep_dmabuf(td_vkcomp *ctx, const td_vkcomp_layer *l,
                       struct prep_layer *p) {
  if (l->dmabuf_fd < 0 || l->src_width <= 0 || l->src_height <= 0) {
    return TD_ERR_INVALID;
  }
  uint32_t vk_format = td_vkcomp_drm_vk_format(l->drm_format);
  if (vk_format == 0) {
    return TD_ERR_INVALID;
  }
  int fd = dup(l->dmabuf_fd);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  /* Vulkan takes ownership of fd on success. */
  int rc = import_image(ctx, fd, (uint32_t)l->src_width,
                        (uint32_t)l->src_height, vk_format, l->modifier,
                        &p->image, &p->mem);
  if (rc != TD_OK) {
    close(fd);
    return rc;
  }
  return TD_OK;
}

static int prep_solid(td_vkcomp *ctx, const td_vkcomp_layer *l,
                      struct prep_layer *p) {
  int rc = create_image(ctx, 1, 1, TD_VK_FORMAT_B8G8R8A8_UNORM,
                        VK_IMAGE_TILING_OPTIMAL,
                        TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        NULL, &p->image);
  if (rc != TD_OK) {
    return rc;
  }
  rc = alloc_image_memory(ctx, p->image, NULL, &p->mem);
  if (rc != TD_OK) {
    return rc;
  }
  if (ctx->fn.bind_image(ctx->dev, p->image, p->mem, 0) != TD_VK_SUCCESS) {
    return TD_ERR_IO;
  }
  p->solid = 1;
  for (int i = 0; i < 4; i++) {
    p->clear.float32[i] = (float)l->rgba[i] / 255.0f;
  }
  return TD_OK;
}

/* --- render --------------------------------------------------------------- */

int td_vkcomp_render(td_vkcomp *c, int32_t width, int32_t height,
                     const td_vkcomp_layer *layers, uint32_t count,
                     td_vkcomp_frame **out) {
  if (c == NULL || out == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  if (count > 0 && layers == NULL) {
    return TD_ERR_INVALID;
  }
  *out = NULL;

  td_vk_image out_image = NULL;
  td_vk_device_memory out_mem = NULL;
  td_vk_buffer readback = NULL;
  td_vk_device_memory readback_mem = NULL;
  td_vk_cmd_pool pool = NULL;
  td_vk_cmd_buffer cmd = NULL;
  struct prep_layer *prep = NULL;
  uint8_t *pixels = NULL;
  int rc = TD_ERR_IO;

  prep = calloc(count > 0 ? count : 1, sizeof(*prep));
  if (prep == NULL) {
    return TD_ERR_NOMEM;
  }

  /* Output image: BGRA8, GPU-local. All sources (wl_shm ARGB8888/XRGB8888,
   * DRM AR24) are also BGRA in memory, so vkCmdBlitImage performs a raw
   * same-format copy. The accessor converts BGRA back to canonical RGBA. */
  rc = create_image(c, (uint32_t)width, (uint32_t)height,
                    TD_VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
                    TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    NULL, &out_image);
  if (rc != TD_OK) {
    goto done;
  }
  rc = alloc_image_memory(c, out_image, NULL, &out_mem);
  if (rc != TD_OK) {
    goto done;
  }
  if (c->fn.bind_image(c->dev, out_image, out_mem, 0) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }

  /* Readback buffer: host-visible RGBA8. */
  uint64_t frame_size = (uint64_t)width * (uint64_t)height * 4u;
  rc = create_host_buffer(c, frame_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          &readback, &readback_mem);
  if (rc != TD_OK) {
    goto done;
  }

  /* Prepare every layer (create/import/upload) before recording. */
  for (uint32_t i = 0; i < count; i++) {
    const td_vkcomp_layer *l = &layers[i];
    struct prep_layer *p = &prep[i];
    p->kind = l->kind;
    td_vkcomp_rect orig;
    orig.x = l->dst.x;
    orig.y = l->dst.y;
    orig.width = l->dst.width;
    orig.height = l->dst.height;
    if (td_vkcomp_clip_rect(&orig, width, height, &p->dst) != TD_OK) {
      continue; /* fully off-screen */
    }
    int32_t dx = p->dst.x - orig.x;
    int32_t dy = p->dst.y - orig.y;
    /* Map the clipped destination rect back into source texels; layers may be
     * scaled (a 32px panel buffer stretched across the output). */
    int32_t sw = l->src_width > 0 ? l->src_width : orig.width;
    int32_t sh = l->src_height > 0 ? l->src_height : orig.height;
    double sx = (double)sw / (double)orig.width;
    double sy = (double)sh / (double)orig.height;
    int64_t srx = (int64_t)((double)dx * sx);
    int64_t sry = (int64_t)((double)dy * sy);
    int64_t srw = (int64_t)((double)p->dst.width * sx);
    int64_t srh = (int64_t)((double)p->dst.height * sy);
    if (srx < 0) { srx = 0; }
    if (sry < 0) { sry = 0; }
    if (srw < 1) { srw = 1; }
    if (srh < 1) { srh = 1; }
    if (srx + srw > sw) { srw = sw - srx; }
    if (sry + srh > sh) { srh = sh - sry; }
    p->src_x = (int32_t)srx;
    p->src_y = (int32_t)sry;
    p->src_w = (int32_t)srw;
    p->src_h = (int32_t)srh;
    if (p->src_w <= 0 || p->src_h <= 0) {
      continue;
    }

    switch (l->kind) {
      case TD_VKCOMP_LAYER_SHM:
        rc = prep_shm(c, l, p);
        break;
      case TD_VKCOMP_LAYER_DMABUF:
        rc = prep_dmabuf(c, l, p);
        break;
      case TD_VKCOMP_LAYER_SOLID:
        /* Solid scales a 1x1 source: do not translate the source origin. */
        p->src_x = 0;
        p->src_y = 0;
        p->src_w = 1;
        p->src_h = 1;
        rc = prep_solid(c, l, p);
        break;
      default:
        rc = TD_ERR_INVALID;
        break;
    }
    if (rc != TD_OK) {
      goto done;
    }
    p->active = 1;
  }

  vk_cmd_pool_ci_t pci;
  memset(&pci, 0, sizeof(pci));
  pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pci.queue_family_index = c->family;
  if (c->fn.create_cmd_pool(c->dev, &pci, NULL, &pool) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }
  vk_cmd_alloc_t cai;
  memset(&cai, 0, sizeof(cai));
  cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cai.command_pool = pool;
  cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cai.command_buffer_count = 1;
  if (c->fn.alloc_cmd_buffers(c->dev, &cai, &cmd) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }
  vk_cmd_begin_t begin;
  memset(&begin, 0, sizeof(begin));
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (c->fn.begin_cmd(cmd, &begin) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }

  vk_image_barrier_args_t b;
  memset(&b, 0, sizeof(b));
  b.image = out_image;
  b.old_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;
  b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  b.src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
  b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  b.dst_access = VK_ACCESS_TRANSFER_WRITE_BIT;
  cmd_image_barrier(c, cmd, &b);

  vk_clear_color_t black;
  memset(&black, 0, sizeof(black));
  black.float32[3] = 1.0f;
  vk_subresource_range_t range;
  memset(&range, 0, sizeof(range));
  range.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
  range.level_count = 1;
  range.layer_count = 1;
  c->fn.cmd_clear_color(cmd, out_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        &black, 1, &range);

  for (uint32_t i = 0; i < count; i++) {
    struct prep_layer *p = &prep[i];
    if (!p->active) {
      continue;
    }
    if (p->kind == TD_VKCOMP_LAYER_SHM) {
      vk_buffer_image_copy_t cpy;
      memset(&cpy, 0, sizeof(cpy));
      cpy.buffer_row_length = p->staging_row_texels;
      cpy.buffer_image_height = p->staging_rows;
      cpy.image_subresource.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
      cpy.image_subresource.layer_count = 1;
      /* Upload the whole source image; the blit handles any scaling. */
      cpy.image_extent.width = (uint32_t)p->staging_row_texels;
      cpy.image_extent.height = (uint32_t)p->staging_rows;
      cpy.image_extent.depth = 1;

      memset(&b, 0, sizeof(b));
      b.image = p->image;
      b.old_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;
      b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      b.src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.dst_access = VK_ACCESS_TRANSFER_WRITE_BIT;
      cmd_image_barrier(c, cmd, &b);
      c->fn.cmd_buf_to_image(cmd, p->staging, p->image,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cpy);
      memset(&b, 0, sizeof(b));
      b.image = p->image;
      b.old_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      b.src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.src_access = VK_ACCESS_TRANSFER_WRITE_BIT;
      b.dst_access = VK_ACCESS_TRANSFER_READ_BIT;
      cmd_image_barrier(c, cmd, &b);
    } else if (p->kind == TD_VKCOMP_LAYER_SOLID) {
      memset(&b, 0, sizeof(b));
      b.image = p->image;
      b.old_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;
      b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      b.src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.dst_access = VK_ACCESS_TRANSFER_WRITE_BIT;
      cmd_image_barrier(c, cmd, &b);
      c->fn.cmd_clear_color(cmd, p->image,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &p->clear,
                            1, &range);
      memset(&b, 0, sizeof(b));
      b.image = p->image;
      b.old_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      b.src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.src_access = VK_ACCESS_TRANSFER_WRITE_BIT;
      b.dst_access = VK_ACCESS_TRANSFER_READ_BIT;
      cmd_image_barrier(c, cmd, &b);
    } else { /* DMABUF */
      memset(&b, 0, sizeof(b));
      b.image = p->image;
      b.old_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;
      b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      b.src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      b.dst_access = VK_ACCESS_TRANSFER_READ_BIT;
      cmd_image_barrier(c, cmd, &b);
    }

    vk_image_blit_t blit;
    memset(&blit, 0, sizeof(blit));
    blit.src_subresource.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.src_subresource.layer_count = 1;
    blit.src_offsets[0].x = p->src_x;
    blit.src_offsets[0].y = p->src_y;
    blit.src_offsets[1].x = p->src_x + p->src_w;
    blit.src_offsets[1].y = p->src_y + p->src_h;
    blit.src_offsets[1].z = 1;
    blit.dst_subresource.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.dst_subresource.layer_count = 1;
    blit.dst_offsets[0].x = p->dst.x;
    blit.dst_offsets[0].y = p->dst.y;
    blit.dst_offsets[1].x = p->dst.x + p->dst.width;
    blit.dst_offsets[1].y = p->dst.y + p->dst.height;
    blit.dst_offsets[1].z = 1;
    c->fn.cmd_blit(cmd, p->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   out_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   VK_FILTER_NEAREST);
  }

  memset(&b, 0, sizeof(b));
  b.image = out_image;
  b.old_layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  b.new_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  b.src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  b.dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  b.src_access = VK_ACCESS_TRANSFER_WRITE_BIT;
  b.dst_access = VK_ACCESS_TRANSFER_READ_BIT;
  cmd_image_barrier(c, cmd, &b);

  vk_buffer_image_copy_t out_copy;
  memset(&out_copy, 0, sizeof(out_copy));
  out_copy.image_subresource.aspect_mask = VK_IMAGE_ASPECT_COLOR_BIT;
  out_copy.image_subresource.layer_count = 1;
  out_copy.image_extent.width = (uint32_t)width;
  out_copy.image_extent.height = (uint32_t)height;
  out_copy.image_extent.depth = 1;
  c->fn.cmd_image_to_buf(cmd, out_image,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1,
                         &out_copy);

  if (c->fn.end_cmd(cmd) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }

  vk_submit_t submit;
  memset(&submit, 0, sizeof(submit));
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.cmd_count = 1;
  submit.cmd_buffers = &cmd;
  if (c->fn.queue_submit(c->queue, 1, &submit, NULL) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }
  if (c->fn.queue_wait_idle(c->queue) != TD_VK_SUCCESS) {
    rc = TD_ERR_IO;
    goto done;
  }

  pixels = malloc((size_t)frame_size);
  if (pixels == NULL) {
    rc = TD_ERR_NOMEM;
    goto done;
  }
  void *map = NULL;
  if (c->fn.map_memory(c->dev, readback_mem, 0, frame_size, 0, &map) !=
          TD_VK_SUCCESS ||
      map == NULL) {
    rc = TD_ERR_IO;
    goto done;
  }
  memcpy(pixels, map, (size_t)frame_size);
  c->fn.unmap_memory(c->dev, readback_mem);

  td_vkcomp_frame *frame = calloc(1, sizeof(*frame));
  if (frame == NULL) {
    rc = TD_ERR_NOMEM;
    goto done;
  }
  frame->width = width;
  frame->height = height;
  frame->pixels = pixels;
  pixels = NULL;
  *out = frame;
  rc = TD_OK;

done:
  if (cmd != NULL && pool != NULL) {
    c->fn.free_cmd_buffers(c->dev, pool, 1, &cmd);
  }
  if (pool != NULL) {
    c->fn.destroy_cmd_pool(c->dev, pool, NULL);
  }
  if (prep != NULL) {
    for (uint32_t i = 0; i < count; i++) {
      prep_cleanup(c, &prep[i]);
    }
    free(prep);
  }
  free(pixels);
  destroy_buffer_mem(c, &readback, &readback_mem);
  destroy_image_mem(c, &out_image, &out_mem);
  return rc;
}

/* --- frame accessors ------------------------------------------------------ */

int td_vkcomp_frame_size(const td_vkcomp_frame *f, int32_t *width,
                         int32_t *height) {
  if (f == NULL) {
    return TD_ERR_INVALID;
  }
  if (width != NULL) {
    *width = f->width;
  }
  if (height != NULL) {
    *height = f->height;
  }
  return TD_OK;
}

const uint8_t *td_vkcomp_frame_pixels(const td_vkcomp_frame *f) {
  return f != NULL ? f->pixels : NULL;
}

uint8_t *td_vkcomp_frame_pixels_mut(td_vkcomp_frame *f) {
  return f != NULL ? f->pixels : NULL;
}

uint32_t td_vkcomp_frame_pixel(const td_vkcomp_frame *f, int32_t x, int32_t y) {
  if (f == NULL || f->pixels == NULL || x < 0 || y < 0 || x >= f->width ||
      y >= f->height) {
    return 0;
  }
  /* Stored BGRA in memory; return canonical RGBA (R in the high byte). */
  const uint8_t *p = f->pixels + ((size_t)y * (size_t)f->width + (size_t)x) * 4u;
  return ((uint32_t)p[2] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[0] << 8) | (uint32_t)p[3];
}

void td_vkcomp_frame_free(td_vkcomp_frame *f) {
  if (f == NULL) {
    return;
  }
  free(f->pixels);
  free(f);
}