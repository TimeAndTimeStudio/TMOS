/* td-wl-composite.c — GPU compositing of the window scene (libtd-wayland).
 *
 * Bridges the Wayland scene (td_wl_window list) to libtd-render's transfer-only
 * Vulkan compositor (td_vkcomp).  Each mapped window's retained buffer becomes a
 * layer: shm buffers are uploaded from the pool mmap, dma-buf buffers are
 * imported, and single-pixel buffers become solid fills.  Layers are composited
 * bottom->top into a BGRA8 frame which is retained on the server for pixel
 * inspection.
 *
 * The ICD is dlopen'd by td_vkcomp (libvulkan is never linked); when no usable
 * device exists the composite call reports TD_ERR_NOTFOUND and the scene model
 * still works.
 */
#include "td-wl-internal.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "td-error.h"
#include "td-vkcomp.h"
#include "cursor-shape-v1-server-protocol.h"
#include "wlr-layer-shell-unstable-v1-server-protocol.h"

/* ------------------------------------------------------ cursor sprites */

static void mask_clear(uint8_t *m) { memset(m, 0, 16 * 16); }
static void mask_on(uint8_t *m, int x, int y) {
  if (x >= 0 && x < 16 && y >= 0 && y < 16) {
    m[y * 16 + x] = 1;
  }
}
static void mask_rect(uint8_t *m, int x0, int y0, int x1, int y1) {
  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      mask_on(m, x, y);
    }
  }
}

void td_wl_cursor_sprite_set_shape(struct td_wl_server *srv, uint32_t shape) {
  if (srv == NULL) {
    return;
  }
  if (srv->cursor_sprite_ready && srv->cursor_sprite_shape == shape) {
    return;
  }
  uint8_t *m = srv->cursor_mask;
  mask_clear(m);
  srv->cursor_nrects = 0;
#define TD_CUR_RECT(rx, ry, rw, rh)                                            \
  do {                                                                         \
    if (srv->cursor_nrects < 8) {                                              \
      srv->cursor_rects[srv->cursor_nrects].x = (rx);                          \
      srv->cursor_rects[srv->cursor_nrects].y = (ry);                          \
      srv->cursor_rects[srv->cursor_nrects].w = (rw);                          \
      srv->cursor_rects[srv->cursor_nrects].h = (rh);                          \
      srv->cursor_nrects++;                                                    \
      mask_rect(m, (rx), (ry), (rx) + (rw) - 1, (ry) + (rh) - 1);              \
    }                                                                          \
  } while (0)
  switch (shape) {
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT:
      TD_CUR_RECT(7, 2, 2, 12); /* bar */
      TD_CUR_RECT(5, 2, 6, 1);  /* top serif */
      TD_CUR_RECT(5, 13, 6, 1); /* bottom serif */
      break;
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR:
      TD_CUR_RECT(7, 1, 2, 14);
      TD_CUR_RECT(1, 7, 14, 2);
      break;
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER:
      TD_CUR_RECT(4, 6, 8, 8);
      TD_CUR_RECT(2, 7, 2, 4);
      break;
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT:
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_PROGRESS:
      TD_CUR_RECT(4, 2, 8, 2);
      TD_CUR_RECT(4, 12, 8, 2);
      TD_CUR_RECT(6, 7, 4, 2);
      break;
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CELL:
      TD_CUR_RECT(4, 2, 8, 12);
      break;
    case WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT:
    default:
      TD_CUR_RECT(0, 0, 3, 3);
      TD_CUR_RECT(1, 3, 4, 3);
      TD_CUR_RECT(2, 6, 3, 3);
      TD_CUR_RECT(0, 10, 2, 4);
      break;
  }
#undef TD_CUR_RECT
  srv->cursor_sprite_ready = 1;
  srv->cursor_sprite_shape = shape;
}

static int vkcomp_ensure(td_wl_server *srv) {
  if (srv->vkcomp_tried) {
    return srv->vkcomp_ready ? TD_OK : TD_ERR_NOTFOUND;
  }
  srv->vkcomp_tried = 1;
  td_vkcomp *c = NULL;
  if (td_vkcomp_create(&c) != TD_OK || c == NULL) {
    srv->vkcomp = NULL;
    srv->vkcomp_ready = 0;
    return TD_ERR_NOTFOUND;
  }
  srv->vkcomp = c;
  srv->vkcomp_ready = 1;
  return TD_OK;
}

/* Fill a compositor layer from one retained buffer at the given destination
 * rect.  Returns TD_OK, or TD_ERR_INVALID when the buffer kind is not
 * compositable. */
