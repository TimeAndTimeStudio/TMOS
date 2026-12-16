/* td-wm-input.c — interactive WM input model for the compositor scene (M3).
 *
 * The compositor's Wayland scene has plain windows (x/y/size + stacking order)
 * but no scene-node tree, so the widget-level td_wm/td_grab pair cannot drive
 * it directly.  This is the small policy layer that does: hit-test the stack,
 * click-to-focus/raise, title-bar drag to move, Alt+bottom-right drag to
 * resize, all clamped to the work area.  Pure state, no Wayland or pixels.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

#define TD_WM_INPUT_MAX 16
#define TD_WM_INPUT_MIN_W 80
#define TD_WM_INPUT_MIN_H 48
#define TD_WM_INPUT_VISIBLE 32

struct td_wm_input {
  td_wm_input_window win[TD_WM_INPUT_MAX]; /* bottom..top */
  uint32_t count;
  td_rect work;
  int32_t title_h;
  int32_t resize_edge;
  int32_t min_w;
  int32_t min_h;
  int grab; /* td_wm_input_grab */
  uint64_t grab_id;
  int32_t press_x;
  int32_t press_y;
  td_wm_input_window start; /* grabbed window at press time */
};

td_wm_input *td_wm_input_create(void) {
  td_wm_input *in = calloc(1, sizeof(*in));
  if (in == NULL) {
    return NULL;
  }
  in->work.x = 0;
  in->work.y = 0;
  in->work.w = 1920;
  in->work.h = 1080;
  in->title_h = 24;
  in->resize_edge = 8;
  in->min_w = TD_WM_INPUT_MIN_W;
  in->min_h = TD_WM_INPUT_MIN_H;
  return in;
}

void td_wm_input_destroy(td_wm_input *in) { free(in); }

