/* td-cursor.c — pointer cursor state (phase M3, cursor rendering).
 *
 * A cursor is a texture drawn at the pointer position offset by a hotspot.  This
 * file holds the pure state (position, hotspot, visibility, texture reference)
 * and the destination-rectangle math; the compositor turns it into a layer and
 * draws it on top of the scene.  No allocation beyond the cursor itself.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

struct td_cursor {
  const td_texture *texture; /* not owned */
  int32_t hotspot_x;
  int32_t hotspot_y;
  int32_t x;
  int32_t y;
  int visible;
  td_cursor_shape shape;
  /* Auto-hide (hide-on-typing): after `hide_delay_ns` of inactivity the cursor
   * hides until the next activity.  0 disables it. */
  uint64_t hide_delay_ns;
  uint64_t hide_deadline_ns;
  int hide_armed;
  int hidden_by_timeout;
};

td_cursor *td_cursor_create(void) {
  td_cursor *c = calloc(1, sizeof(*c));
  if (c != NULL) {
    c->visible = 1;
  }
  return c;
}

void td_cursor_destroy(td_cursor *c) { free(c); }

int td_cursor_set_texture(td_cursor *c, const td_texture *t, int32_t hotspot_x,
                          int32_t hotspot_y) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  c->texture = t;
  c->hotspot_x = hotspot_x;
  c->hotspot_y = hotspot_y;
  return TD_OK;
}

const td_texture *td_cursor_texture(const td_cursor *c) {
  return c != NULL ? c->texture : NULL;
}

int td_cursor_set_position(td_cursor *c, int32_t x, int32_t y) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  c->x = x;
  c->y = y;
  return TD_OK;
}

int td_cursor_position(const td_cursor *c, int32_t *x, int32_t *y) {
  if (c == NULL || x == NULL || y == NULL) {
    return TD_ERR_INVALID;
  }
  *x = c->x;
  *y = c->y;
  return TD_OK;
}

int td_cursor_set_visible(td_cursor *c, int visible) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  c->visible = visible ? 1 : 0;
  return TD_OK;
}

int td_cursor_is_visible(const td_cursor *c) {
  return c != NULL && c->visible && !c->hidden_by_timeout;
}

int td_cursor_is_hidden(const td_cursor *c) {
  return c != NULL && c->hidden_by_timeout;
}

int td_cursor_set_hide_delay(td_cursor *c, uint64_t delay_ns) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  c->hide_delay_ns = delay_ns;
  if (delay_ns == 0) {
    c->hide_armed = 0;
    c->hidden_by_timeout = 0;
  }
  return TD_OK;
}

uint64_t td_cursor_hide_delay(const td_cursor *c) {
  return c != NULL ? c->hide_delay_ns : 0;
}

int td_cursor_activity(td_cursor *c, uint64_t now_ns) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  c->hidden_by_timeout = 0;
  if (c->hide_delay_ns > 0) {
    c->hide_armed = 1;
    c->hide_deadline_ns = now_ns + c->hide_delay_ns;
  }
  return TD_OK;
}

int td_cursor_tick(td_cursor *c, uint64_t now_ns) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  if (c->hide_delay_ns > 0 && c->hide_armed &&
      now_ns >= c->hide_deadline_ns) {
    c->hidden_by_timeout = 1;
  }
  return TD_OK;
}

int td_cursor_rect(const td_cursor *c, td_rect *out) {
  if (c == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!td_cursor_is_visible(c) || c->texture == NULL) {
    return TD_ERR_NOTFOUND;
  }
  int32_t w = 0;
  int32_t h = 0;
  if (td_texture_size(c->texture, &w, &h) != TD_OK || w <= 0 || h <= 0) {
    return TD_ERR_NOTFOUND;
  }
  out->x = c->x - c->hotspot_x;
  out->y = c->y - c->hotspot_y;
  out->w = w;
  out->h = h;
  return TD_OK;
}

int td_cursor_set_shape(td_cursor *c, td_cursor_shape shape) {
  if (c == NULL || td_cursor_shape_valid(shape) != TD_OK) {
    return TD_ERR_INVALID;
  }
  c->shape = shape;
  return TD_OK;
}

td_cursor_shape td_cursor_shape_of(const td_cursor *c) {
  return c != NULL ? c->shape : TD_CURSOR_DEFAULT;
}
