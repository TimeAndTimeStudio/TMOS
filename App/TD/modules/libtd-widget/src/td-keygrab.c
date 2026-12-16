/* td-keygrab.c — keyboard grab model (phase M3).
 *
 * While a keyboard grab is active, key events route to the grab owner instead of
 * the focused window (interactive menus, modal dialogs).  Grabs are keyed by the
 * Wayland serial that created them: a stale end (mismatched serial) is ignored so
 * a later request cannot cancel an unrelated grab.  Pure state.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

struct td_keygrab {
  td_scene_node *owner; /* not owned */
  int active;
  uint32_t serial;
};

td_keygrab *td_keygrab_create(void) { return calloc(1, sizeof(td_keygrab)); }

void td_keygrab_destroy(td_keygrab *g) { free(g); }

int td_keygrab_begin(td_keygrab *g, td_scene_node *n, uint32_t serial) {
  if (g == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  g->owner = n;
  g->serial = serial;
  g->active = 1;
  return TD_OK;
}

int td_keygrab_end(td_keygrab *g, uint32_t serial) {
  if (g == NULL) {
    return TD_ERR_INVALID;
  }
  if (!g->active) {
    return TD_ERR_NOTFOUND;
  }
  if (serial != g->serial) {
    return TD_ERR_INVALID; /* stale end: do not drop the current grab */
  }
  g->active = 0;
  g->owner = NULL;
  return TD_OK;
}

int td_keygrab_active(const td_keygrab *g) { return g != NULL && g->active; }

td_scene_node *td_keygrab_owner(const td_keygrab *g) {
  return g != NULL ? g->owner : NULL;
}

uint32_t td_keygrab_serial(const td_keygrab *g) {
  return g != NULL ? g->serial : 0;
}

td_scene_node *td_keygrab_route(const td_keygrab *g, td_scene_node *focused) {
  if (g != NULL && g->active) {
    return g->owner;
  }
  return focused;
}
