/* td-desktop-render.c — compose decorated windows and a desktop with the
 * libtd-render transfer compositor (phase M3).
 *
 * Two bridges on top of td-scene-render.c:
 *
 *   td_window_build_layers  turns one managed window — a scene node whose
 *                           geometry is the outer frame — into the decoration
 *                           layers (border/title/buttons) plus the client
 *                           content drawn inside the content rect.
 *
 *   td_desktop_render       walks the scene in render order, decorates the
 *                           nodes the WM manages (active = focused window),
 *                           draws the rest plainly, then puts the cursor on
 *                           top, and composites everything onto one frame.
 *
 *   td_desktop_render_shifted  the same, with every layer shifted horizontally
 *                           by `shift_x` — used to slide a workspace during a
 *                           switch transition (offsets from td-transition.c).
 *
 *   td_desktop_render_panels  the same, plus panels/overlays composited in
 *                           their bands around the windows (background/bottom
 *                           under the windows, top/overlay above them but under
 *                           the cursor) — for layer-shell surfaces.
 *
 * Content is cropped to the texture size (no scaling), matching the scene
 * renderer.  Pure apart from the final GPU render.
 */
#include "td-widget-render.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "td-render-internal.h"

uint32_t td_window_build_layers(const td_decor_style *st,
                                const td_decor_colors *colors, td_rect frame,
                                int active, const td_scene_node_info *info,
                                td_vkcomp_layer *layers, uint32_t max) {
  if (td_decor_style_valid(st) != TD_OK ||
      td_decor_colors_valid(colors) != TD_OK || info == NULL ||
      layers == NULL || max == 0 || frame.w <= 0 || frame.h <= 0) {
    return 0;
  }

  uint32_t n = td_decor_build_layers(st, frame, colors, active, layers, max);
  if (n >= max) {
    return n;
  }

  /* Client content sits inside the decoration's content rect. */
  td_rect content;
  if (td_decor_content_rect(st, frame, &content) == TD_OK && content.w > 0 &&
      content.h > 0) {
    n += td_render_emit_payload(info, content, &layers[n]);
  }
  return n;
}

int td_desktop_render(const td_scene *scene, td_wm *wm,
                      const td_decor_style *st, const td_decor_colors *colors,
                      const td_cursor *cursor, td_vkcomp *vk, int32_t width,
                      int32_t height, td_vkcomp_frame **out) {
  return td_desktop_render_shifted(scene, wm, st, colors, cursor, 0, vk, width,
                                   height, out);
}

/* Emit one panel's payload into `l`; returns 1 when a layer was written. */
static uint32_t emit_panel(const td_widget_panel *p, td_vkcomp_layer *l) {
  td_scene_node_info info;
  memset(&info, 0, sizeof(info));
  info.texture = p->texture;
  info.has_color = p->has_color;
  memcpy(info.color, p->color, sizeof(info.color));
  return td_render_emit_payload(&info, p->rect, l);
}

/* Shared desktop composition.  `shift_x` slides every layer; `panels` are
 * composited in their bands around the windows. */
static int desktop_render_impl(const td_scene *scene, td_wm *wm,
                               const td_decor_style *st,
                               const td_decor_colors *colors,
                               const td_cursor *cursor, int32_t shift_x,
                               const td_widget_panel *panels, int panel_count,
                               td_vkcomp *vk, int32_t width, int32_t height,
                               td_vkcomp_frame **out) {
  if (scene == NULL || vk == NULL || out == NULL || width <= 0 || height <= 0 ||
      panel_count < 0 || (panel_count > 0 && panels == NULL)) {
    return TD_ERR_INVALID;
  }
  *out = NULL;

  uint64_t total = td_scene_node_count(scene);
  /* Worst case per node: decoration (4 border + title + 3 buttons) + content. */
  size_t cap = (size_t)total * 9 + (size_t)panel_count + 1;
  td_vkcomp_layer *layers = calloc(cap, sizeof(*layers));
  if (layers == NULL) {
    return TD_ERR_NOMEM;
  }

  uint32_t n = 0;

  /* Background/bottom panels first (under every window). */
  for (int pass = 0; pass < 2; pass++) {
    td_panel_band want = pass == 0 ? TD_PANEL_BACKGROUND : TD_PANEL_BOTTOM;
    for (int i = 0; i < panel_count && n < cap; i++) {
      if (panels[i].band == want) {
        n += emit_panel(&panels[i], &layers[n]);
      }
    }
  }

  td_scene_node *focused = td_wm_focused(wm);
  for (uint64_t i = 0; i < total && n < cap; i++) {
    const td_scene_node *node = td_scene_render_node(scene, i);
    if (node == NULL) {
      continue;
    }
    td_scene_node_info info;
    if (td_scene_node_get_info(node, &info) != TD_OK || !info.visible ||
        info.w <= 0 || info.h <= 0) {
      continue;
    }
    info.x += shift_x; /* slide the whole workspace */
    int managed = td_wm_is_managed(wm, node);
    if (managed && st != NULL && colors != NULL) {
      td_rect frame = {info.x, info.y, info.w, info.h};
      n += td_window_build_layers(st, colors, frame, node == focused, &info,
                                  &layers[n], (uint32_t)(cap - n));
    } else {
      n += td_render_emit_payload(&info,
                                  (td_rect){info.x, info.y, info.w, info.h},
                                  &layers[n]);
    }
  }

  /* Top/overlay panels last (above the windows, under the cursor). */
  for (int pass = 0; pass < 2; pass++) {
    td_panel_band want = pass == 0 ? TD_PANEL_TOP : TD_PANEL_OVERLAY;
    for (int i = 0; i < panel_count && n < cap; i++) {
      if (panels[i].band == want) {
        n += emit_panel(&panels[i], &layers[n]);
      }
    }
  }

  if (cursor != NULL && n < cap) {
    td_vkcomp_layer cl;
    if (td_cursor_to_layer(cursor, &cl) == TD_OK) {
      cl.dst.x += shift_x;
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

int td_desktop_render_shifted(const td_scene *scene, td_wm *wm,
                              const td_decor_style *st,
                              const td_decor_colors *colors,
                              const td_cursor *cursor, int32_t shift_x,
                              td_vkcomp *vk, int32_t width, int32_t height,
                              td_vkcomp_frame **out) {
  return desktop_render_impl(scene, wm, st, colors, cursor, shift_x, NULL, 0,
                             vk, width, height, out);
}

int td_desktop_render_panels(const td_scene *scene, td_wm *wm,
                             const td_decor_style *st,
                             const td_decor_colors *colors,
                             const td_cursor *cursor,
                             const td_widget_panel *panels, int panel_count,
                             td_vkcomp *vk, int32_t width, int32_t height,
                             td_vkcomp_frame **out) {
  return desktop_render_impl(scene, wm, st, colors, cursor, 0, panels,
                             panel_count, vk, width, height, out);
}
