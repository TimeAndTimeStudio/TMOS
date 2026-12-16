/* td-render-internal.h — shared helpers for the libtd-widget render bridges.
 *
 * Not installed; internal to the libtd-widget sources that turn scene nodes
 * into td_vkcomp layers (td-scene-render.c, td-desktop-render.c,
 * td-switcher-render.c).
 */
#ifndef TD_RENDER_INTERNAL_H
#define TD_RENDER_INTERNAL_H

#include <stddef.h>

#include "td-error.h"
#include "td-vkcomp.h"
#include "td-widget.h"

/* Emit a node's payload — a texture (SHM, cropped to the texture size, no
 * scaling) or a flat colour (SOLID) — into `dst`.  Returns 1 when a layer was
 * written, 0 when the node has nothing to draw. */
static inline uint32_t td_render_emit_payload(const td_scene_node_info *info,
                                              td_rect dst, td_vkcomp_layer *l) {
  if (info->texture != NULL) {
    int32_t tw = 0;
    int32_t th = 0;
    if (td_texture_size(info->texture, &tw, &th) != TD_OK || tw <= 0 ||
        th <= 0) {
      return 0;
    }
    for (size_t i = 0; i < sizeof(*l); i++) {
      ((unsigned char *)l)[i] = 0;
    }
    l->kind = TD_VKCOMP_LAYER_SHM;
    l->dst.x = dst.x;
    l->dst.y = dst.y;
    l->dst.width = dst.w < tw ? dst.w : tw;
    l->dst.height = dst.h < th ? dst.h : th;
    l->src_width = tw;
    l->src_height = th;
    l->pixels = td_texture_pixels(info->texture);
    l->stride = td_texture_stride(info->texture);
    l->shm_format = td_texture_shm_format(info->texture);
    return 1;
  }
  if (info->has_color) {
    for (size_t i = 0; i < sizeof(*l); i++) {
      ((unsigned char *)l)[i] = 0;
    }
    l->kind = TD_VKCOMP_LAYER_SOLID;
    l->dst.x = dst.x;
    l->dst.y = dst.y;
    l->dst.width = dst.w;
    l->dst.height = dst.h;
    l->src_width = 1;
    l->src_height = 1;
    l->rgba[0] = info->color[0];
    l->rgba[1] = info->color[1];
    l->rgba[2] = info->color[2];
    l->rgba[3] = info->color[3];
    return 1;
  }
  return 0;
}

/* Emit a 1x1 SOLID layer filling `r` with straight-alpha RGBA `c`.  Returns 1,
 * or 0 for an empty rect (so callers can skip degenerate edges). */
static inline uint32_t td_render_emit_solid(td_rect r, const uint8_t c[4],
                                            td_vkcomp_layer *l) {
  if (r.w <= 0 || r.h <= 0) {
    return 0;
  }
  for (size_t i = 0; i < sizeof(*l); i++) {
    ((unsigned char *)l)[i] = 0;
  }
  l->kind = TD_VKCOMP_LAYER_SOLID;
  l->dst.x = r.x;
  l->dst.y = r.y;
  l->dst.width = r.w;
  l->dst.height = r.h;
  l->src_width = 1;
  l->src_height = 1;
  l->rgba[0] = c[0];
  l->rgba[1] = c[1];
  l->rgba[2] = c[2];
  l->rgba[3] = c[3];
  return 1;
}

#endif /* TD_RENDER_INTERNAL_H */
