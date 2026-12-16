/* td-scene-render.c — draw a libtd-widget scene with the libtd-render
 * transfer compositor (phase M3).
 *
 * The scene graph is turned into td_vkcomp_layers (SHM for textured nodes,
 * SOLID for coloured nodes) in render order and composited onto a BGRA8 frame.
 * This is the bridge from "what to draw" to "pixels", using the same
 * transfer-only Vulkan path as the M2 window compositor.
 */
#include "td-widget-render.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

uint32_t td_scene_build_layers(const td_scene *s, td_vkcomp_layer *layers,
                               uint32_t max) {
  if (s == NULL || layers == NULL || max == 0) {
    return 0;
  }
  uint32_t n = 0;
  uint64_t total = td_scene_node_count(s);
  for (uint64_t i = 0; i < total && n < max; i++) {
    const td_scene_node *node = td_scene_render_node(s, i);
    if (node == NULL) {
      continue;
    }
    td_scene_node_info info;
    if (td_scene_node_get_info(node, &info) != TD_OK || !info.visible ||
        info.w <= 0 || info.h <= 0) {
      continue;
    }
    td_vkcomp_layer *l = &layers[n];
    memset(l, 0, sizeof(*l));
    l->dst.x = info.x;
    l->dst.y = info.y;
    if (info.texture != NULL) {
      int32_t tw = 0;
      int32_t th = 0;
      if (td_texture_size(info.texture, &tw, &th) != TD_OK || tw <= 0 ||
          th <= 0) {
        continue;
      }
      l->kind = TD_VKCOMP_LAYER_SHM;
      /* No scaling: the destination is cropped to the texture size. */
      l->dst.width = info.w < tw ? info.w : tw;
      l->dst.height = info.h < th ? info.h : th;
      l->src_width = tw;
      l->src_height = th;
      l->pixels = td_texture_pixels(info.texture);
      l->stride = td_texture_stride(info.texture);
      l->shm_format = td_texture_shm_format(info.texture);
    } else if (info.has_color) {
      l->kind = TD_VKCOMP_LAYER_SOLID;
      l->dst.width = info.w;
      l->dst.height = info.h;
      l->src_width = 1;
      l->src_height = 1;
      l->rgba[0] = info.color[0];
      l->rgba[1] = info.color[1];
      l->rgba[2] = info.color[2];
      l->rgba[3] = info.color[3];
    } else {
      continue;
    }
    n++;
  }
  return n;
}

int td_cursor_to_layer(const td_cursor *c, td_vkcomp_layer *out) {
  if (c == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  td_rect r;
  if (td_cursor_rect(c, &r) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  const td_texture *t = td_cursor_texture(c);
  int32_t tw = 0;
  int32_t th = 0;
  if (t == NULL || td_texture_size(t, &tw, &th) != TD_OK || tw <= 0 ||
      th <= 0) {
    return TD_ERR_NOTFOUND;
  }
  memset(out, 0, sizeof(*out));
  out->kind = TD_VKCOMP_LAYER_SHM;
  out->dst.x = r.x;
  out->dst.y = r.y;
  out->dst.width = r.w;
  out->dst.height = r.h;
  out->src_width = tw;
  out->src_height = th;
  out->pixels = td_texture_pixels(t);
  out->stride = td_texture_stride(t);
  out->shm_format = td_texture_shm_format(t);
  return TD_OK;
}

int td_scene_render(const td_scene *s, td_vkcomp *vk, int32_t width,
                    int32_t height, td_vkcomp_frame **out) {
  return td_scene_render_with_cursor(s, NULL, vk, width, height, out);
}

int td_scene_render_with_cursor(const td_scene *s, const td_cursor *cursor,
                                td_vkcomp *vk, int32_t width, int32_t height,
                                td_vkcomp_frame **out) {
  if (s == NULL || vk == NULL || out == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  uint64_t total = td_scene_node_count(s);
  /* One extra slot for the cursor layer on top. */
  td_vkcomp_layer *layers = calloc((size_t)total + 1, sizeof(*layers));
  if (layers == NULL) {
    return TD_ERR_NOMEM;
  }
  uint32_t n = td_scene_build_layers(s, layers, (uint32_t)total);
  if (cursor != NULL) {
    td_vkcomp_layer cl;
    if (td_cursor_to_layer(cursor, &cl) == TD_OK) {
      layers[n++] = cl;
    }
  }
  int rc;
  if (n == 0) {
    rc = TD_ERR_NOTFOUND;
  } else {
    rc = td_vkcomp_render(vk, width, height, layers, n, out);
  }
  free(layers);
  return rc;
}
