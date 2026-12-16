/* td-widgets.c — button / toggle / slider widgets (phase M4, plan 4.6).
 *
 * Small pure geometry + interaction models for the shell's controls, drawn from
 * the "apps" theme (square, no shadows).  Hit-testing is half-open
 * (right/bottom exclusive), matching pointer coordinates.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

int td_rect_contains(const td_rect *r, int32_t x, int32_t y) {
  if (r == NULL || r->w <= 0 || r->h <= 0) {
    return 0;
  }
  return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

/* ----------------------------------------------------------------- button */

struct td_button {
  td_rect rect;
  int has_rect;
  int enabled;
  td_button_state state;
};

td_button *td_button_create(void) {
  td_button *b = calloc(1, sizeof(*b));
  if (b == NULL) {
    return NULL;
  }
  b->enabled = 1;
  b->state = TD_BUTTON_NORMAL;
  return b;
}

void td_button_destroy(td_button *b) { free(b); }

int td_button_set_rect(td_button *b, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (b == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  b->rect.x = x;
  b->rect.y = y;
  b->rect.w = w;
  b->rect.h = h;
  b->has_rect = 1;
  return TD_OK;
}

int td_button_rect(const td_button *b, td_rect *out) {
  if (b == NULL || out == NULL || !b->has_rect) {
    return TD_ERR_INVALID;
  }
  *out = b->rect;
  return TD_OK;
}

int td_button_set_enabled(td_button *b, int enabled) {
  if (b == NULL) {
    return TD_ERR_INVALID;
  }
  b->enabled = enabled != 0;
  b->state = b->enabled ? TD_BUTTON_NORMAL : TD_BUTTON_DISABLED;
  return TD_OK;
}

int td_button_enabled(const td_button *b) { return b != NULL && b->enabled; }

int td_button_set_hover(td_button *b, int hover) {
  if (b == NULL) {
    return TD_ERR_INVALID;
  }
  if (!b->enabled) {
    b->state = TD_BUTTON_DISABLED;
    return TD_OK;
  }
  if (b->state == TD_BUTTON_PRESSED) {
    return TD_OK; /* a hover update must not cancel a press */
  }
  b->state = hover ? TD_BUTTON_HOVER : TD_BUTTON_NORMAL;
  return TD_OK;
}

td_button_state td_button_state_of(const td_button *b) {
  return b != NULL ? b->state : TD_BUTTON_DISABLED;
}

int td_button_press(td_button *b, int32_t x, int32_t y) {
  if (b == NULL) {
    return TD_ERR_INVALID;
  }
  if (!b->enabled) {
    b->state = TD_BUTTON_DISABLED;
    return TD_OK;
  }
  int inside = b->has_rect && td_rect_contains(&b->rect, x, y);
  b->state = inside ? TD_BUTTON_PRESSED : TD_BUTTON_NORMAL;
  return TD_OK;
}

int td_button_release(td_button *b, int32_t x, int32_t y) {
  if (b == NULL) {
    return TD_ERR_INVALID;
  }
  if (!b->enabled) {
    b->state = TD_BUTTON_DISABLED;
    return 0;
  }
  int inside = b->has_rect && td_rect_contains(&b->rect, x, y);
  int activated = b->state == TD_BUTTON_PRESSED && inside;
  b->state = inside ? TD_BUTTON_HOVER : TD_BUTTON_NORMAL;
  return activated ? 1 : 0;
}

/* ----------------------------------------------------------------- toggle */

struct td_toggle {
  td_rect rect;
  int has_rect;
  int on;
};

td_toggle *td_toggle_create(void) { return calloc(1, sizeof(td_toggle)); }
void td_toggle_destroy(td_toggle *t) { free(t); }

int td_toggle_set_rect(td_toggle *t, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (t == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  t->rect.x = x;
  t->rect.y = y;
  t->rect.w = w;
  t->rect.h = h;
  t->has_rect = 1;
  return TD_OK;
}

int td_toggle_rect(const td_toggle *t, td_rect *out) {
  if (t == NULL || out == NULL || !t->has_rect) {
    return TD_ERR_INVALID;
  }
  *out = t->rect;
  return TD_OK;
}

int td_toggle_set_on(td_toggle *t, int on) {
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  t->on = on != 0;
  return TD_OK;
}

int td_toggle_on(const td_toggle *t) { return t != NULL && t->on; }

int td_toggle_hit(const td_toggle *t, int32_t x, int32_t y) {
  return t != NULL && t->has_rect && td_rect_contains(&t->rect, x, y);
}

int td_toggle_click(td_toggle *t, int32_t x, int32_t y) {
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  if (td_toggle_hit(t, x, y)) {
    t->on = !t->on;
  }
  return t->on;
}

/* ----------------------------------------------------------------- slider */

struct td_slider {
  td_rect rect;
  int has_rect;
  int value;
};

td_slider *td_slider_create(void) { return calloc(1, sizeof(td_slider)); }
void td_slider_destroy(td_slider *s) { free(s); }

int td_slider_set_rect(td_slider *s, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (s == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  s->rect.x = x;
  s->rect.y = y;
  s->rect.w = w;
  s->rect.h = h;
  s->has_rect = 1;
  return TD_OK;
}

int td_slider_rect(const td_slider *s, td_rect *out) {
  if (s == NULL || out == NULL || !s->has_rect) {
    return TD_ERR_INVALID;
  }
  *out = s->rect;
  return TD_OK;
}

int td_slider_set_value(td_slider *s, int value) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  if (value < 0) {
    value = 0;
  } else if (value > 100) {
    value = 100;
  }
  s->value = value;
  return TD_OK;
}

int td_slider_value(const td_slider *s) { return s != NULL ? s->value : -1; }

int td_slider_value_at(const td_slider *s, int32_t x) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  if (!s->has_rect || s->rect.w <= 0) {
    return 0;
  }
  if (x <= s->rect.x) {
    return 0;
  }
  if (x >= s->rect.x + s->rect.w) {
    return 100;
  }
  int64_t rel = (int64_t)(x - s->rect.x) * 100;
  return (int)((rel + s->rect.w / 2) / s->rect.w);
}

int td_slider_set_from_x(td_slider *s, int32_t x) {
  int v = td_slider_value_at(s, x);
  if (v < 0) {
    return TD_ERR_INVALID;
  }
  s->value = v;
  return v;
}

int td_slider_thumb_rect(const td_slider *s, td_rect *out) {
  if (s == NULL || out == NULL || !s->has_rect) {
    return TD_ERR_INVALID;
  }
  int tw = TD_SLIDER_THUMB_W;
  if (tw > s->rect.w) {
    tw = s->rect.w;
  }
  int travel = s->rect.w - tw;
  out->x = s->rect.x + (travel * s->value) / 100;
  out->y = s->rect.y;
  out->w = tw;
  out->h = s->rect.h;
  return TD_OK;
}

int td_slider_hit(const td_slider *s, int32_t x, int32_t y) {
  return s != NULL && s->has_rect && td_rect_contains(&s->rect, x, y);
}

/* ------------------------------------------------------------------- list */

struct td_list {
  td_rect rect;
  int has_rect;
  uint32_t rows;
  int32_t row_h;
};

td_list *td_list_create(void) { return calloc(1, sizeof(td_list)); }
void td_list_destroy(td_list *l) { free(l); }

int td_list_set_rect(td_list *l, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (l == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  l->rect.x = x;
  l->rect.y = y;
  l->rect.w = w;
  l->rect.h = h;
  l->has_rect = 1;
  return TD_OK;
}

int td_list_rect(const td_list *l, td_rect *out) {
  if (l == NULL || out == NULL || !l->has_rect) {
    return TD_ERR_INVALID;
  }
  *out = l->rect;
  return TD_OK;
}

int td_list_set_rows(td_list *l, uint32_t count, int32_t row_h) {
  if (l == NULL || row_h <= 0) {
    return TD_ERR_INVALID;
  }
  l->rows = count;
  l->row_h = row_h;
  return TD_OK;
}

uint32_t td_list_rows(const td_list *l) { return l != NULL ? l->rows : 0; }
int32_t td_list_row_h(const td_list *l) { return l != NULL ? l->row_h : 0; }

int td_list_visible_rows(const td_list *l) {
  if (l == NULL || !l->has_rect || l->row_h <= 0) {
    return 0;
  }
  return l->rect.h / l->row_h;
}

int td_list_row_rect(const td_list *l, uint32_t i, td_rect *out) {
  if (l == NULL || out == NULL || !l->has_rect || l->row_h <= 0) {
    return TD_ERR_INVALID;
  }
  if (i >= l->rows) {
    return TD_ERR_NOTFOUND;
  }
  int32_t top = l->rect.y + (int32_t)(i * (uint32_t)l->row_h);
  if (top >= l->rect.y + l->rect.h) {
    return TD_ERR_NOTFOUND; /* fully scrolled out of view */
  }
  int32_t h = l->row_h;
  if (top + h > l->rect.y + l->rect.h) {
    h = l->rect.y + l->rect.h - top; /* clip the last partial row */
  }
  out->x = l->rect.x;
  out->y = top;
  out->w = l->rect.w;
  out->h = h;
  return TD_OK;
}

int td_list_hit_row(const td_list *l, int32_t x, int32_t y) {
  if (l == NULL || !l->has_rect || l->row_h <= 0 ||
      !td_rect_contains(&l->rect, x, y)) {
    return -1;
  }
  int row = (int)((y - l->rect.y) / l->row_h);
  if (row < 0 || (uint32_t)row >= l->rows) {
    return -1;
  }
  return row;
}

/* ----------------------------------------------------------- popup/modal */

int td_popup_rect(int32_t parent_w, int32_t parent_h, int32_t w, int32_t h,
                  td_rect *out) {
  if (out == NULL || parent_w <= 0 || parent_h <= 0 || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  out->x = (parent_w - w) / 2;
  out->y = (parent_h - h) / 2;
  out->w = w;
  out->h = h;
  return TD_OK;
}
