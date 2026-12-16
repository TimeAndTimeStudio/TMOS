/* test-keygrab.c — libtd-widget keyboard grab model (phase M3).
 *
 * A keyboard grab routes keys to its owner until released with the matching
 * serial; a stale serial is ignored.  Pure software, no display.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL);
  CHECK(a && b);

  td_keygrab *g = td_keygrab_create();
  CHECK(g != NULL);
  CHECK_EQ_INT(td_keygrab_active(g), 0);
  CHECK(td_keygrab_owner(g) == NULL);
  CHECK_EQ_INT(td_keygrab_serial(g), 0);

  /* No grab: routing falls through to the focused window. */
  CHECK(td_keygrab_route(g, a) == a);
  CHECK(td_keygrab_route(NULL, a) == a);

  /* Take the keyboard for b with serial 7. */
  CHECK_EQ_INT(td_keygrab_begin(g, b, 7), TD_OK);
  CHECK_EQ_INT(td_keygrab_active(g), 1);
  CHECK(td_keygrab_owner(g) == b);
  CHECK_EQ_INT(td_keygrab_serial(g), 7);
  /* Keys now route to the grab owner, not the focused window. */
  CHECK(td_keygrab_route(g, a) == b);

  /* A stale end (serial 8) is ignored; the grab stays. */
  CHECK_EQ_INT(td_keygrab_end(g, 8), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keygrab_active(g), 1);
  CHECK(td_keygrab_owner(g) == b);

  /* The matching serial releases it. */
  CHECK_EQ_INT(td_keygrab_end(g, 7), TD_OK);
  CHECK_EQ_INT(td_keygrab_active(g), 0);
  CHECK(td_keygrab_owner(g) == NULL);
  CHECK(td_keygrab_route(g, a) == a);
  /* Ending again with no active grab. */
  CHECK_EQ_INT(td_keygrab_end(g, 7), TD_ERR_NOTFOUND);

  /* Re-grab overwrites the owner and serial. */
  CHECK_EQ_INT(td_keygrab_begin(g, a, 10), TD_OK);
  CHECK_EQ_INT(td_keygrab_begin(g, b, 11), TD_OK);
  CHECK(td_keygrab_owner(g) == b);
  CHECK_EQ_INT(td_keygrab_serial(g), 11);
  CHECK_EQ_INT(td_keygrab_end(g, 10), TD_ERR_INVALID); /* old serial stale */
  CHECK_EQ_INT(td_keygrab_end(g, 11), TD_OK);

  /* Validation. */
  CHECK_EQ_INT(td_keygrab_begin(NULL, a, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keygrab_begin(g, NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keygrab_end(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keygrab_active(NULL), 0);
  CHECK(td_keygrab_owner(NULL) == NULL);
  CHECK_EQ_INT(td_keygrab_serial(NULL), 0);
  td_keygrab_destroy(NULL); /* NULL-safe */

  td_keygrab_destroy(g);
  td_scene_destroy(sc);

  if (g_failures != 0) {
    fprintf(stderr, "test-keygrab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-keygrab: ok\n");
  return 0;
}
