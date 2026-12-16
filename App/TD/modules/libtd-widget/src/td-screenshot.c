/* td-screenshot.c — screenshot UI state (phase M4, plan 4.6.6).
 *
 * The shell's screenshot UI: a whole-screen capture or a user-dragged region,
 * drawn square with the orange accent.  Pure state — selection rect, lifecycle
 * and the default filename (Bangkok time, via the clock model).
 */
#include "td-widget.h"

#include <stdio.h>
#include <stdlib.h>

#include "td-error.h"

struct td_screenshot {
  int active;
  td_shot_mode mode;
  int32_t screen_w;
  int32_t screen_h;
  td_rect rect;
};

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

td_screenshot *td_screenshot_create(void) {
  return calloc(1, sizeof(td_screenshot));
}

void td_screenshot_destroy(td_screenshot *s) { free(s); }

int td_screenshot_begin(td_screenshot *s, int32_t screen_w, int32_t screen_h,
                        td_shot_mode mode) {
  if (s == NULL || screen_w <= 0 || screen_h <= 0 ||
      (mode != TD_SHOT_FULL && mode != TD_SHOT_REGION)) {
    return TD_ERR_INVALID;
  }
  s->active = 1;
  s->mode = mode;
  s->screen_w = screen_w;
  s->screen_h = screen_h;
  s->rect.x = 0;
  s->rect.y = 0;
  s->rect.w = screen_w;
  s->rect.h = screen_h;
  return TD_OK;
}

int td_screenshot_drag(td_screenshot *s, int32_t x0, int32_t y0, int32_t x1,
                       int32_t y1) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  if (!s->active || s->mode != TD_SHOT_REGION) {
    return TD_OK; /* nothing to do (ignored) */
  }
  int32_t lo_x = x0 < x1 ? x0 : x1;
  int32_t hi_x = x0 < x1 ? x1 : x0;
  int32_t lo_y = y0 < y1 ? y0 : y1;
  int32_t hi_y = y0 < y1 ? y1 : y0;
  lo_x = clamp_i32(lo_x, 0, s->screen_w);
  hi_x = clamp_i32(hi_x, 0, s->screen_w);
  lo_y = clamp_i32(lo_y, 0, s->screen_h);
  hi_y = clamp_i32(hi_y, 0, s->screen_h);
  s->rect.x = lo_x;
  s->rect.y = lo_y;
  s->rect.w = hi_x - lo_x;
  s->rect.h = hi_y - lo_y;
  return TD_OK;
}

int td_screenshot_active(const td_screenshot *s) {
  return s != NULL && s->active;
}

td_shot_mode td_screenshot_mode(const td_screenshot *s) {
  return s != NULL ? s->mode : TD_SHOT_FULL;
}

int td_screenshot_rect(const td_screenshot *s, td_rect *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  *out = s->rect;
  return TD_OK;
}

int td_screenshot_confirm(td_screenshot *s) {
  if (s == NULL || !s->active) {
    return TD_ERR_INVALID;
  }
  if (s->rect.w <= 0 || s->rect.h <= 0) {
    return TD_ERR_INVALID; /* empty selection: stay active so it can be fixed */
  }
  s->active = 0;
  return TD_OK;
}

int td_screenshot_cancel(td_screenshot *s) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  s->active = 0;
  return TD_OK;
}

int td_screenshot_default_name(uint64_t unix_sec, char *buf, size_t n) {
  if (buf == NULL || n == 0) {
    return TD_ERR_INVALID;
  }
  int y = 0;
  int mo = 0;
  int d = 0;
  int wd = 0;
  int hh = 0;
  int mm = 0;
  if (td_clock_date_bangkok(unix_sec, &y, &mo, &d, &wd) != TD_OK ||
      td_clock_bangkok_hm(unix_sec, &hh, &mm) != TD_OK) {
    return TD_ERR_INVALID;
  }
  int sec = (int)((unix_sec + 25200u) % 60u);
  char tmp[80];
  int want = snprintf(tmp, sizeof(tmp), "Screenshot from %04d-%02d-%02d "
                                        "%02d-%02d-%02d.png",
                      y, mo, d, hh, mm, sec);
  if (want < 0 || (size_t)want + 1 > n) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < want; i++) {
    buf[i] = tmp[i];
  }
  buf[want] = '\0';
  return want;
}
