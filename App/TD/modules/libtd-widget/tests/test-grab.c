/* test-grab.c — libtd-widget interactive pointer grab (phase M3).
 *
 * A move grab drags the window by the pointer delta; a resize grab resizes it,
 * both clamped by the WM.  Motion is relative to the press point.  Pure
 * software, no display.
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

int main(void) {
  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL); /* never managed */
  CHECK(a != NULL && b != NULL);
  CHECK_EQ_INT(td_scene_node_set_geometry(a, 100, 150, 300, 200), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(b, 0, 0, 50, 50), TD_OK);

  CHECK(td_grab_create(NULL) == NULL);

  td_wm *wm = td_wm_create();
  CHECK(wm != NULL);
  CHECK_EQ_INT(td_wm_set_work_area(wm, 0, 0, 1000, 800), TD_OK);
  CHECK_EQ_INT(td_wm_set_gap(wm, 0), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, a), TD_OK);

  td_grab *g = td_grab_create(wm);
  CHECK(g != NULL);
  CHECK_EQ_INT(td_grab_active(g), 0);
  CHECK_EQ_INT(td_grab_kind_of(g), TD_GRAB_NONE);
  CHECK(td_grab_node(g) == NULL);

  /* Begin a move grab at (500, 300). */
  CHECK_EQ_INT(td_grab_begin(g, a, TD_GRAB_MOVE, 500, 300), TD_OK);
  CHECK_EQ_INT(td_grab_active(g), 1);
  CHECK_EQ_INT(td_grab_kind_of(g), TD_GRAB_MOVE);
  CHECK(td_grab_node(g) == a);

  /* Drag by (+120, -50): the window moves by the same delta. */
  CHECK_EQ_INT(td_grab_motion(g, 620, 250), TD_OK);
  check_geom(a, 220, 100, 300, 200);
  /* Motion is from the press point, not the last move. */
  CHECK_EQ_INT(td_grab_motion(g, 500, 300), TD_OK);
  check_geom(a, 100, 150, 300, 200);

  /* Dragging past the edge clamps inside the work area (1000x800). */
  CHECK_EQ_INT(td_grab_motion(g, 5000, 5000), TD_OK);
  check_geom(a, 700, 600, 300, 200); /* x = 1000-300, y = 800-200 */
  CHECK_EQ_INT(td_grab_motion(g, -5000, -5000), TD_OK);
  check_geom(a, 0, 0, 300, 200);

  /* End the grab. */
  CHECK_EQ_INT(td_grab_end(g), TD_OK);
  CHECK_EQ_INT(td_grab_active(g), 0);
  CHECK_EQ_INT(td_grab_kind_of(g), TD_GRAB_NONE);
  CHECK(td_grab_node(g) == NULL);
  CHECK_EQ_INT(td_grab_motion(g, 0, 0), TD_ERR_INVALID);

  /* Resize grab from (400, 350): size grows with the delta. */
  CHECK_EQ_INT(td_grab_begin(g, a, TD_GRAB_RESIZE, 400, 350), TD_OK);
  CHECK_EQ_INT(td_grab_motion(g, 460, 400), TD_OK);
  check_geom(a, 0, 0, 360, 250);
  /* Resizing clamps to the work area (and a 1px minimum). */
  CHECK_EQ_INT(td_grab_motion(g, 5000, 5000), TD_OK);
  check_geom(a, 0, 0, 1000, 800);
  CHECK_EQ_INT(td_grab_motion(g, -5000, -5000), TD_OK);
  check_geom(a, 0, 0, 1, 1);
  CHECK_EQ_INT(td_grab_end(g), TD_OK);

  /* An unmanaged window cannot be grabbed. */
  CHECK_EQ_INT(td_grab_begin(g, b, TD_GRAB_MOVE, 0, 0), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_grab_active(g), 0);

  /* Validation. */
  CHECK_EQ_INT(td_grab_begin(g, a, TD_GRAB_NONE, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_begin(g, a, (td_grab_kind)99, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_begin(g, NULL, TD_GRAB_MOVE, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_begin(NULL, a, TD_GRAB_MOVE, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_motion(NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_end(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grab_active(NULL), 0);
  CHECK_EQ_INT(td_grab_kind_of(NULL), TD_GRAB_NONE);
  CHECK(td_grab_node(NULL) == NULL);
  td_grab_destroy(NULL); /* NULL-safe */

  td_grab_destroy(g);
  td_wm_destroy(wm);
  td_scene_destroy(sc);

  if (g_failures != 0) {
    fprintf(stderr, "test-grab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-grab: ok\n");
  return 0;
}
