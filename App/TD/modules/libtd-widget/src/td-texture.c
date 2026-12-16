/* td-texture.c — libtd-widget CPU texture upload (phase M3).
 *
 * A texture owns a copy of client pixels (wl_shm ARGB8888/XRGB8888) so it stays
 * valid after the source buffer is gone.  The transfer compositor blits it as
 * an SHM layer; dma-buf textures arrive in a later slice.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_texture {
  int32_t width;
  int32_t height;
  int32_t stride;
  uint32_t shm_format;
  uint8_t *pixels;
};

td_texture *td_texture_create_shm(int32_t width, int32_t height,
                                  const void *pixels, int32_t stride,
                                  uint32_t shm_format) {
  if (width <= 0 || height <= 0 || pixels == NULL || shm_format > 1) {
    return NULL;
  }
  int32_t row_bytes = width * 4;
  if (stride <= 0) {
    stride = row_bytes;
  }
  if (stride < row_bytes) {
    return NULL;
  }
  size_t size = (size_t)stride * (size_t)height;
  td_texture *t = calloc(1, sizeof(*t));
  if (t == NULL) {
    return NULL;
  }
  t->pixels = malloc(size);
  if (t->pixels == NULL) {
    free(t);
    return NULL;
  }
  memcpy(t->pixels, pixels, size);
  t->width = width;
  t->height = height;
  t->stride = stride;
  t->shm_format = shm_format;
  return t;
}

void td_texture_destroy(td_texture *t) {
  if (t == NULL) {
    return;
  }
  free(t->pixels);
  free(t);
}

int td_texture_size(const td_texture *t, int32_t *width, int32_t *height) {
  if (t == NULL || width == NULL || height == NULL) {
    return TD_ERR_INVALID;
  }
  *width = t->width;
  *height = t->height;
  return TD_OK;
}

uint32_t td_texture_shm_format(const td_texture *t) {
  return t != NULL ? t->shm_format : 0;
}

int32_t td_texture_stride(const td_texture *t) {
  return t != NULL ? t->stride : 0;
}

const void *td_texture_pixels(const td_texture *t) {
  return t != NULL ? t->pixels : NULL;
}
