/* td-vkcomp.h — headless Vulkan compositor (dma-buf import + shm upload).
 *
 * This is a small transfer-only compositor: client buffers are imported as
 * VkImages (dma-buf via VK_EXT_external_memory_dma_buf /
 * VK_EXT_image_drm_format_modifier) or uploaded from CPU pixels (shm), then
 * blitted bottom->top into a BGRA8 output image (the memory byte order of
 * wl_shm ARGB8888 and DRM AR24) which is copied back to host memory.  It
 * deliberately uses no shaders/pipelines yet: composition is a sequence of
 * vkCmdBlitImage transfers, which is enough to place and stack windows and to
 * verify pixels.  Alpha blending and colour management come with the graphics
 * pipeline slice.
 *
 * The ICD is dlopen'd (see td-icd.h); libvulkan is never linked.
 */
#ifndef TD_VKCOMP_H
#define TD_VKCOMP_H

#include <stdint.h>

#include "td-kms.h"

#define TD_VKCOMP_ABI_VERSION 1u

typedef enum {
  TD_VKCOMP_LAYER_SHM = 1,
  TD_VKCOMP_LAYER_DMABUF = 2,
  TD_VKCOMP_LAYER_SOLID = 3, /* 1x1 RGBA scaled to the destination rect */
} td_vkcomp_layer_kind;

/* An integer rectangle in output space. */
typedef struct {
  int32_t x;
  int32_t y;
  int32_t width;
  int32_t height;
} td_vkcomp_rect;

/* One layer to composite.  Layers are drawn in array order (bottom..top).
 *
 * For SHM/DMABUF the source is the full buffer (width/height) and the
 * destination rect is clipped to the output; source and destination sizes are
 * expected to match (no scaling) except for SOLID. */
typedef struct {
  td_vkcomp_layer_kind kind;
  td_vkcomp_rect dst;
  /* source size (buffer size, or 1x1 for SOLID) */
  int32_t src_width;
  int32_t src_height;

  /* SHM: wl_shm format 0=ARGB8888, 1=XRGB8888; pixels are stride*height. */
  const void *pixels;
  int32_t stride;
  uint32_t shm_format;

  /* DMABUF: single-plane dma-buf (fd is duplicated; caller keeps ownership). */
  int dmabuf_fd;
  uint32_t drm_format; /* TD_KMS_FORMAT_* */
  uint64_t modifier;
  uint32_t offset;
  int32_t dmabuf_stride;

  /* SOLID: straight-alpha RGBA, 0..255. */
  uint8_t rgba[4];
} td_vkcomp_layer;

typedef struct td_vkcomp td_vkcomp;
typedef struct td_vkcomp_frame td_vkcomp_frame;

/* Pure: intersect `in` with the output rect.  Returns TD_ERR_NOTFOUND when the
 * result is empty, TD_ERR_INVALID on bad arguments. */
int td_vkcomp_clip_rect(const td_vkcomp_rect *in, int32_t out_width,
                        int32_t out_height, td_vkcomp_rect *out);

/* Pure: Vulkan format for a wl_shm format (0 when unsupported). */
uint32_t td_vkcomp_shm_vk_format(uint32_t shm_format);

/* Pure: Vulkan format for a DRM fourcc (0 when unsupported). */
uint32_t td_vkcomp_drm_vk_format(uint32_t drm_format);

/* Create a headless context from the first usable ICD (see
 * td_render_icd_candidates()).  Returns TD_ERR_NOTFOUND when no ICD/device
 * supports the required extensions. */
int td_vkcomp_create(td_vkcomp **out);
void td_vkcomp_destroy(td_vkcomp *c);

/* Human-readable device name (for evidence/degrade logs). */
const char *td_vkcomp_device_name(const td_vkcomp *c);

/* 1 when the ICD is a software rasteriser (e.g. Mesa lavapipe). */
int td_vkcomp_is_software(const td_vkcomp *c);

/* Composite `count` layers into a width x height BGRA8 frame. */
int td_vkcomp_render(td_vkcomp *c, int32_t width, int32_t height,
                     const td_vkcomp_layer *layers, uint32_t count,
                     td_vkcomp_frame **out);

int td_vkcomp_frame_size(const td_vkcomp_frame *f, int32_t *width,
                         int32_t *height);
/* Tightly-packed BGRA8 pixels (top-down), i.e. bytes B,G,R,A. */
const uint8_t *td_vkcomp_frame_pixels(const td_vkcomp_frame *f);
/* Mutable view of the same host buffer (for CPU overlays like the cursor). */
uint8_t *td_vkcomp_frame_pixels_mut(td_vkcomp_frame *f);
/* Pixel as 0xRRGGBBAA (x/y outside the frame -> 0). */
uint32_t td_vkcomp_frame_pixel(const td_vkcomp_frame *f, int32_t x, int32_t y);
void td_vkcomp_frame_free(td_vkcomp_frame *f);

#endif /* TD_VKCOMP_H */