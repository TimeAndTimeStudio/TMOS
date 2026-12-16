/* test-wm.c — libtd-widget window-management policy (phase M3).
 *
 * Exercises managed-window tracking, move/resize clamping to the work area,
 * maximize/restore and half-screen snap (with gap), minimize, the MRU focus
 * stack + alt-tab cycling, and argument validation.  Pure software, no display.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void check_geom(const td_scene_node *n, int32_t x, int32_t y, int32_t w,
                       int32_t h) {
  td_scene_node_info i;
  CHECK_EQ_INT(td_scene_node_get_info(n, &i), TD_OK);
  CHECK_EQ_INT(i.x, x);
  CHECK_EQ_INT(i.y, y);
  CHECK_EQ_INT(i.w, w);
  CHECK_EQ_INT(i.h, h);
}

static int node_visible(const td_scene_node *n) {
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) != TD_OK) {
    return -1;
  }
  return info.visible;
}

int main(void) {
  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *c = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *d = td_scene_add(sc, TD_LAYER_NORMAL); /* never managed */
  CHECK(a != NULL && b != NULL && c != NULL && d != NULL);
  CHECK_EQ_INT(td_scene_node_set_geometry(a, 10, 20, 300, 200), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(b, 400, 20, 300, 200), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(c, 800, 20, 300, 200), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(d, 0, 0, 50, 50), TD_OK);

  td_wm *wm = td_wm_create();
  CHECK(wm != NULL);
  CHECK_EQ_INT(td_wm_window_count(wm), 0);

  /* Work area / gap: defaults, then an explicit 1920x1080 with no gap. */
  td_rect wa;
  CHECK_EQ_INT(td_wm_work_area(wm, &wa), TD_OK);
  CHECK_EQ_INT(wa.w, 1920);
  CHECK_EQ_INT(wa.h, 1080);
  CHECK_EQ_INT(td_wm_set_work_area(wm, 0, 0, 1920, 1080), TD_OK);
  CHECK_EQ_INT(td_wm_work_area(wm, &wa), TD_OK);
  CHECK_EQ_INT(wa.x, 0);
  CHECK_EQ_INT(wa.y, 0);
  CHECK_EQ_INT(td_wm_set_gap(wm, 0), TD_OK);
  CHECK_EQ_INT(td_wm_gap(wm), 0);

  /* Manage. */
  CHECK_EQ_INT(td_wm_manage(wm, a), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, b), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, c), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, a), TD_OK); /* idempotent */
  CHECK_EQ_INT(td_wm_window_count(wm), 3);
  CHECK_EQ_INT(td_wm_is_managed(wm, a), 1);
  CHECK_EQ_INT(td_wm_is_managed(wm, d), 0);
  CHECK_EQ_INT(td_wm_unmanage(wm, d), TD_ERR_NOTFOUND);

  /* Move (and clamp to the work area). */
  CHECK_EQ_INT(td_wm_move(wm, a, 100, 150), TD_OK);
  check_geom(a, 100, 150, 300, 200);
  CHECK_EQ_INT(td_wm_move(wm, a, -50, -50), TD_OK);
  check_geom(a, 0, 0, 300, 200); /* clamped to top-left */
  CHECK_EQ_INT(td_wm_move(wm, a, 5000, 5000), TD_OK);
  check_geom(a, 1620, 880, 300, 200); /* clamped to (1920-300, 1080-200) */

  /* Resize: size clamped; the position re-clamps to keep the node inside. */
  CHECK_EQ_INT(td_wm_resize(wm, a, 500, 400), TD_OK);
  check_geom(a, 1420, 680, 500, 400);
  CHECK_EQ_INT(td_wm_resize(wm, a, 5000, 5000), TD_OK);
  check_geom(a, 0, 0, 1920, 1080); /* oversize -> work area, position clamped */
  CHECK_EQ_INT(td_wm_resize(wm, a, 0, 0), TD_OK);
  check_geom(a, 0, 0, 1, 1); /* zero/negative -> minimum 1x1 */

  /* Maximize fills the inner work area; restore returns the remembered rect. */
  CHECK_EQ_INT(td_wm_resize(wm, a, 640, 480), TD_OK);
  CHECK_EQ_INT(td_wm_move(wm, a, 100, 100), TD_OK);
  check_geom(a, 100, 100, 640, 480);
  CHECK_EQ_INT(td_wm_maximize(wm, a), TD_OK);
  check_geom(a, 0, 0, 1920, 1080);
  CHECK_EQ_INT(td_wm_is_maximized(wm, a), 1);
  CHECK_EQ_INT(td_wm_snap_state(wm, a), TD_WM_SNAP_MAX);
  CHECK_EQ_INT(td_wm_restore(wm, a), TD_OK);
  check_geom(a, 100, 100, 640, 480);
  CHECK_EQ_INT(td_wm_is_maximized(wm, a), 0);
  CHECK_EQ_INT(td_wm_snap_state(wm, a), TD_WM_SNAP_NONE);

  /* Snap left/right/top (gap 0): halves of the work area. */
  CHECK_EQ_INT(td_wm_snap_to(wm, a, TD_WM_SNAP_LEFT), TD_OK);
  check_geom(a, 0, 0, 960, 1080);
  CHECK_EQ_INT(td_wm_snap_state(wm, a), TD_WM_SNAP_LEFT);
  CHECK_EQ_INT(td_wm_snap_to(wm, a, TD_WM_SNAP_RIGHT), TD_OK);
  check_geom(a, 960, 0, 960, 1080);
  CHECK_EQ_INT(td_wm_snap_to(wm, a, TD_WM_SNAP_TOP), TD_OK);
  check_geom(a, 0, 0, 1920, 540);
  /* A manual move drops the snap state (width stays 1920, so x clamps to 0). */
  CHECK_EQ_INT(td_wm_move(wm, a, 300, 300), TD_OK);
  check_geom(a, 0, 300, 1920, 540);
  CHECK_EQ_INT(td_wm_snap_state(wm, a), TD_WM_SNAP_NONE);
  /* restore on a free-floating window leaves the geometry alone. */
  CHECK_EQ_INT(td_wm_restore(wm, a), TD_OK);
  check_geom(a, 0, 300, 1920, 540);

  /* Gap inset: with gap 10 the inner area is (10,10,1900,1060). */
  CHECK_EQ_INT(td_wm_set_gap(wm, 10), TD_OK);
  CHECK_EQ_INT(td_wm_maximize(wm, a), TD_OK);
  check_geom(a, 10, 10, 1900, 1060);
  CHECK_EQ_INT(td_wm_snap_to(wm, a, TD_WM_SNAP_LEFT), TD_OK);
  check_geom(a, 10, 10, 950, 1060);
  CHECK_EQ_INT(td_wm_snap_to(wm, a, TD_WM_SNAP_RIGHT), TD_OK);
  check_geom(a, 960, 10, 950, 1060);
  CHECK_EQ_INT(td_wm_set_gap(wm, 0), TD_OK);

  /* Minimize hides and drops focus; restore shows and refocuses. */
  CHECK_EQ_INT(td_wm_focus(wm, a), TD_OK);
  CHECK(td_wm_focused(wm) == a);
  CHECK_EQ_INT(td_wm_minimize(wm, a), TD_OK);
  CHECK_EQ_INT(node_visible(a), 0);
  CHECK_EQ_INT(td_wm_is_minimized(wm, a), 1);
  CHECK(td_wm_focused(wm) != a);
  CHECK_EQ_INT(td_wm_restore(wm, a), TD_OK);
  CHECK_EQ_INT(node_visible(a), 1);
  CHECK_EQ_INT(td_wm_is_minimized(wm, a), 0);
  CHECK(td_wm_focused(wm) == a);

  /* Focus + raise: the focused node becomes the top of render order. */
  CHECK_EQ_INT(td_wm_focus(wm, b), TD_OK);
  CHECK(td_wm_focused(wm) == b);
  uint64_t n = td_scene_node_count(sc);
  CHECK(n >= 3);
  CHECK(td_scene_render_node(sc, n - 1) == b);

  /* Alt-tab (MRU cycle): [b, a] -> focus_next -> a -> b -> a ... */
  CHECK_EQ_INT(td_wm_focus(wm, a), TD_OK); /* MRU: a, b */
  CHECK(td_wm_focus_next(wm) == b);
  CHECK(td_wm_focused(wm) == b);
  CHECK(td_wm_focus_next(wm) == a);
  CHECK(td_wm_focused(wm) == a);

  /* Unmanage removes from tracking + focus. */
  CHECK_EQ_INT(td_wm_unmanage(wm, a), TD_OK);
  CHECK_EQ_INT(td_wm_window_count(wm), 2);
  CHECK_EQ_INT(td_wm_is_managed(wm, a), 0);
  CHECK(td_wm_focused(wm) != a);
  CHECK_EQ_INT(td_wm_unmanage(wm, a), TD_ERR_NOTFOUND);

  /* Tiling: a row-major grid within the inner work area. */
  {
    td_scene *ts = td_scene_create();
    CHECK(ts != NULL);
    td_scene_node *t1 = td_scene_add(ts, TD_LAYER_NORMAL);
    td_scene_node *t2 = td_scene_add(ts, TD_LAYER_NORMAL);
    td_scene_node *t3 = td_scene_add(ts, TD_LAYER_NORMAL);
    CHECK(t1 != NULL && t2 != NULL && t3 != NULL);
    td_wm *tw = td_wm_create();
    CHECK(tw != NULL);
    CHECK_EQ_INT(td_wm_set_work_area(tw, 0, 0, 800, 600), TD_OK);
    CHECK_EQ_INT(td_wm_set_gap(tw, 0), TD_OK);
    CHECK_EQ_INT(td_wm_manage(tw, t1), TD_OK);
    CHECK_EQ_INT(td_wm_manage(tw, t2), TD_OK);
    CHECK_EQ_INT(td_wm_manage(tw, t3), TD_OK);

    /* Two columns, three windows -> 2x2 grid, last row fills the remainder. */
    int placed = -1;
    CHECK_EQ_INT(td_wm_tile(tw, 2, &placed), TD_OK);
    CHECK_EQ_INT(placed, 3);
    check_geom(t1, 0, 0, 400, 300);
    check_geom(t2, 400, 0, 400, 300);
    check_geom(t3, 0, 300, 400, 300);

    /* Tiling drops any snap/maximize state. */
    CHECK_EQ_INT(td_wm_maximize(tw, t1), TD_OK);
    CHECK_EQ_INT(td_wm_is_maximized(tw, t1), 1);
    CHECK_EQ_INT(td_wm_tile(tw, 2, NULL), TD_OK);
    CHECK_EQ_INT(td_wm_is_maximized(tw, t1), 0);

    /* One column: full-width rows. */
    CHECK_EQ_INT(td_wm_tile(tw, 1, &placed), TD_OK);
    CHECK_EQ_INT(placed, 3);
    check_geom(t1, 0, 0, 800, 200);
    check_geom(t2, 0, 200, 800, 200);
    check_geom(t3, 0, 400, 800, 200);

    /* Minimized windows are excluded (and left untouched). */
    CHECK_EQ_INT(td_wm_minimize(tw, t2), TD_OK);
    CHECK_EQ_INT(td_wm_tile(tw, 2, &placed), TD_OK);
    CHECK_EQ_INT(placed, 2);
    check_geom(t1, 0, 0, 400, 600);
    check_geom(t3, 400, 0, 400, 600);
    check_geom(t2, 0, 200, 800, 200); /* unchanged */

    /* The gap insets the tiling area: inner (10,10,780,580). */
    CHECK_EQ_INT(td_wm_set_gap(tw, 10), TD_OK);
    CHECK_EQ_INT(td_wm_tile(tw, 2, NULL), TD_OK);
    check_geom(t1, 10, 10, 390, 580);
    check_geom(t3, 400, 10, 390, 580);

    /* Bad args and the empty case. */
    CHECK_EQ_INT(td_wm_tile(NULL, 2, NULL), TD_ERR_INVALID);
    CHECK_EQ_INT(td_wm_tile(tw, 0, NULL), TD_ERR_INVALID);
    td_wm *ew = td_wm_create();
    CHECK(ew != NULL);
    CHECK_EQ_INT(td_wm_tile(ew, 2, &placed), TD_OK);
    CHECK_EQ_INT(placed, 0);
    td_wm_destroy(ew);

    td_wm_destroy(tw);
    td_scene_destroy(ts);
  }

  /* Reserved edges shrink the inner work area (e.g. a panel on top). */
  {
    td_scene *rs = td_scene_create();
    CHECK(rs != NULL);
    td_scene_node *rn = td_scene_add(rs, TD_LAYER_NORMAL);
    CHECK(rn != NULL);
    td_wm *rw = td_wm_create();
    CHECK(rw != NULL);
    CHECK_EQ_INT(td_wm_set_work_area(rw, 0, 0, 800, 600), TD_OK);
    CHECK_EQ_INT(td_wm_set_gap(rw, 0), TD_OK);
    CHECK_EQ_INT(td_wm_manage(rw, rn), TD_OK);
    CHECK_EQ_INT(td_wm_reserve(rw, TD_WM_EDGE_TOP), 0);
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_TOP, 40), TD_OK);
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_LEFT, 50), TD_OK);
    CHECK_EQ_INT(td_wm_reserve(rw, TD_WM_EDGE_TOP), 40);
    CHECK_EQ_INT(td_wm_reserve(rw, TD_WM_EDGE_LEFT), 50);
    CHECK_EQ_INT(td_wm_reserve(rw, TD_WM_EDGE_RIGHT), 0);
    /* Maximize fills the inner (50,40,750,560). */
    CHECK_EQ_INT(td_wm_maximize(rw, rn), TD_OK);
    check_geom(rn, 50, 40, 750, 560);
    /* Snap right = right half of the inner area (x = 50 + 375). */
    CHECK_EQ_INT(td_wm_snap_to(rw, rn, TD_WM_SNAP_RIGHT), TD_OK);
    check_geom(rn, 425, 40, 375, 560);
    /* A manual move is clamped inside the reserved inner area. */
    CHECK_EQ_INT(td_wm_move(rw, rn, 0, 0), TD_OK);
    check_geom(rn, 50, 40, 375, 560);
    /* Zeroing a reserve restores the space. */
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_LEFT, 0), TD_OK);
    CHECK_EQ_INT(td_wm_maximize(rw, rn), TD_OK);
    check_geom(rn, 0, 40, 800, 560);
    /* Reserves larger than the area never make a degenerate box. */
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_LEFT, 2000), TD_OK);
    CHECK_EQ_INT(td_wm_maximize(rw, rn), TD_OK);
    check_geom(rn, 2000, 40, 1, 560);
    /* Validation. */
    CHECK_EQ_INT(td_wm_set_reserve(NULL, TD_WM_EDGE_TOP, 10), TD_ERR_INVALID);
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_COUNT, 10), TD_ERR_INVALID);
    CHECK_EQ_INT(td_wm_set_reserve(rw, TD_WM_EDGE_TOP, -1), TD_ERR_INVALID);
    CHECK_EQ_INT(td_wm_reserve(NULL, TD_WM_EDGE_TOP), -1);
    CHECK_EQ_INT(td_wm_reserve(rw, TD_WM_EDGE_COUNT), -1);
    td_wm_destroy(rw);
    td_scene_destroy(rs);
  }

  /* Argument validation. */
  CHECK_EQ_INT(td_wm_manage(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_manage(wm, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_unmanage(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_unmanage(wm, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_is_managed(NULL, a), 0);
  CHECK_EQ_INT(td_wm_window_count(NULL), 0);
  CHECK_EQ_INT(td_wm_set_work_area(wm, 0, 0, 0, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_set_work_area(NULL, 0, 0, 10, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_work_area(NULL, &wa), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_work_area(wm, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_set_gap(wm, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_set_gap(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_gap(NULL), -1);
  CHECK_EQ_INT(td_wm_move(wm, d, 0, 0), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_move(NULL, a, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_move(wm, NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_resize(wm, d, 10, 10), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_maximize(wm, d), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_maximize(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_snap_to(wm, d, TD_WM_SNAP_LEFT), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_snap_to(wm, a, (td_wm_snap)99), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_restore(wm, d), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_restore(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_minimize(wm, d), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_minimize(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_focus(wm, d), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_focus(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_snap_state(NULL, a), TD_WM_SNAP_NONE);
  CHECK_EQ_INT(td_wm_is_maximized(wm, d), 0);
  CHECK_EQ_INT(td_wm_is_minimized(NULL, a), 0);
  td_wm_destroy(NULL); /* NULL-safe */

  td_wm_destroy(wm);
  td_scene_destroy(sc);

  if (g_failures != 0) {
    fprintf(stderr, "test-wm: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wm: ok\n");
  return 0;
}
