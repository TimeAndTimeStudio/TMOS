/* td-cursor-theme.c — cursor shapes and a shape->glyph theme (phase M3).
 *
 * A cursor has a logical shape (default/text/pointer/resize/...).  A theme maps
 * each shape to a glyph (a texture plus hotspot), so the compositor can swap the
 * drawn cursor when the pointer enters a window with a different shape.  Pure
 * state: the textures are owned by the caller.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static const char *const k_cursor_names[TD_CURSOR_SHAPE_COUNT] = {
    "default",   "text",       "pointer",      "grab",
    "grabbing",  "move",       "ew-resize",    "ns-resize",
    "nwse-resize", "nesw-resize", "crosshair",  "wait",
    "not-allowed",
};

const char *td_cursor_shape_name(td_cursor_shape shape) {
  if (td_cursor_shape_valid(shape) != TD_OK) {
    return NULL;
  }
  return k_cursor_names[shape];
}

int td_cursor_shape_valid(td_cursor_shape shape) {
  return shape >= 0 && shape < TD_CURSOR_SHAPE_COUNT ? TD_OK : TD_ERR_INVALID;
}

typedef struct {
  const td_texture *tex;
  int32_t hx;
  int32_t hy;
  int set;
} cursor_glyph;

struct td_cursor_theme {
  cursor_glyph glyphs[TD_CURSOR_SHAPE_COUNT];
};

td_cursor_theme *td_cursor_theme_create(void) {
  return calloc(1, sizeof(td_cursor_theme));
}

void td_cursor_theme_destroy(td_cursor_theme *t) { free(t); }

int td_cursor_theme_set(td_cursor_theme *t, td_cursor_shape shape,
                        const td_texture *tex, int32_t hotspot_x,
                        int32_t hotspot_y) {
  if (t == NULL || td_cursor_shape_valid(shape) != TD_OK) {
    return TD_ERR_INVALID;
  }
  cursor_glyph *g = &t->glyphs[shape];
  g->tex = tex;
  g->hx = hotspot_x;
  g->hy = hotspot_y;
  g->set = tex != NULL;
  return TD_OK;
}

int td_cursor_theme_lookup(const td_cursor_theme *t, td_cursor_shape shape,
                           const td_texture **tex, int32_t *hotspot_x,
                           int32_t *hotspot_y) {
  if (t == NULL || td_cursor_shape_valid(shape) != TD_OK) {
    return TD_ERR_INVALID;
  }
  const cursor_glyph *g = &t->glyphs[shape];
  if (!g->set) {
    return TD_ERR_NOTFOUND;
  }
  if (tex != NULL) {
    *tex = g->tex;
  }
  if (hotspot_x != NULL) {
    *hotspot_x = g->hx;
  }
  if (hotspot_y != NULL) {
    *hotspot_y = g->hy;
  }
  return TD_OK;
}

int td_cursor_theme_count(const td_cursor_theme *t) {
  if (t == NULL) {
    return 0;
  }
  int n = 0;
  for (int i = 0; i < TD_CURSOR_SHAPE_COUNT; i++) {
    if (t->glyphs[i].set) {
      n++;
    }
  }
  return n;
}

int td_cursor_apply_theme(td_cursor *c, const td_cursor_theme *t) {
  if (c == NULL || t == NULL) {
    return TD_ERR_INVALID;
  }
  const td_texture *tex = NULL;
  int32_t hx = 0;
  int32_t hy = 0;
  int rc = td_cursor_theme_lookup(t, td_cursor_shape_of(c), &tex, &hx, &hy);
  if (rc != TD_OK) {
    return rc;
  }
  return td_cursor_set_texture(c, tex, hx, hy);
}