int td_wm_input_set_work_area(td_wm_input *in, int32_t x, int32_t y, int32_t w,
                              int32_t h) {
  if (in == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  in->work.x = x;
  in->work.y = y;
  in->work.w = w;
  in->work.h = h;
  return TD_OK;
}

int td_wm_input_set_title_height(td_wm_input *in, int32_t h) {
  if (in == NULL || h < 0) {
    return TD_ERR_INVALID;
  }
  in->title_h = h;
  return TD_OK;
}

int td_wm_input_set_resize_edge(td_wm_input *in, int32_t px) {
  if (in == NULL || px < 0) {
    return TD_ERR_INVALID;
  }
  in->resize_edge = px;
  return TD_OK;
}

int td_wm_input_set_min_size(td_wm_input *in, int32_t w, int32_t h) {
  if (in == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  in->min_w = w;
  in->min_h = h;
  return TD_OK;
}

int td_wm_input_reset(td_wm_input *in) {
  if (in == NULL) {
    return TD_ERR_INVALID;
  }
  in->count = 0;
  in->grab = TD_WM_INPUT_NONE;
  in->grab_id = 0;
  return TD_OK;
}

static int find(const td_wm_input *in, uint64_t id) {
  for (uint32_t i = 0; i < in->count; i++) {
    if (in->win[i].id == id) {
      return (int)i;
    }
  }
  return -1;
}

int td_wm_input_add(td_wm_input *in, uint64_t id, int32_t x, int32_t y,
                    int32_t w, int32_t h) {
  if (in == NULL || id == 0 || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  if (in->count >= TD_WM_INPUT_MAX || find(in, id) >= 0) {
    return TD_ERR_BUSY;
  }
  td_wm_input_window *e = &in->win[in->count++];
  e->id = id;
  e->x = x;
  e->y = y;
  e->w = w;
  e->h = h;
  return TD_OK;
}

int td_wm_input_update(td_wm_input *in, uint64_t id, int32_t x, int32_t y,
                       int32_t w, int32_t h) {
  int i = in != NULL ? find(in, id) : -1;
  if (i < 0) {
    return TD_ERR_NOTFOUND;
  }
  in->win[i].x = x;
  in->win[i].y = y;
  in->win[i].w = w;
  in->win[i].h = h;
  return TD_OK;
}

int td_wm_input_remove(td_wm_input *in, uint64_t id) {
  int i = in != NULL ? find(in, id) : -1;
  if (i < 0) {
    return TD_ERR_NOTFOUND;
  }
  for (uint32_t k = (uint32_t)i; k + 1 < in->count; k++) {
    in->win[k] = in->win[k + 1];
  }
  in->count--;
  if (in->grab_id == id) {
    in->grab = TD_WM_INPUT_NONE;
    in->grab_id = 0;
  }
  return TD_OK;
}

int td_wm_input_get(const td_wm_input *in, uint64_t id,
                    td_wm_input_window *out) {
  int i = in != NULL ? find(in, id) : -1;
  if (i < 0) {
    return TD_ERR_NOTFOUND;
  }
  if (out != NULL) {
    *out = in->win[i];
  }
  return TD_OK;
}

uint64_t td_wm_input_count(const td_wm_input *in) {
  return in != NULL ? in->count : 0;
}

/* Top-most window containing the point (reverse stack order). */
static int hit_test(const td_wm_input *in, int32_t x, int32_t y) {
  for (int i = (int)in->count - 1; i >= 0; i--) {
    const td_wm_input_window *w = &in->win[i];
    if (x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h) {
      return i;
    }
  }
  return -1;
}

static void raise_to_top(td_wm_input *in, int i) {
  td_wm_input_window w = in->win[i];
  for (int k = i; k + 1 < (int)in->count; k++) {
    in->win[k] = in->win[k + 1];
  }
  in->win[in->count - 1] = w;
}

uint64_t td_wm_input_press(td_wm_input *in, int32_t x, int32_t y, int alt,
                           int *raised) {
  if (raised != NULL) {
    *raised = 0;
  }
  if (in == NULL) {
    return 0;
  }
  int i = hit_test(in, x, y);
  if (i < 0) {
    in->grab = TD_WM_INPUT_NONE;
    in->grab_id = 0;
    return 0;
  }
  raise_to_top(in, i);
  in->grab_id = in->win[in->count - 1].id;
  if (raised != NULL) {
    *raised = 1;
  }
  in->press_x = x;
  in->press_y = y;
  in->start = in->win[in->count - 1];
  const td_wm_input_window *w = &in->win[in->count - 1];
  int in_title = y < w->y + in->title_h;
  int in_edge = x >= w->x + w->w - in->resize_edge &&
                y >= w->y + w->h - in->resize_edge;
  if (alt || in_edge) {
    in->grab = TD_WM_INPUT_RESIZE;
  } else if (in_title) {
    in->grab = TD_WM_INPUT_MOVE;
  } else {
    in->grab = TD_WM_INPUT_NONE;
  }
  return in->grab_id;
}

td_wm_input_grab td_wm_input_grab_kind_of(const td_wm_input *in) {
  return in != NULL ? (td_wm_input_grab)in->grab : TD_WM_INPUT_NONE;
}

uint64_t td_wm_input_grab_window(const td_wm_input *in) {
  return in != NULL ? in->grab_id : 0;
}

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

int td_wm_input_motion(td_wm_input *in, int32_t x, int32_t y,
                       td_wm_input_window *out) {
  if (in == NULL) {
    return -1;
  }
  if (in->grab == TD_WM_INPUT_NONE || in->grab_id == 0) {
    return 0;
  }
  int i = find(in, in->grab_id);
  if (i < 0) {
    in->grab = TD_WM_INPUT_NONE;
    in->grab_id = 0;
    return 0;
  }
  td_wm_input_window *w = &in->win[i];
  int32_t dx = x - in->press_x;
  int32_t dy = y - in->press_y;
  if (in->grab == TD_WM_INPUT_MOVE) {
    int32_t nx = in->start.x + dx;
    int32_t ny = in->start.y + dy;
    nx = clamp_i32(nx, in->work.x + TD_WM_INPUT_VISIBLE - w->w,
                   in->work.x + in->work.w - TD_WM_INPUT_VISIBLE);
    ny = clamp_i32(ny, in->work.y,
                   in->work.y + in->work.h - TD_WM_INPUT_VISIBLE);
    if (nx == w->x && ny == w->y) {
      return 0;
    }
    w->x = nx;
    w->y = ny;
  } else {
    int32_t nw = in->start.w + dx;
    int32_t nh = in->start.h + dy;
    nw = clamp_i32(nw, in->min_w, in->work.x + in->work.w - w->x);
    nh = clamp_i32(nh, in->min_h, in->work.y + in->work.h - w->y);
    if (nw == w->w && nh == w->h) {
      return 0;
    }
    w->w = nw;
    w->h = nh;
  }
  if (out != NULL) {
    *out = *w;
  }
  return 1;
}

td_wm_input_grab td_wm_input_release(td_wm_input *in) {
  if (in == NULL) {
    return TD_WM_INPUT_NONE;
  }
  td_wm_input_grab kind = (td_wm_input_grab)in->grab;
  in->grab = TD_WM_INPUT_NONE;
  in->grab_id = 0;
  return kind;
}