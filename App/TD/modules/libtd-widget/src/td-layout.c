/* td-layout.c — screen-anchored overlays (phase M4, plan 4.6.2 / 4.6.3).
 *
 * Where the shell's floating surfaces sit: the Control Center popup hangs from
 * the top-right under the panel, the OSD sits bottom-centre, and the power modal
 * is a 380px card centred on the screen.  Pure geometry.
 */
#include "td-widget.h"

#include "td-error.h"

static int32_t clamp0(int32_t v) { return v < 0 ? 0 : v; }

int td_layout_top_right(int32_t screen_w, int32_t panel_h, int32_t margin,
                        int32_t w, int32_t h, td_rect *out) {
  if (out == NULL || screen_w <= 0 || panel_h < 0 || margin < 0 || w <= 0 ||
      h <= 0) {
    return TD_ERR_INVALID;
  }
  out->x = clamp0(screen_w - margin - w);
  out->y = panel_h + margin;
  out->w = w;
  out->h = h;
  return TD_OK;
}

int td_layout_bottom_center(int32_t screen_w, int32_t screen_h, int32_t margin,
                            int32_t w, int32_t h, td_rect *out) {
  if (out == NULL || screen_w <= 0 || screen_h <= 0 || margin < 0 || w <= 0 ||
      h <= 0) {
    return TD_ERR_INVALID;
  }
  out->x = clamp0((screen_w - w) / 2);
  out->y = clamp0(screen_h - margin - h);
  out->w = w;
  out->h = h;
  return TD_OK;
}

int td_layout_power_modal(int32_t screen_w, int32_t screen_h, int32_t rows,
                          td_rect *out) {
  if (out == NULL || screen_w <= 0 || screen_h <= 0 || rows < 0) {
    return TD_ERR_INVALID;
  }
  int32_t h = rows * TD_CC_POWER_ROW_H + 2 * TD_CC_POWER_PAD;
  return td_popup_rect(screen_w, screen_h, TD_CC_POWER_MODAL_W, h, out);
}
