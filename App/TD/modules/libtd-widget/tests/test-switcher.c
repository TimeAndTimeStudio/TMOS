/* test-switcher.c — libtd-widget alt-tab switcher model (phase M3).
 *
 * The switcher snapshots the WM's MRU stack at begin(), steps through it
 * (wrapping), reports the selection, and focuses the chosen window on commit;
 * cancel leaves focus unchanged.  Pure software, no display.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *c = td_scene_add(sc, TD_LAYER_NORMAL);
  CHECK(a && b && c);

  /* No WM -> no switcher. */
  CHECK(td_switcher_create(NULL) == NULL);

  td_wm *wm = td_wm_create();
  CHECK(wm != NULL);
  td_switcher *sw = td_switcher_create(wm);
  CHECK(sw != NULL);

  /* Empty stack: begin fails, not active. */
  CHECK_EQ_INT(td_wm_stack_count(wm), 0);
  CHECK_EQ_INT(td_switcher_begin(sw), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_switcher_is_active(sw), 0);
  CHECK_EQ_INT(td_switcher_count(sw), 0);
  CHECK(td_switcher_selected(sw) == NULL);
  CHECK_EQ_INT(td_switcher_selection(sw), -1);

  /* Manage three windows and focus them in order: c, b, a (a most recent). */
  CHECK_EQ_INT(td_wm_manage(wm, a), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, b), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, c), TD_OK);
  CHECK_EQ_INT(td_wm_focus(wm, c), TD_OK);
  CHECK_EQ_INT(td_wm_focus(wm, b), TD_OK);
  CHECK_EQ_INT(td_wm_focus(wm, a), TD_OK);

  /* Read-only MRU view: a (0), b (1), c (2). */
  CHECK_EQ_INT(td_wm_stack_count(wm), 3);
  CHECK(td_wm_stack_at(wm, 0) == a);
  CHECK(td_wm_stack_at(wm, 1) == b);
  CHECK(td_wm_stack_at(wm, 2) == c);
  CHECK(td_wm_stack_at(wm, 3) == NULL);
  CHECK(td_wm_stack_at(NULL, 0) == NULL);
  CHECK_EQ_INT(td_wm_stack_count(NULL), 0);

  /* Begin: snapshot a, b, c; selection starts on the previous window (b). */
  CHECK_EQ_INT(td_switcher_begin(sw), TD_OK);
  CHECK_EQ_INT(td_switcher_is_active(sw), 1);
  CHECK_EQ_INT(td_switcher_count(sw), 3);
  CHECK(td_switcher_at(sw, 0) == a);
  CHECK(td_switcher_at(sw, 1) == b);
  CHECK(td_switcher_at(sw, 2) == c);
  CHECK(td_switcher_at(sw, 3) == NULL);
  CHECK(td_switcher_at(sw, -1) == NULL);
  CHECK_EQ_INT(td_switcher_selection(sw), 1);
  CHECK(td_switcher_selected(sw) == b);

  /* next wraps: b -> c -> a -> b. */
  CHECK_EQ_INT(td_switcher_next(sw), TD_OK);
  CHECK(td_switcher_selected(sw) == c);
  CHECK_EQ_INT(td_switcher_next(sw), TD_OK);
  CHECK(td_switcher_selected(sw) == a);
  CHECK_EQ_INT(td_switcher_next(sw), TD_OK);
  CHECK(td_switcher_selected(sw) == b);
  /* prev goes the other way: b -> a. */
  CHECK_EQ_INT(td_switcher_prev(sw), TD_OK);
  CHECK(td_switcher_selected(sw) == a);

  /* Commit focuses the selection (a) and ends the session. */
  CHECK(td_switcher_commit(sw) == a);
  CHECK_EQ_INT(td_switcher_is_active(sw), 0);
  CHECK(td_wm_focused(wm) == a);
  CHECK(td_wm_stack_at(wm, 0) == a);
  /* Commit again does nothing. */
  CHECK(td_switcher_commit(sw) == NULL);

  /* Cancel leaves focus unchanged. */
  CHECK_EQ_INT(td_wm_focus(wm, b), TD_OK); /* b most recent now */
  CHECK_EQ_INT(td_switcher_begin(sw), TD_OK);
  td_switcher_cancel(sw);
  CHECK_EQ_INT(td_switcher_is_active(sw), 0);
  CHECK(td_wm_focused(wm) == b);

  /* next/prev before begin are TD_ERR_INVALID. */
  CHECK_EQ_INT(td_switcher_next(sw), TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_prev(sw), TD_ERR_INVALID);

  /* A single window: begin selects it directly. */
  td_wm *one = td_wm_create();
  CHECK(one != NULL);
  CHECK_EQ_INT(td_wm_manage(one, a), TD_OK);
  CHECK_EQ_INT(td_wm_focus(one, a), TD_OK);
  td_switcher *s1 = td_switcher_create(one);
  CHECK(s1 != NULL);
  CHECK_EQ_INT(td_switcher_begin(s1), TD_OK);
  CHECK_EQ_INT(td_switcher_count(s1), 1);
  CHECK_EQ_INT(td_switcher_selection(s1), 0);
  CHECK(td_switcher_selected(s1) == a);

  /* Validation. */
  CHECK_EQ_INT(td_switcher_begin(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_next(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_prev(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_count(NULL), 0);
  CHECK(td_switcher_at(NULL, 0) == NULL);
  CHECK_EQ_INT(td_switcher_selection(NULL), -1);
  CHECK(td_switcher_selected(NULL) == NULL);
  CHECK_EQ_INT(td_switcher_is_active(NULL), 0);
  CHECK(td_switcher_commit(NULL) == NULL);
  td_switcher_cancel(NULL); /* NULL-safe */
  td_switcher_destroy(NULL); /* NULL-safe */

  td_switcher_destroy(s1);
  td_switcher_destroy(sw);
  td_wm_destroy(one);
  td_wm_destroy(wm);
  td_scene_destroy(sc);

  if (g_failures != 0) {
    fprintf(stderr, "test-switcher: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-switcher: ok\n");
  return 0;
}