static int layer_from_buffer(const struct td_wl_buffer *buf, int32_t x,
                             int32_t y, int32_t w, int32_t h,
                             td_vkcomp_layer *layer) {
  if (buf == NULL) {
    return TD_ERR_INVALID;
  }
  memset(layer, 0, sizeof(*layer));
  layer->dst.x = x;
  layer->dst.y = y;
  layer->dst.width = w;
  layer->dst.height = h;
  layer->src_width = buf->width;
  layer->src_height = buf->height;

  if (buf->kind == TD_WL_BUFFER_SHM) {
    if (buf->pool == NULL || buf->pool->data == NULL) {
      return TD_ERR_INVALID;
    }
    layer->kind = TD_VKCOMP_LAYER_SHM;
    layer->pixels = (const uint8_t *)buf->pool->data + buf->offset;
    layer->stride = buf->stride;
    layer->shm_format = buf->format;
    return TD_OK;
  }
  if (buf->kind == TD_WL_BUFFER_DMABUF) {
    if (buf->n_planes < 1 || buf->planes[0].fd < 0) {
      return TD_ERR_INVALID;
    }
    layer->kind = TD_VKCOMP_LAYER_DMABUF;
    layer->dmabuf_fd = buf->planes[0].fd;
    layer->drm_format = buf->format;
    layer->modifier = buf->planes[0].modifier;
    layer->offset = buf->planes[0].offset;
    layer->dmabuf_stride = (int32_t)buf->planes[0].stride;
    return TD_OK;
  }
  if (buf->kind == TD_WL_BUFFER_SOLID) {
    layer->kind = TD_VKCOMP_LAYER_SOLID;
    layer->src_width = 1;
    layer->src_height = 1;
    /* solid_rgba are pre-multiplied 0..UINT32_MAX; take the high byte. */
    for (int i = 0; i < 4; i++) {
      layer->rgba[i] = (uint8_t)(buf->solid_rgba[i] >> 24);
    }
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

static int layer_from_window(const struct td_wl_window *win,
                             td_vkcomp_layer *layer) {
  if (win == NULL) {
    return TD_ERR_INVALID;
  }
  return layer_from_buffer(win->buffer, win->x, win->y, win->width,
                           win->height, layer);
}

static int layer_from_layer_surface(const struct td_wl_layer_surface *l,
                                    td_vkcomp_layer *layer) {
  if (l == NULL || !l->mapped) {
    return TD_ERR_INVALID;
  }
  return layer_from_buffer(l->buffer, l->x, l->y, l->w, l->h, layer);
}

/* Append every mapped layer surface in one wlr layer band. */
static void append_layer_band(const struct td_wl_server *srv, uint32_t band,
                              td_vkcomp_layer *layers, uint32_t *count) {
  const struct td_wl_layer_surface *l;
  wl_list_for_each(l, (struct wl_list *)&srv->layer_surfaces, link) {
    if (!l->mapped || l->buffer == NULL || l->layer != band) {
      continue;
    }
    td_vkcomp_layer layer;
    if (layer_from_layer_surface(l, &layer) == TD_OK) {
      layers[(*count)++] = layer;
    }
  }
}

int td_wl_server_composite(td_wl_server *srv, int32_t width, int32_t height) {
  if (srv == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  int rc = vkcomp_ensure(srv);
  if (rc != TD_OK) {
    return rc;
  }

  /* Build the layer list bottom->top (background/bottom, windows,
   * top/overlay, cursor). */
  size_t cap = 2; /* optional cursor + slack */
  struct td_wl_window *w;
  wl_list_for_each(w, &srv->windows, link) {
    cap++;
  }
  struct td_wl_layer_surface *ls;
  wl_list_for_each(ls, &srv->layer_surfaces, link) {
    cap++;
  }
  td_vkcomp_layer *layers = calloc(cap, sizeof(*layers));
  if (layers == NULL) {
    return TD_ERR_NOMEM;
  }
  uint32_t count = 0;
  append_layer_band(srv, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, layers, &count);
  append_layer_band(srv, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, layers, &count);
  wl_list_for_each(w, &srv->windows, link) {
    if (!td_wl_window_visible(w)) {
      continue;
    }
    td_vkcomp_layer layer;
    if (layer_from_window(w, &layer) != TD_OK) {
      continue;
    }
    layers[count++] = layer;
  }
  append_layer_band(srv, ZWLR_LAYER_SHELL_V1_LAYER_TOP, layers, &count);
  append_layer_band(srv, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, layers, &count);
  td_vkcomp_frame *frame = NULL;
  rc = td_vkcomp_render((td_vkcomp *)srv->vkcomp, width, height, layers, count,
                        &frame);
  free(layers);
  if (rc != TD_OK) {
    return rc;
  }

  td_vkcomp_frame *old = srv->frame;
  srv->frame = frame;
  td_vkcomp_frame_free(old);

  /* Cursor overlay on the host frame (CPU, no extra Vulkan layers). */
  if (srv->cursor_visible) {
    int32_t fw = 0, fh = 0;
    uint8_t *px = td_vkcomp_frame_pixels_mut(frame);
    (void)td_vkcomp_frame_size(frame, &fw, &fh);
    uint8_t cr = (uint8_t)(srv->cursor_rgba >> 24);
    uint8_t cg = (uint8_t)(srv->cursor_rgba >> 16);
    uint8_t cb = (uint8_t)(srv->cursor_rgba >> 8);
    uint8_t ca = (uint8_t)srv->cursor_rgba;
    if (px != NULL && srv->cursor_sprite_ready) {
      for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
          if (!srv->cursor_mask[y * 16 + x]) {
            continue;
          }
          int32_t dx = srv->cursor_x + x;
          int32_t dy = srv->cursor_y + y;
          if (dx < 0 || dy < 0 || dx >= fw || dy >= fh) {
            continue;
          }
          uint8_t *p = px + ((size_t)dy * fw + (size_t)dx) * 4;
          p[0] = 0xFF;
          p[1] = 0xFF;
          p[2] = 0xFF;
          p[3] = 0xFF;
        }
      }
    } else if (px != NULL && srv->cursor_size > 0) {
      for (int32_t y = 0; y < srv->cursor_size; y++) {
        for (int32_t x = 0; x < srv->cursor_size; x++) {
          int32_t dx = srv->cursor_x + x;
          int32_t dy = srv->cursor_y + y;
          if (dx < 0 || dy < 0 || dx >= fw || dy >= fh) {
            continue;
          }
          uint8_t *p = px + ((size_t)dy * fw + (size_t)dx) * 4;
          p[0] = cb;
          p[1] = cg;
          p[2] = cr;
          p[3] = ca;
        }
      }
    }
  }

  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
    srv->composite_time_ns = (uint64_t)ts.tv_sec * 1000000000ull +
                             (uint64_t)ts.tv_nsec;
  } else {
    srv->composite_time_ns = 0;
  }
  srv->composites++;
  return TD_OK;
}

