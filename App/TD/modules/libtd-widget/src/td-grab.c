/* td-grab.c — interactive pointer grab for move/resize (phase M3).
 *
 * While a grab is active the pointer drives the grabbed window instead of the
 * window under the cursor: a title-bar drag moves it, a border drag resizes it.
 * All placement still goes through the WM, so clamping/snap-clearing apply.
 * Pure state over the WM (no scene mutation beyond the WM calls).
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

struct td_grab {
  td_wm *wm; /* not owned */
  td_scene_node *node;
  int kind;
  int active;
  int32_t start_x;
  int32_t start_y;
  int32_t node_x;
  int32_t node_y;
  int32_t node_w;
  int32_t node_h;
};

td_grab *td_grab_create(td_wm *wm) {
  if (wm == NULL) {
    return NULL;
  }
  td_grab *g = calloc(1, sizeof(*g));
  if (g != NULL) {
    g->wm = wm;
  }
  return g;
}

void td_grab_destroy(td_grab *g) { free(g); }

int td_grab_begin(td_grab *g, td_scene_node *n, td_grab_kind kind, int32_t x,
                  int32_t y) {
  if (g == NULL || g->wm == NULL || n == NULL ||
      (kind != TD_GRAB_MOVE && kind != TD_GRAB_RESIZE)) {
    return TD_ERR_INVALID;
  }
  if (!td_wm_is_managed(g->wm, n)) {
    return TD_ERR_NOTFOUND;
  }
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) != TD_OK) {
    return TD_ERR_INVALID;
  }
  g->node = n;
  g->kind = kind;
  g->active = 1;
  g->start_x = x;
  g->start_y = y;
  g->node_x = info.x;
  g->node_y = info.y;
  g->node_w = info.w;
  g->node_h = info.h;
  return TD_OK;
}

int td_grab_motion(td_grab *g, int32_t x, int32_t y) {
  if (g == NULL || !g->active || g->node == NULL) {
    return TD_ERR_INVALID;
  }
  int32_t dx = x - g->start_x;
  int32_t dy = y - g->start_y;
  int rc;
  if (g->kind == TD_GRAB_MOVE) {
    rc = td_wm_move(g->wm, g->node, g->node_x + dx, g->node_y + dy);
  } else {
    rc = td_wm_resize(g->wm, g->node, g->node_w + dx, g->node_h + dy);
  }
  if (rc != TD_OK) {
    return rc;
  }
  /* Keep the grab anchored to the window's newest geometry so repeated motion
   * deltas accumulate from the original press point, not from the last move. */
  return TD_OK;
}

int td_grab_end(td_grab *g) {
  if (g == NULL) {
    return TD_ERR_INVALID;
  }
  g->active = 0;
  g->node = NULL;
  g->kind = TD_GRAB_NONE;
  return TD_OK;
}

int td_grab_active(const td_grab *g) { return g != NULL && g->active; }

int td_grab_kind_of(const td_grab *g) {
  return g != NULL ? g->kind : TD_GRAB_NONE;
}

td_scene_node *td_grab_node(const td_grab *g) {
  return g != NULL ? g->node : NULL;
}
