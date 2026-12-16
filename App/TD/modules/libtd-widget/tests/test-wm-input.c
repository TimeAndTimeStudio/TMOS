/* test-wm-input.c — compositor window-scene input policy (M3 interactive WM).
 *
 * Covers top-most hit testing, click-to-focus/raise, title-bar move, Alt and
 * bottom-right resize, work-area clamping and min size.  Pure state, no display
 * and no Wayland: the compositor feeds these results to libtd-wayland.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  CHECK(td_wm_input_create() != NULL);
  td_wm_input *wm = td_wm_input_create();
  CHECK(wm != NULL);
  CHECK_EQ_INT(td_wm_input_set_work_area(wm, 0, 24, 1280, 776), TD_OK);
  CHECK(td_wm_input_set_work_area(wm, 0, 24, 0, 776) != TD_OK);
  CHECK_EQ_INT(td_wm_input_set_title_height(wm, 20), TD_OK);
  CHECK_EQ_INT(td_wm_input_set_resize_edge(wm, 6), TD_OK);
  CHECK_EQ_INT(td_wm_input_set_min_size(wm, 120, 60), TD_OK);

  /* Stack: A bottom at (100,100) 400x300, B top at (200,200) 400x300. */
  CHECK_EQ_INT(td_wm_input_add(wm, 1, 100, 100, 400, 300), TD_OK);
  CHECK_EQ_INT(td_wm_input_add(wm, 2, 200, 200, 400, 300), TD_OK);
  CHECK_EQ_INT(td_wm_input_add(wm, 2, 0, 0, 10, 10), TD_ERR_BUSY);
  CHECK_EQ_INT((int)td_wm_input_count(wm), 2);

  /* Point only in A's title bar: hit A and start a move. */
  int raised = -1;
  CHECK_EQ_INT(td_wm_input_press(wm, 120, 110, 0, &raised), 1);
  CHECK_EQ_INT(raised, 1);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_MOVE);
  CHECK_EQ_INT(td_wm_input_grab_window(wm), 1);
  td_wm_input_release(wm);

  /* A was raised by the press above, so it now shadows the overlap point;
   * a point covered only by B still hits B and raises it. */
  CHECK_EQ_INT(td_wm_input_press(wm, 550, 450, 0, &raised), 2);
  CHECK_EQ_INT(raised, 1);
  td_wm_input_release(wm);
  /* B is top again: the overlap point hits B. */
  CHECK_EQ_INT(td_wm_input_press(wm, 300, 300, 0, &raised), 2);
  CHECK_EQ_INT(raised, 1);
  td_wm_input_release(wm);

  /* Click in the middle of B (below the 20px title bar): focus only. */
  CHECK_EQ_INT(td_wm_input_press(wm, 300, 400, 0, &raised), 2);
  CHECK_EQ_INT(raised, 1);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_NONE);
  td_wm_input_release(wm);

  /* Title-bar drag moves B by the pointer delta. */
  CHECK_EQ_INT(td_wm_input_press(wm, 210, 205, 0, &raised), 2);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_MOVE);
  td_wm_input_window g;
  CHECK_EQ_INT(td_wm_input_motion(wm, 260, 245, &g), 1);
  CHECK_EQ_INT(g.id, 2);
  CHECK_EQ_INT(g.x, 250);
  CHECK_EQ_INT(g.y, 240);
  CHECK_EQ_INT(g.w, 400);
  /* Same position again: no change reported. */
  CHECK_EQ_INT(td_wm_input_motion(wm, 260, 245, &g), 0);
  CHECK_EQ_INT(td_wm_input_release(wm), TD_WM_INPUT_MOVE);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_NONE);

  /* Move clamping: dragging far up keeps the title bar in the work area; far
   * right keeps 32px visible. */
  CHECK_EQ_INT(td_wm_input_update(wm, 2, 900, 300, 400, 300), TD_OK);
  CHECK_EQ_INT(td_wm_input_press(wm, 910, 305, 0, &raised), 2);
  CHECK_EQ_INT(td_wm_input_motion(wm, 1600, 0, &g), 1);
  CHECK_EQ_INT(g.x, 1280 - 32);        /* right edge - 32px handle */
  CHECK_EQ_INT(g.y, 24);               /* work-area top */
  td_wm_input_release(wm);

  /* Bottom-right edge drag resizes (no Alt needed inside the edge band). */
  CHECK_EQ_INT(td_wm_input_update(wm, 2, 300, 200, 400, 300), TD_OK);
  CHECK_EQ_INT(td_wm_input_press(wm, 697, 497, 0, &raised), 2);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_RESIZE);
  CHECK_EQ_INT(td_wm_input_motion(wm, 757, 537, &g), 1);
  CHECK_EQ_INT(g.w, 460);
  CHECK_EQ_INT(g.h, 340);
  td_wm_input_release(wm);

  /* Alt+press anywhere on the window resizes too; the min size clamps.
   * The window is still 460x340 from the edge drag above. */
  CHECK_EQ_INT(td_wm_input_press(wm, 320, 420, 1, &raised), 2);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_RESIZE);
  CHECK_EQ_INT(td_wm_input_motion(wm, 0, 0, &g), 1);
  CHECK_EQ_INT(g.w, 140);
  CHECK_EQ_INT(g.h, 60);
  /* Resize cannot grow past the work-area right/bottom edge. */
  CHECK_EQ_INT(td_wm_input_motion(wm, 3000, 3000, &g), 1);
  CHECK_EQ_INT(g.w, 1280 - 300);
  CHECK_EQ_INT(g.h, 24 + 776 - 200);
  td_wm_input_release(wm);

  /* Removing the grabbed window ends the grab; unknown ids are rejected. */
  CHECK_EQ_INT(td_wm_input_press(wm, 320, 220, 0, &raised), 2);
  CHECK_EQ_INT(td_wm_input_remove(wm, 2), TD_OK);
  CHECK_EQ_INT(td_wm_input_grab_kind_of(wm), TD_WM_INPUT_NONE);
  CHECK_EQ_INT(td_wm_input_remove(wm, 2), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_input_get(wm, 2, &g), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wm_input_get(wm, 1, &g), TD_OK);
  CHECK_EQ_INT(g.id, 1);

  /* Reset empties the model (the compositor re-adds the scene each loop). */
  CHECK_EQ_INT(td_wm_input_reset(wm), TD_OK);
  CHECK_EQ_INT((int)td_wm_input_count(wm), 0);
  CHECK_EQ_INT(td_wm_input_press(wm, 120, 120, 0, &raised), 0);
  CHECK_EQ_INT(raised, 0);
  CHECK_EQ_INT(td_wm_input_motion(wm, 130, 130, &g), 0);

  /* Bad args. */
  CHECK_EQ_INT(td_wm_input_add(NULL, 1, 0, 0, 10, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_input_add(wm, 0, 0, 0, 10, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wm_input_motion(NULL, 0, 0, &g), -1);
  td_wm_input_destroy(wm);

  if (g_failures != 0) {
    fprintf(stderr, "test-wm-input: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wm-input: ok\n");
  return 0;
}