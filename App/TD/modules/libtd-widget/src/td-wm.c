/* td-wm.c — libtd-widget window-management policy (phase M3).
 *
 * A window manager tracks a set of scene nodes as "managed windows" and applies
 * the geometry policy a desktop needs: maximize/restore, half-screen snap, and
 * move/resize clamped to a work area (the output minus panels), plus a
 * most-recently-used focus stack for alt-tab and click-to-focus.
 *
 * It owns no scene nodes; it only mutates node geometry/visibility through the
 * public scene API, so every change goes through the scene's damage tracking.
 * Unmanage a node before removing it from (or destroying) its scene.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

/* Default work area before the compositor reports a real one. */
#define TD_WM_DEFAULT_W 1920
#define TD_WM_DEFAULT_H 1080

struct td_wm_window {
  td_scene_node *node;
  td_wm_snap snap;
  int minimized;
  int saved_valid;
  int32_t sx, sy, sw, sh; /* geometry to restore to (when snapped/maximized) */
};
typedef struct td_wm_window td_wm_window;

struct td_wm {
  struct td_wm_window *wins;
  size_t len;
  size_t cap;

  td_scene_node **mru; /* most-recently-focused first, minimized excluded */
  size_t mru_len;
  size_t mru_cap;

  int32_t wa_x, wa_y, wa_w, wa_h;
  int32_t gap;
  int32_t reserve[TD_WM_EDGE_COUNT]; /* pixels reserved per edge (panels) */
};

typedef struct {
  int32_t x, y, w, h;
} wm_box;

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
  if (hi < lo) {
    return lo;
  }
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

static int win_find(const td_wm *wm, const td_scene_node *n, size_t *out) {
  for (size_t i = 0; i < wm->len; i++) {
    if (wm->wins[i].node == n) {
      if (out != NULL) {
        *out = i;
      }
      return 1;
    }
  }
  return 0;
}

static int win_reserve(td_wm *wm, size_t need) {
  if (need <= wm->cap) {
    return TD_OK;
  }
  size_t cap = wm->cap ? wm->cap : 8;
  while (cap < need) {
    cap *= 2;
  }
  struct td_wm_window *p = realloc(wm->wins, cap * sizeof(*p));
  if (p == NULL) {
    return TD_ERR_NOMEM;
  }
  wm->wins = p;
  wm->cap = cap;
  return TD_OK;
}

static int mru_find(const td_wm *wm, const td_scene_node *n) {
  for (size_t i = 0; i < wm->mru_len; i++) {
    if (wm->mru[i] == n) {
      return (int)i;
    }
  }
  return -1;
}

static void mru_remove(td_wm *wm, const td_scene_node *n) {
  int at = mru_find(wm, n);
  if (at < 0) {
    return;
  }
  for (size_t i = (size_t)at; i + 1 < wm->mru_len; i++) {
    wm->mru[i] = wm->mru[i + 1];
  }
  wm->mru_len--;
}

static int mru_push_front(td_wm *wm, td_scene_node *n) {
  if (mru_find(wm, n) == 0) {
    return TD_OK; /* already the most-recent */
  }
  mru_remove(wm, n);
  if (wm->mru_len == wm->mru_cap) {
    size_t cap = wm->mru_cap ? wm->mru_cap * 2 : 8;
    td_scene_node **p = realloc(wm->mru, cap * sizeof(*p));
    if (p == NULL) {
      return TD_ERR_NOMEM;
    }
    wm->mru = p;
    wm->mru_cap = cap;
  }
  for (size_t i = wm->mru_len; i > 0; i--) {
    wm->mru[i] = wm->mru[i - 1];
  }
  wm->mru[0] = n;
  wm->mru_len++;
  return TD_OK;
}

/* Work area inset by `gap` on all sides and by reserved edges (panels), and
 * never degenerate. */
static wm_box wm_inner(const td_wm *wm) {
  wm_box b;
  b.x = wm->wa_x + wm->gap + wm->reserve[TD_WM_EDGE_LEFT];
  b.y = wm->wa_y + wm->gap + wm->reserve[TD_WM_EDGE_TOP];
  b.w = wm->wa_w - 2 * wm->gap - wm->reserve[TD_WM_EDGE_LEFT] -
        wm->reserve[TD_WM_EDGE_RIGHT];
  b.h = wm->wa_h - 2 * wm->gap - wm->reserve[TD_WM_EDGE_TOP] -
        wm->reserve[TD_WM_EDGE_BOTTOM];
  if (b.w < 1) {
    b.w = 1;
  }
  if (b.h < 1) {
    b.h = 1;
  }
  return b;
}

/* Snapshot the node's geometry into the window's restore slot (once). */
static void win_save(td_wm_window *w) {
  if (w->saved_valid) {
    return;
  }
  td_scene_node_info info;
  if (td_scene_node_get_info(w->node, &info) != TD_OK) {
    return;
  }
  w->sx = info.x;
  w->sy = info.y;
  w->sw = info.w;
  w->sh = info.h;
  w->saved_valid = 1;
}

