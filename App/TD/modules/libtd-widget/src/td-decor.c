/* td-decor.c — client-side window decoration geometry (phase M3).
 *
 * TD draws its own decoration (a title bar and a border) around each managed
 * window.  This file is pure geometry: it maps between a window's outer "frame"
 * rectangle and its inner client content, computes the title-bar button rects,
 * and hit-tests a point against the parts (title drag, edge resize, buttons,
 * content).  No state, no allocation — easy to unit test.
 */
#include "td-widget.h"

#include "td-error.h"

/* Small helper: does rect `r` contain (x, y)? */
static int rect_contains(td_rect r, int32_t x, int32_t y) {
  return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

td_decor_style td_decor_default_style(void) {
  td_decor_style st;
  st.border = 1;
  st.title_height = 28;
  st.button = 20;
  return st;
}

int td_decor_style_valid(const td_decor_style *st) {
  if (st == NULL || st->border < 0 || st->title_height < 0 ||
      st->button < 0) {
    return TD_ERR_INVALID;
  }
  /* A button must fit vertically in the title bar; button == 0 means none. */
  if (st->button > 0 && st->button > st->title_height) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_decor_content_rect(const td_decor_style *st, td_rect frame,
                          td_rect *content) {
  if (td_decor_style_valid(st) != TD_OK || content == NULL) {
    return TD_ERR_INVALID;
  }
  int32_t w = frame.w - 2 * st->border;
  int32_t h = frame.h - st->title_height - st->border;
  content->x = frame.x + st->border;
  content->y = frame.y + st->title_height;
  content->w = w > 0 ? w : 0;
  content->h = h > 0 ? h : 0;
  return TD_OK;
}

int td_decor_frame_rect(const td_decor_style *st, td_rect content,
                        td_rect *frame) {
  if (td_decor_style_valid(st) != TD_OK || frame == NULL || content.w < 0 ||
      content.h < 0) {
    return TD_ERR_INVALID;
  }
  frame->x = content.x - st->border;
  frame->y = content.y - st->title_height;
  frame->w = content.w + 2 * st->border;
  frame->h = content.h + st->title_height + st->border;
  return TD_OK;
}

int td_decor_button_rect(const td_decor_style *st, td_rect frame,
                         td_decor_part which, td_rect *out) {
  if (td_decor_style_valid(st) != TD_OK || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (which != TD_DECOR_CLOSE && which != TD_DECOR_MAXIMIZE &&
      which != TD_DECOR_MINIMIZE) {
    return TD_ERR_INVALID;
  }
  if (st->button == 0) {
    return TD_ERR_NOTFOUND; /* no buttons requested */
  }
  /* Buttons sit flush to the right, inset by `border`; they need 3 * button of
   * room plus that inset or they are hidden. */
  int32_t need = 3 * st->button + st->border;
  if (frame.w < need) {
    return TD_ERR_NOTFOUND;
  }
  int32_t right = frame.x + frame.w - st->border;
  int32_t close_x = right - st->button;
  int32_t max_x = close_x - st->button;
  int32_t min_x = max_x - st->button;
  out->w = st->button;
  out->h = st->button;
  out->y = frame.y + (st->title_height - st->button) / 2;
  switch (which) {
  case TD_DECOR_CLOSE:
    out->x = close_x;
    break;
  case TD_DECOR_MAXIMIZE:
    out->x = max_x;
    break;
  default:
    out->x = min_x;
    break;
  }
  return TD_OK;
}

td_decor_part td_decor_hit(const td_decor_style *st, td_rect frame, int32_t x,
                           int32_t y) {
  if (td_decor_style_valid(st) != TD_OK) {
    return TD_DECOR_NONE;
  }
  if (!rect_contains(frame, x, y)) {
    return TD_DECOR_NONE;
  }
  /* Buttons live inside the title bar, so test them before the title. */
  static const td_decor_part btns[3] = {TD_DECOR_CLOSE, TD_DECOR_MAXIMIZE,
                                        TD_DECOR_MINIMIZE};
  for (int i = 0; i < 3; i++) {
    td_rect br;
    if (td_decor_button_rect(st, frame, btns[i], &br) == TD_OK &&
        rect_contains(br, x, y)) {
      return btns[i];
    }
  }
  if (y < frame.y + st->title_height) {
    return TD_DECOR_TITLE;
  }
  td_rect content;
  if (td_decor_content_rect(st, frame, &content) == TD_OK &&
      rect_contains(content, x, y)) {
    return TD_DECOR_CONTENT;
  }
  return TD_DECOR_BORDER;
}
