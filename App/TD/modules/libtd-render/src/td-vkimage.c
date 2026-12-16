/* td-vkimage.c — create/export a dmabuf-backed Vulkan scanout image. */
#include "td-vkimage.h"

#include <string.h>

#include "td-core.h"
#include "td-error.h"

/* --- Vulkan ABI mirrors (layouts from vulkan_core.h) ---------------------- */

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
  uint32_t handle_types;
} vk_export_alloc_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  td_vk_device_memory memory;
  uint32_t handle_type;
} vk_memory_get_fd_t;

typedef struct {
  uint32_t sType;
  const void *pNext;
  uint32_t aspect_mask;
  uint32_t mip_level;
  uint32_t array_layer;
} vk_subresource_t;

typedef struct {
  uint64_t offset;
  uint64_t size;
  uint64_t row_pitch;
  uint64_t array_pitch;
  uint64_t depth_pitch;
} vk_subresource_layout_t;

typedef struct {
  uint32_t sType;
  void *pNext;
  uint64_t modifier;
} vk_drm_modifier_props_t;

typedef td_vk_result (*pf_create_image)(td_vk_device, const vk_image_ci_t *,
                                        const void *, td_vk_image *);
typedef void (*pf_destroy_image)(td_vk_device, td_vk_image, const void *);
typedef void (*pf_image_mem_req)(td_vk_device, td_vk_image, vk_memory_req_t *);
typedef td_vk_result (*pf_allocate_memory)(td_vk_device, const vk_memory_alloc_t *,
                                           const void *, td_vk_device_memory *);
typedef void (*pf_free_memory)(td_vk_device, td_vk_device_memory, const void *);
typedef td_vk_result (*pf_bind_image)(td_vk_device, td_vk_image,
                                      td_vk_device_memory, uint64_t);
typedef td_vk_result (*pf_get_memory_fd)(td_vk_device, const vk_memory_get_fd_t *,
                                         int *);
typedef void (*pf_image_subresource_layout)(td_vk_device, td_vk_image,
                                            const vk_subresource_t *,
                                            vk_subresource_layout_t *);
typedef td_vk_result (*pf_drm_modifier_props)(td_vk_device, td_vk_image,
                                              vk_drm_modifier_props_t *);

/* --- pure helpers --------------------------------------------------------- */

uint32_t td_vk_format_to_drm_fourcc(uint32_t vk_format) {
  switch (vk_format) {
    case TD_VK_FORMAT_B8G8R8A8_UNORM:
      return TD_KMS_FORMAT_ARGB8888; /* 'AR24' */
    case TD_VK_FORMAT_R8G8B8A8_UNORM:
      return TD_KMS_FORMAT_ABGR8888; /* 'AB24' */
    default:
      return 0;
  }
}

static const char *const g_scanout_exts[] = {
    "VK_KHR_external_memory",
    "VK_KHR_external_memory_fd",
    "VK_EXT_external_memory_dma_buf",
    "VK_EXT_image_drm_format_modifier",
    NULL,
};

const char *const *td_vk_scanout_device_extensions(void) {
  return g_scanout_exts;
}

/* --- hardware path -------------------------------------------------------- */