uint32_t td_wl_server_composited_pixel(const td_wl_server *srv, int32_t x,
                                       int32_t y) {
  if (srv == NULL || srv->frame == NULL) {
    return 0;
  }
  return td_vkcomp_frame_pixel((const td_vkcomp_frame *)srv->frame, x, y);
}

int td_wl_server_set_cursor(td_wl_server *srv, int32_t x, int32_t y,
                            int32_t size, uint32_t rgba) {
  if (srv == NULL || size <= 0) {
    return TD_ERR_INVALID;
  }
  srv->cursor_x = x;
  srv->cursor_y = y;
  srv->cursor_size = size;
  srv->cursor_rgba = rgba;
  srv->cursor_visible = 1;
  return TD_OK;
}

void td_wl_server_hide_cursor(td_wl_server *srv) {
  if (srv != NULL) {
    srv->cursor_visible = 0;
  }
}

int td_wl_server_cursor_info(const td_wl_server *srv, int32_t *x, int32_t *y,
                             int32_t *size, uint32_t *rgba) {
  if (srv == NULL) {
    return 0;
  }
  if (x != NULL) {
    *x = srv->cursor_x;
  }
  if (y != NULL) {
    *y = srv->cursor_y;
  }
  if (size != NULL) {
    *size = srv->cursor_size;
  }
  if (rgba != NULL) {
    *rgba = srv->cursor_rgba;
  }
  return srv->cursor_visible;
}

uint64_t td_wl_server_composite_count(const td_wl_server *srv) {
  return srv != NULL ? srv->composites : 0;
}

uint64_t td_wl_server_composite_time_ns(const td_wl_server *srv) {
  return srv != NULL ? srv->composite_time_ns : 0;
}

const char *td_wl_server_composite_device(const td_wl_server *srv) {
  if (srv == NULL || srv->vkcomp == NULL) {
    return "";
  }
  return td_vkcomp_device_name((const td_vkcomp *)srv->vkcomp);
}

const uint8_t *td_wl_server_composited_pixels(const td_wl_server *srv,
                                              int32_t *width, int32_t *height,
                                              size_t *stride) {
  if (srv == NULL || srv->frame == NULL) {
    return NULL;
  }
  const td_vkcomp_frame *f = (const td_vkcomp_frame *)srv->frame;
  int32_t w = 0;
  int32_t h = 0;
  if (td_vkcomp_frame_size(f, &w, &h) != TD_OK) {
    return NULL;
  }
  if (width != NULL) {
    *width = w;
  }
  if (height != NULL) {
    *height = h;
  }
  if (stride != NULL) {
    *stride = (size_t)w * 4u;
  }
  return td_vkcomp_frame_pixels(f);
}

int td_wl_server_composite_is_software(const td_wl_server *srv) {
  if (srv == NULL || srv->vkcomp == NULL) {
    return 0;
  }
  return td_vkcomp_is_software((const td_vkcomp *)srv->vkcomp);
}