/* Set geometry clamped so the node stays inside the inner work area. */
static int win_set_geom(td_wm *wm, td_scene_node *n, int32_t x, int32_t y,
                        int32_t w, int32_t h) {
  wm_box b = wm_inner(wm);
  int32_t cw = clampi(w, 1, b.w);
  int32_t ch = clampi(h, 1, b.h);
  int32_t cx = clampi(x, b.x, b.x + b.w - cw);
  int32_t cy = clampi(y, b.y, b.y + b.h - ch);
  return td_scene_node_set_geometry(n, cx, cy, cw, ch);
}

/* A manual move/resize drops any snap/maximize state. */
static void win_unsnap(td_wm_window *w) {
  w->snap = TD_WM_SNAP_NONE;
  w->saved_valid = 0;
}

td_wm *td_wm_create(void) {
  td_wm *wm = calloc(1, sizeof(*wm));
  if (wm == NULL) {
    return NULL;
  }
  wm->wa_w = TD_WM_DEFAULT_W;
  wm->wa_h = TD_WM_DEFAULT_H;
  return wm;
}

void td_wm_destroy(td_wm *wm) {
  if (wm == NULL) {
    return;
  }
  free(wm->wins);
  free(wm->mru);
  free(wm);
}

int td_wm_set_work_area(td_wm *wm, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (wm == NULL || w < 1 || h < 1) {
    return TD_ERR_INVALID;
  }
  wm->wa_x = x;
  wm->wa_y = y;
  wm->wa_w = w;
  wm->wa_h = h;
  return TD_OK;
}

int td_wm_work_area(const td_wm *wm, td_rect *out) {
  if (wm == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  out->x = wm->wa_x;
  out->y = wm->wa_y;
  out->w = wm->wa_w;
  out->h = wm->wa_h;
  return TD_OK;
}

int td_wm_set_gap(td_wm *wm, int32_t gap) {
  if (wm == NULL || gap < 0) {
    return TD_ERR_INVALID;
  }
  wm->gap = gap;
  return TD_OK;
}

int td_wm_gap(const td_wm *wm) {
  return wm != NULL ? wm->gap : -1;
}

int td_wm_set_reserve(td_wm *wm, td_wm_edge edge, int32_t size) {
  if (wm == NULL || edge < 0 || edge >= TD_WM_EDGE_COUNT || size < 0) {
    return TD_ERR_INVALID;
  }
  wm->reserve[edge] = size;
  return TD_OK;
}

int td_wm_reserve(const td_wm *wm, td_wm_edge edge) {
  if (wm == NULL || edge < 0 || edge >= TD_WM_EDGE_COUNT) {
    return -1;
  }
  return wm->reserve[edge];
}

int td_wm_manage(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  if (win_find(wm, n, NULL)) {
    return TD_OK; /* idempotent */
  }
  if (win_reserve(wm, wm->len + 1) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  struct td_wm_window *w = &wm->wins[wm->len++];
  memset(w, 0, sizeof(*w));
  w->node = n;
  return TD_OK;
}

int td_wm_unmanage(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  for (size_t i = at; i + 1 < wm->len; i++) {
    wm->wins[i] = wm->wins[i + 1];
  }
  wm->len--;
  mru_remove(wm, n);
  return TD_OK;
}

int td_wm_is_managed(const td_wm *wm, const td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return 0;
  }
  return win_find(wm, n, NULL) ? 1 : 0;
}

uint64_t td_wm_window_count(const td_wm *wm) {
  return wm != NULL ? (uint64_t)wm->len : 0;
}

int td_wm_move(td_wm *wm, td_scene_node *n, int32_t x, int32_t y) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) != TD_OK) {
    return TD_ERR_INVALID;
  }
  win_unsnap(&wm->wins[at]);
  return win_set_geom(wm, n, x, y, info.w, info.h);
}

int td_wm_resize(td_wm *wm, td_scene_node *n, int32_t w, int32_t h) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) != TD_OK) {
    return TD_ERR_INVALID;
  }
  win_unsnap(&wm->wins[at]);
  return win_set_geom(wm, n, info.x, info.y, w, h);
}

/* Apply a full-box placement (maximize/snap) and record the snap state. */
static int win_place(td_wm *wm, td_scene_node *n, td_wm_snap snap, wm_box box) {
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  win_save(&wm->wins[at]);
  int rc = td_scene_node_set_geometry(n, box.x, box.y, box.w, box.h);
  if (rc == TD_OK) {
    wm->wins[at].snap = snap;
    wm->wins[at].minimized = 0;
    td_scene_node_set_visible(n, 1);
  }
  return rc;
}

int td_wm_maximize(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  return win_place(wm, n, TD_WM_SNAP_MAX, wm_inner(wm));
}

