/* td-decor-render.c — draw a client-side window decoration (phase M3).
 *
 * Turns the pure decoration geometry (td-decor.c) into vkcomp layers: a border
 * (top/left/right/bottom), a title bar (active/inactive colour) and the three
 * title-bar buttons, all as SOLID layers.  The client content is not drawn here
 * — a caller composites it on top of the decoration's content rect — so this
 * layer set can be tested on its own or merged into a scene.
 */
#include "td-widget-render.h"

#include <string.h>

#include "td-error.h"

td_decor_colors td_decor_default_colors(void) {
  td_decor_colors c;
  /* Opaque border, a darker title bar, and traffic-light buttons. */
  static const uint8_t border[4] = {0x30, 0x30, 0x30, 0xFF};
  static const uint8_t title[4] = {0x4A, 0x4A, 0x4A, 0xFF};
  static const uint8_t title_active[4] = {0x2D, 0x5A, 0x88, 0xFF};
  static const uint8_t close[4] = {0xE0, 0x40, 0x40, 0xFF};
  static const uint8_t maximize[4] = {0xE0, 0xB0, 0x30, 0xFF};
  static const uint8_t minimize[4] = {0x40, 0xC0, 0x50, 0xFF};
  memcpy(c.border, border, 4);
  memcpy(c.title, title, 4);
  memcpy(c.title_active, title_active, 4);
  memcpy(c.close, close, 4);
  memcpy(c.maximize, maximize, 4);
  memcpy(c.minimize, minimize, 4);
  return c;
}

int td_decor_colors_valid(const td_decor_colors *c) {
  return c != NULL ? TD_OK : TD_ERR_INVALID;
}

static int push_solid(td_vkcomp_layer *l, td_rect r, const uint8_t c[4]) {
  if (r.w <= 0 || r.h <= 0) {
    return 0; /* degenerate edge (e.g. zero border) — skip */
  }
  memset(l, 0, sizeof(*l));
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

uint32_t td_decor_build_layers(const td_decor_style *st, td_rect frame,
                               const td_decor_colors *colors, int active,
                               td_vkcomp_layer *layers, uint32_t max) {
  if (td_decor_style_valid(st) != TD_OK ||
      td_decor_colors_valid(colors) != TD_OK || layers == NULL || max == 0) {
    return 0;
  }
  uint32_t n = 0;
  const uint8_t *title = active ? colors->title_active : colors->title;
  int32_t b = st->border;

  /* Border: top strip (between the corner posts), full-height posts, bottom. */
#define PUSH(rect, col)                                                        \
  do {                                                                         \
    if (n < max) {                                                             \
      n += (uint32_t)push_solid(&layers[n], (rect), (col));                    \
    }                                                                          \
  } while (0)

  td_rect top = {frame.x + b, frame.y, frame.w - 2 * b, b};
  td_rect left = {frame.x, frame.y, b, frame.h};
  td_rect right = {frame.x + frame.w - b, frame.y, b, frame.h};
  td_rect bottom = {frame.x, frame.y + frame.h - b, frame.w, b};
  PUSH(top, colors->border);
  PUSH(left, colors->border);
  PUSH(right, colors->border);
  PUSH(bottom, colors->border);

  /* Title bar, inset by the border. */
  td_rect title_r = {frame.x + b, frame.y + b, frame.w - 2 * b,
                     st->title_height - b};
  PUSH(title_r, title);

  /* Buttons, drawn on top of the title bar. */
  static const td_decor_part btns[3] = {TD_DECOR_CLOSE, TD_DECOR_MAXIMIZE,
                                        TD_DECOR_MINIMIZE};
  const uint8_t *btn_cols[3] = {colors->close, colors->maximize,
                                colors->minimize};
  for (int i = 0; i < 3; i++) {
    td_rect br;
    if (td_decor_button_rect(st, frame, btns[i], &br) == TD_OK) {
      PUSH(br, btn_cols[i]);
    }
  }
#undef PUSH
  return n;
}

int td_decor_render(const td_decor_style *st, td_rect frame,
                    const td_decor_colors *colors, int active, td_vkcomp *vk,
                    int32_t width, int32_t height, td_vkcomp_frame **out) {
  if (vk == NULL || out == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  td_vkcomp_layer layers[8];
  uint32_t n = td_decor_build_layers(st, frame, colors, active, layers, 8);
  if (n == 0) {
    return TD_ERR_NOTFOUND;
  }
  return td_vkcomp_render(vk, width, height, layers, n, out);
}