int td_vk_create_scanout_image(td_vk_icd *vk, td_vk_instance inst,
                               td_vk_physdev phys, td_vk_device dev,
                               uint32_t width, uint32_t height,
                               uint32_t vk_format, const uint64_t *modifiers,
                               uint32_t modifier_count,
                               td_vk_scanout_image *out) {
  if (vk == NULL || inst == NULL || phys == NULL || dev == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (width == 0 || height == 0 || modifier_count == 0 || modifiers == NULL) {
    return TD_ERR_INVALID;
  }
  uint32_t fourcc = td_vk_format_to_drm_fourcc(vk_format);
  if (fourcc == 0) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  out->dmabuf_fd = -1;

  pf_create_image create_image =
      (pf_create_image)vk->get_proc(inst, "vkCreateImage");
  pf_image_mem_req image_mem_req = (pf_image_mem_req)vk->get_proc(
      inst, "vkGetImageMemoryRequirements");
  pf_allocate_memory allocate = (pf_allocate_memory)vk->get_proc(
      inst, "vkAllocateMemory");
  pf_bind_image bind = (pf_bind_image)vk->get_proc(inst, "vkBindImageMemory");
  pf_get_memory_fd get_fd = (pf_get_memory_fd)vk->get_proc(
      inst, "vkGetMemoryFdKHR");
  if (create_image == NULL || image_mem_req == NULL || allocate == NULL ||
      bind == NULL || get_fd == NULL) {
    return TD_ERR_NOTFOUND;
  }

  vk_drm_modifier_list_t mod_list;
  memset(&mod_list, 0, sizeof(mod_list));
  mod_list.sType =
      TD_VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT;
  mod_list.modifier_count = modifier_count;
  mod_list.p_modifiers = modifiers;

  vk_external_image_ci_t ext_img;
  memset(&ext_img, 0, sizeof(ext_img));
  ext_img.sType = TD_VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
  ext_img.pNext = &mod_list;
  ext_img.handle_types = TD_VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

  vk_image_ci_t ici;
  memset(&ici, 0, sizeof(ici));
  ici.sType = TD_VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.pNext = &ext_img;
  ici.image_type = TD_VK_IMAGE_TYPE_2D;
  ici.format = vk_format;
  ici.extent[0] = width;
  ici.extent[1] = height;
  ici.extent[2] = 1;
  ici.mip_levels = 1;
  ici.array_layers = 1;
  ici.samples = TD_VK_SAMPLE_COUNT_1_BIT;
  ici.tiling = TD_VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
  ici.usage = TD_VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
              TD_VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  ici.sharing_mode = TD_VK_SHARING_MODE_EXCLUSIVE;
  ici.initial_layout = TD_VK_IMAGE_LAYOUT_UNDEFINED;

  td_vk_image image = NULL;
  if (create_image(dev, &ici, NULL, &image) != TD_VK_SUCCESS || image == NULL) {
    return TD_ERR_IO;
  }

  vk_memory_req_t req;
  memset(&req, 0, sizeof(req));
  image_mem_req(dev, image, &req);

  td_vk_phys_memory mem;
  int type_index = -1;
  if (td_vk_get_phys_memory(vk, phys, &mem) == TD_OK) {
    type_index = td_vk_pick_memory_type(&mem, req.memory_type_bits,
                                        TD_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type_index < 0) {
      type_index = td_vk_pick_memory_type(&mem, req.memory_type_bits, 0);
    }
  }
  if (type_index < 0) {
    pf_destroy_image di = (pf_destroy_image)vk->get_proc(inst, "vkDestroyImage");
    if (di != NULL) {
      di(dev, image, NULL);
    }
    return TD_ERR_NOTFOUND;
  }

  vk_dedicated_alloc_t dedicated;
  memset(&dedicated, 0, sizeof(dedicated));
  dedicated.sType = TD_VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
  dedicated.image = image;

  vk_export_alloc_t export_info;
  memset(&export_info, 0, sizeof(export_info));
  export_info.sType = TD_VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
  export_info.pNext = &dedicated;
  export_info.handle_types = TD_VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

  vk_memory_alloc_t alloc;
  memset(&alloc, 0, sizeof(alloc));
  alloc.sType = TD_VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  alloc.pNext = &export_info;
  alloc.allocation_size = req.size;
  alloc.memory_type_index = (uint32_t)type_index;

  td_vk_device_memory memory = NULL;
  if (allocate(dev, &alloc, NULL, &memory) != TD_VK_SUCCESS || memory == NULL) {
    pf_destroy_image di = (pf_destroy_image)vk->get_proc(inst, "vkDestroyImage");
    if (di != NULL) {
      di(dev, image, NULL);
    }
    return TD_ERR_IO;
  }

  pf_free_memory free_mem = (pf_free_memory)vk->get_proc(inst, "vkFreeMemory");
  if (bind(dev, image, memory, 0) != TD_VK_SUCCESS) {
    if (free_mem != NULL) {
      free_mem(dev, memory, NULL);
    }
    pf_destroy_image di = (pf_destroy_image)vk->get_proc(inst, "vkDestroyImage");
    if (di != NULL) {
      di(dev, image, NULL);
    }
    return TD_ERR_IO;
  }

  vk_memory_get_fd_t fd_info;
  memset(&fd_info, 0, sizeof(fd_info));
  fd_info.sType = TD_VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
  fd_info.memory = memory;
  fd_info.handle_type = TD_VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
  int fd = -1;
  if (get_fd(dev, &fd_info, &fd) != TD_VK_SUCCESS || fd < 0) {
    if (free_mem != NULL) {
      free_mem(dev, memory, NULL);
    }
    pf_destroy_image di = (pf_destroy_image)vk->get_proc(inst, "vkDestroyImage");
    if (di != NULL) {
      di(dev, image, NULL);
    }
    return TD_ERR_IO;
  }

  uint32_t stride = 0;
  uint32_t offset = 0;
  pf_image_subresource_layout layout_fn =
      (pf_image_subresource_layout)vk->get_proc(inst,
                                                "vkGetImageSubresourceLayout");
  if (layout_fn != NULL) {
    vk_subresource_t sub;
    memset(&sub, 0, sizeof(sub));
    sub.aspect_mask = TD_VK_IMAGE_ASPECT_COLOR_BIT;
    vk_subresource_layout_t lay;
    memset(&lay, 0, sizeof(lay));
    layout_fn(dev, image, &sub, &lay);
    stride = (uint32_t)lay.row_pitch;
    offset = (uint32_t)lay.offset;
  }
  if (stride == 0) {
    stride = width * 4; /* 32-bit formats only in this path */
  }

  uint64_t modifier = modifiers[0];
  pf_drm_modifier_props props_fn = (pf_drm_modifier_props)vk->get_proc(
      inst, "vkGetImageDrmFormatModifierPropertiesEXT");
  if (props_fn != NULL) {
    vk_drm_modifier_props_t props;
    memset(&props, 0, sizeof(props));
    props.sType =
        TD_VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_PROPERTIES_EXT;
    if (props_fn(dev, image, &props) == TD_VK_SUCCESS) {
      modifier = props.modifier;
    }
  }

  out->image = image;
  out->memory = memory;
  out->dmabuf_fd = fd;
  out->width = width;
  out->height = height;
  out->vk_format = vk_format;
  out->drm_fourcc = fourcc;
  out->stride = stride;
  out->offset = offset;
  out->modifier = modifier;
  return TD_OK;
}

int td_vk_scanout_to_buffer(const td_vk_scanout_image *img,
                            td_scanout_buffer *out) {
  if (img == NULL || out == NULL || img->dmabuf_fd < 0) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  out->dmabuf_fd = img->dmabuf_fd;
  out->width = img->width;
  out->height = img->height;
  out->format = img->drm_fourcc;
  out->stride = img->stride;
  out->offset = img->offset;
  out->modifier = img->modifier;
  return TD_OK;
}

void td_vk_destroy_scanout_image(td_vk_icd *vk, td_vk_device dev,
                                 td_vk_scanout_image *img) {
  if (vk == NULL || img == NULL) {
    return;
  }
  td_vk_instance inst = vk->instance;
  pf_free_memory free_mem = (pf_free_memory)vk->get_proc(inst, "vkFreeMemory");
  pf_destroy_image destroy_image =
      (pf_destroy_image)vk->get_proc(inst, "vkDestroyImage");
  if (dev != NULL) {
    if (img->memory != NULL && free_mem != NULL) {
      free_mem(dev, img->memory, NULL);
    }
    if (img->image != NULL && destroy_image != NULL) {
      destroy_image(dev, img->image, NULL);
    }
  }
  memset(img, 0, sizeof(*img));
  img->dmabuf_fd = -1;
}