int td_wm_snap_to(td_wm *wm, td_scene_node *n, td_wm_snap where) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  wm_box b = wm_inner(wm);
  wm_box dst = b;
  switch (where) {
    case TD_WM_SNAP_NONE:
      return td_wm_restore(wm, n);
    case TD_WM_SNAP_LEFT:
      dst.w = b.w / 2;
      break;
    case TD_WM_SNAP_RIGHT:
      dst.w = b.w - b.w / 2;
      dst.x = b.x + b.w - dst.w;
      break;
    case TD_WM_SNAP_TOP:
      dst.h = b.h / 2;
      break;
    case TD_WM_SNAP_MAX:
      break;
    default:
      return TD_ERR_INVALID;
  }
  if (dst.w < 1) {
    dst.w = 1;
  }
  if (dst.h < 1) {
    dst.h = 1;
  }
  return win_place(wm, n, where, dst);
}

int td_wm_restore(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  struct td_wm_window *w = &wm->wins[at];
  int was_minimized = w->minimized;
  if (w->saved_valid) {
    win_set_geom(wm, n, w->sx, w->sy, w->sw, w->sh);
  }
  w->snap = TD_WM_SNAP_NONE;
  w->saved_valid = 0;
  w->minimized = 0;
  td_scene_node_set_visible(n, 1);
  if (was_minimized) {
    return mru_push_front(wm, n);
  }
  return TD_OK;
}

int td_wm_minimize(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  wm->wins[at].minimized = 1;
  td_scene_node_set_visible(n, 0);
  mru_remove(wm, n);
  return TD_OK;
}

td_wm_snap td_wm_snap_state(const td_wm *wm, const td_scene_node *n) {
  size_t at;
  if (wm == NULL || n == NULL || !win_find(wm, n, &at)) {
    return TD_WM_SNAP_NONE;
  }
  return wm->wins[at].snap;
}

int td_wm_is_maximized(const td_wm *wm, const td_scene_node *n) {
  return td_wm_snap_state(wm, n) == TD_WM_SNAP_MAX ? 1 : 0;
}

int td_wm_is_minimized(const td_wm *wm, const td_scene_node *n) {
  size_t at;
  if (wm == NULL || n == NULL || !win_find(wm, n, &at)) {
    return 0;
  }
  return wm->wins[at].minimized ? 1 : 0;
}

int td_wm_focus(td_wm *wm, td_scene_node *n) {
  if (wm == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  size_t at;
  if (!win_find(wm, n, &at)) {
    return TD_ERR_NOTFOUND;
  }
  wm->wins[at].minimized = 0;
  td_scene_node_set_visible(n, 1);
  td_scene_node_raise(n); /* bring the focused window to the top of its layer */
  return mru_push_front(wm, n);
}

td_scene_node *td_wm_focused(td_wm *wm) {
  if (wm == NULL || wm->mru_len == 0) {
    return NULL;
  }
  return wm->mru[0];
}

td_scene_node *td_wm_focus_next(td_wm *wm) {
  if (wm == NULL || wm->mru_len == 0) {
    return NULL;
  }
  if (wm->mru_len > 1) {
    td_scene_node *front = wm->mru[0];
    for (size_t i = 1; i < wm->mru_len; i++) {
      wm->mru[i - 1] = wm->mru[i];
    }
    wm->mru[wm->mru_len - 1] = front;
  }
  td_scene_node *n = wm->mru[0];
  td_scene_node_raise(n);
  return n;
}

uint64_t td_wm_stack_count(const td_wm *wm) {
  return wm != NULL ? (uint64_t)wm->mru_len : 0;
}

td_scene_node *td_wm_stack_at(const td_wm *wm, uint64_t index) {
  if (wm == NULL || index >= wm->mru_len) {
    return NULL;
  }
  return wm->mru[index];
}

int td_wm_tile(td_wm *wm, int columns, int *placed) {
  if (wm == NULL || columns < 1) {
    return TD_ERR_INVALID;
  }
  if (placed != NULL) {
    *placed = 0;
  }
  /* Count the windows that participate (minimized ones stay put). */
  int n = 0;
  for (size_t i = 0; i < wm->len; i++) {
    if (!wm->wins[i].minimized) {
      n++;
    }
  }
  if (n == 0) {
    return TD_OK;
  }
  int rows = (n + columns - 1) / columns;
  wm_box b = wm_inner(wm);
  int32_t cell_w = b.w / columns;
  int32_t cell_h = b.h / rows;
  if (cell_w < 1) {
    cell_w = 1;
  }
  if (cell_h < 1) {
    cell_h = 1;
  }

  int k = 0;
  for (size_t i = 0; i < wm->len; i++) {
    struct td_wm_window *w = &wm->wins[i];
    if (w->minimized) {
      continue;
    }
    int col = k % columns;
    int row = k / columns;
    int32_t x = b.x + col * cell_w;
    int32_t y = b.y + row * cell_h;
    /* The last column/row absorb the rounding remainder. */
    int32_t cw = (col == columns - 1) ? (b.x + b.w - x) : cell_w;
    int32_t ch = (row == rows - 1) ? (b.y + b.h - y) : cell_h;
    win_unsnap(w);
    td_scene_node_set_geometry(w->node, x, y, cw, ch);
    td_scene_node_set_visible(w->node, 1);
    k++;
  }
  if (placed != NULL) {
    *placed = n;
  }
  return TD_OK;
}
