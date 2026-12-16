/* td-switcher-render.c — draw the alt-tab switcher popup (phase M3).
 *
 * Turns an active td_switcher (see td-switcher.c) into vkcomp layers: a panel
 * background centred on the output, one thumbnail box per window (the window's
 * texture cropped to the box, or a flat fill when it has none), and a highlight
 * border around the selected item.  Pure layout + one GPU composite.
 */
#include "td-widget-render.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "td-render-internal.h"

td_switcher_style td_switcher_default_style(void) {
  td_switcher_style st;
  st.item_w = 160;
  st.item_h = 100;
  st.spacing = 12;
  st.padding = 12;
  st.border = 2;
  static const uint8_t panel[4] = {0x20, 0x20, 0x20, 0xE0};
  static const uint8_t highlight[4] = {0x2D, 0x5A, 0x88, 0xFF};
  static const uint8_t item[4] = {0x40, 0x40, 0x40, 0xFF};
  memcpy(st.panel, panel, 4);
  memcpy(st.highlight, highlight, 4);
  memcpy(st.item, item, 4);
  return st;
}

int td_switcher_style_valid(const td_switcher_style *st) {
  if (st == NULL || st->item_w <= 0 || st->item_h <= 0 || st->spacing < 0 ||
      st->padding < 0 || st->border < 0) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_switcher_panel_rect(const td_switcher_style *st, int32_t count,
                           int32_t width, int32_t height, td_rect *out) {
  if (td_switcher_style_valid(st) != TD_OK || out == NULL || count <= 0 ||
      width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  int32_t w = count * st->item_w + (count - 1) * st->spacing + 2 * st->padding;
  int32_t h = st->item_h + 2 * st->padding;
  out->x = (width - w) / 2;
  out->y = (height - h) / 2;
  out->w = w;
  out->h = h;
  return TD_OK;
}

/* The box for item `i`'s thumbnail. */
static td_rect item_box(const td_switcher_style *st, td_rect panel, int i) {
  td_rect r;
  r.x = panel.x + st->padding + i * (st->item_w + st->spacing);
  r.y = panel.y + st->padding;
  r.w = st->item_w;
  r.h = st->item_h;
  return r;
}

/* Emit a `border`-thick frame around `r` in `c`.  Returns layers written. */
static uint32_t emit_highlight(const td_switcher_style *st, td_rect r,
                               const uint8_t c[4], td_vkcomp_layer *layers,
                               uint32_t max) {
  int32_t b = st->border;
  if (b <= 0) {
    return 0;
  }
  uint32_t n = 0;
  td_rect top = {r.x, r.y, r.w, b};
  td_rect bottom = {r.x, r.y + r.h - b, r.w, b};
  td_rect left = {r.x, r.y, b, r.h};
  td_rect right = {r.x + r.w - b, r.y, b, r.h};
  const td_rect strips[4] = {top, bottom, left, right};
  for (int i = 0; i < 4 && n < max; i++) {
    n += td_render_emit_solid(strips[i], c, &layers[n]);
  }
  return n;
}

uint32_t td_switcher_build_layers(const td_switcher *sw,
                                  const td_switcher_style *st, int32_t width,
                                  int32_t height, td_vkcomp_layer *layers,
                                  uint32_t max) {
  if (sw == NULL || layers == NULL || max == 0 ||
      td_switcher_style_valid(st) != TD_OK) {
    return 0;
  }
  int count = td_switcher_count(sw);
  if (count <= 0) {
    return 0;
  }
  td_rect panel;
  if (td_switcher_panel_rect(st, count, width, height, &panel) != TD_OK) {
    return 0;
  }
  int selected = td_switcher_selection(sw);

  uint32_t n = 0;
  n += td_render_emit_solid(panel, st->panel, &layers[n]);

  for (int i = 0; i < count && n < max; i++) {
    td_rect box = item_box(st, panel, i);
    const td_scene_node *node = td_switcher_at(sw, i);
    td_scene_node_info info;
    int drew = 0;
    if (node != NULL && td_scene_node_get_info(node, &info) == TD_OK) {
      drew = (int)td_render_emit_payload(&info, box, &layers[n]);
    }
    if (!drew) {
      drew = (int)td_render_emit_solid(box, st->item, &layers[n]);
    }
    n += (uint32_t)drew;
  }

  if (selected >= 0 && n < max) {
    td_rect box = item_box(st, panel, selected);
    n += emit_highlight(st, box, st->highlight, &layers[n],
                        (uint32_t)(max - n));
  }
  return n;
}

int td_switcher_render(const td_switcher *sw, const td_switcher_style *st,
                       td_vkcomp *vk, int32_t width, int32_t height,
                       td_vkcomp_frame **out) {
  if (vk == NULL || out == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  /* Worst case: panel + 32 thumbnails + a 4-strip highlight. */
  td_vkcomp_layer layers[40];
  uint32_t n =
      td_switcher_build_layers(sw, st, width, height, layers,
                               (uint32_t)(sizeof(layers) / sizeof(layers[0])));
  if (n == 0) {
    return TD_ERR_NOTFOUND;
  }
  return td_vkcomp_render(vk, width, height, layers, n, out);
}
