/* test-cursor.c — libtd-widget pointer cursor state (phase M3).
 *
 * Pure state: position, hotspot-offset destination rect, visibility, and
 * conversion to a vkcomp layer.  The on-GPU draw is covered by
 * test-scene-render.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget-render.h"
#include "td-widget.h"

#define WHITE 0xFFFFFFFFu

static td_texture *make_texture(int w, int h) {
  uint32_t *px = malloc((size_t)w * (size_t)h * sizeof(uint32_t));
  if (px == NULL) {
    return NULL;
  }
  for (int i = 0; i < w * h; i++) {
    px[i] = WHITE;
  }
  td_texture *t = td_texture_create_shm(w, h, px, w * 4, 0);
  free(px);
  return t;
}

int main(void) {
  td_cursor *c = td_cursor_create();
  CHECK(c != NULL);

  /* A fresh cursor is visible but has no texture -> no rect. */
  CHECK_EQ_INT(td_cursor_is_visible(c), 1);
  td_rect r;
  CHECK_EQ_INT(td_cursor_rect(c, &r), TD_ERR_NOTFOUND);

  int32_t x = 0, y = 0;
  CHECK_EQ_INT(td_cursor_set_position(c, 100, 200), TD_OK);
  CHECK_EQ_INT(td_cursor_position(c, &x, &y), TD_OK);
  CHECK_EQ_INT(x, 100);
  CHECK_EQ_INT(y, 200);

  /* With a texture and a hotspot, the rect is position - hotspot. */
  td_texture *t = make_texture(12, 18);
  CHECK(t != NULL);
  CHECK_EQ_INT(td_cursor_set_texture(c, t, 3, 5), TD_OK);
  CHECK(td_cursor_texture(c) == t);
  CHECK_EQ_INT(td_cursor_rect(c, &r), TD_OK);
  CHECK_EQ_INT(r.x, 97);  /* 100 - 3 */
  CHECK_EQ_INT(r.y, 195); /* 200 - 5 */
  CHECK_EQ_INT(r.w, 12);
  CHECK_EQ_INT(r.h, 18);

  /* Layer mapping mirrors the rect and the texture pixels. */
  {
    td_vkcomp_layer l;
    CHECK_EQ_INT(td_cursor_to_layer(c, &l), TD_OK);
    CHECK_EQ_INT(l.kind, TD_VKCOMP_LAYER_SHM);
    CHECK_EQ_INT(l.dst.x, 97);
    CHECK_EQ_INT(l.dst.y, 195);
    CHECK_EQ_INT(l.dst.width, 12);
    CHECK_EQ_INT(l.dst.height, 18);
    CHECK_EQ_INT(l.src_width, 12);
    CHECK_EQ_INT(l.src_height, 18);
    CHECK_EQ_INT(l.stride, 48);
    CHECK(l.pixels == td_texture_pixels(t));
    CHECK_EQ_INT(td_cursor_to_layer(NULL, &l), TD_ERR_INVALID);
    CHECK_EQ_INT(td_cursor_to_layer(c, NULL), TD_ERR_INVALID);
  }

  /* Hidden -> no rect, no layer. */
  CHECK_EQ_INT(td_cursor_set_visible(c, 0), TD_OK);
  CHECK_EQ_INT(td_cursor_is_visible(c), 0);
  CHECK_EQ_INT(td_cursor_rect(c, &r), TD_ERR_NOTFOUND);
  {
    td_vkcomp_layer l;
    CHECK_EQ_INT(td_cursor_to_layer(c, &l), TD_ERR_NOTFOUND);
  }
  CHECK_EQ_INT(td_cursor_set_visible(c, 1), TD_OK);

  /* Clearing the texture -> no rect. */
  CHECK_EQ_INT(td_cursor_set_texture(c, NULL, 0, 0), TD_OK);
  CHECK(td_cursor_texture(c) == NULL);
  CHECK_EQ_INT(td_cursor_rect(c, &r), TD_ERR_NOTFOUND);

  /* Cursor shapes. */
  CHECK_EQ_INT(td_cursor_shape_of(c), TD_CURSOR_DEFAULT);
  CHECK(strcmp(td_cursor_shape_name(TD_CURSOR_DEFAULT), "default") == 0);
  CHECK(strcmp(td_cursor_shape_name(TD_CURSOR_TEXT), "text") == 0);
  CHECK(strcmp(td_cursor_shape_name(TD_CURSOR_EW_RESIZE), "ew-resize") == 0);
  CHECK(td_cursor_shape_name((td_cursor_shape)(TD_CURSOR_SHAPE_COUNT + 5)) ==
        NULL);
  CHECK_EQ_INT(td_cursor_shape_valid(TD_CURSOR_POINTER), TD_OK);
  CHECK_EQ_INT(td_cursor_shape_valid(TD_CURSOR_SHAPE_COUNT), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_shape_valid((td_cursor_shape)(TD_CURSOR_SHAPE_COUNT +
                                                       5)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_set_shape(c, TD_CURSOR_TEXT), TD_OK);
  CHECK_EQ_INT(td_cursor_shape_of(c), TD_CURSOR_TEXT);
  CHECK_EQ_INT(td_cursor_set_shape(c, TD_CURSOR_SHAPE_COUNT), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_set_shape(NULL, TD_CURSOR_TEXT), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_shape_of(NULL), TD_CURSOR_DEFAULT);

  /* Shape -> glyph theme. */
  td_texture *arrow = make_texture(16, 16);
  td_texture *ibeam = make_texture(8, 20);
  CHECK(arrow != NULL && ibeam != NULL);
  td_cursor_theme *th = td_cursor_theme_create();
  CHECK(th != NULL);
  CHECK_EQ_INT(td_cursor_theme_count(th), 0);
  CHECK_EQ_INT(td_cursor_theme_set(th, TD_CURSOR_DEFAULT, arrow, 1, 1), TD_OK);
  CHECK_EQ_INT(td_cursor_theme_set(th, TD_CURSOR_TEXT, ibeam, 4, 10), TD_OK);
  CHECK_EQ_INT(td_cursor_theme_count(th), 2);

  const td_texture *gt = NULL;
  int32_t ghx = 0;
  int32_t ghy = 0;
  CHECK_EQ_INT(td_cursor_theme_lookup(th, TD_CURSOR_DEFAULT, &gt, &ghx, &ghy),
               TD_OK);
  CHECK(gt == arrow);
  CHECK_EQ_INT(ghx, 1);
  CHECK_EQ_INT(ghy, 1);
  /* Not-registered shape -> NOTFOUND, no field written. */
  gt = arrow;
  CHECK_EQ_INT(td_cursor_theme_lookup(th, TD_CURSOR_POINTER, &gt, NULL, NULL),
               TD_ERR_NOTFOUND);
  CHECK(gt == arrow); /* untouched */

  /* Apply the theme's glyph for the cursor's shape: texture + hotspot. */
  CHECK_EQ_INT(td_cursor_set_shape(c, TD_CURSOR_TEXT), TD_OK);
  CHECK_EQ_INT(td_cursor_apply_theme(c, th), TD_OK);
  CHECK(td_cursor_texture(c) == ibeam);
  CHECK_EQ_INT(td_cursor_set_position(c, 50, 60), TD_OK);
  CHECK_EQ_INT(td_cursor_rect(c, &r), TD_OK);
  CHECK_EQ_INT(r.x, 46); /* 50 - 4 */
  CHECK_EQ_INT(r.y, 50); /* 60 - 10 */
  /* No glyph for this shape -> NOTFOUND, texture unchanged. */
  CHECK_EQ_INT(td_cursor_set_shape(c, TD_CURSOR_WAIT), TD_OK);
  CHECK_EQ_INT(td_cursor_apply_theme(c, th), TD_ERR_NOTFOUND);
  CHECK(td_cursor_texture(c) == ibeam);

  /* Clearing a glyph removes it from the theme. */
  CHECK_EQ_INT(td_cursor_theme_set(th, TD_CURSOR_TEXT, NULL, 0, 0), TD_OK);
  CHECK_EQ_INT(td_cursor_theme_count(th), 1);
  CHECK_EQ_INT(td_cursor_theme_lookup(th, TD_CURSOR_TEXT, NULL, NULL, NULL),
               TD_ERR_NOTFOUND);

  /* Theme validation. */
  CHECK_EQ_INT(td_cursor_theme_set(NULL, TD_CURSOR_DEFAULT, arrow, 0, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_theme_set(th, TD_CURSOR_SHAPE_COUNT, arrow, 0, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_theme_lookup(NULL, TD_CURSOR_DEFAULT, NULL, NULL, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(
      td_cursor_theme_lookup(th, TD_CURSOR_SHAPE_COUNT, NULL, NULL, NULL),
      TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_theme_count(NULL), 0);
  CHECK_EQ_INT(td_cursor_apply_theme(NULL, th), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_apply_theme(c, NULL), TD_ERR_INVALID);
  td_cursor_theme_destroy(NULL); /* NULL-safe */

  td_cursor_theme_destroy(th);
  td_texture_destroy(arrow);
  td_texture_destroy(ibeam);

  /* Auto-hide (hide-on-typing). */
  td_cursor *hc = td_cursor_create();
  CHECK(hc != NULL);
  td_texture *htex = make_texture(8, 8);
  CHECK(htex != NULL);
  CHECK_EQ_INT(td_cursor_set_texture(hc, htex, 0, 0), TD_OK);
  CHECK_EQ_INT(td_cursor_hide_delay(hc), 0);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  CHECK_EQ_INT(td_cursor_set_hide_delay(hc, 1000), TD_OK);
  CHECK_EQ_INT(td_cursor_hide_delay(hc), 1000);
  /* No activity yet -> a tick never hides. */
  CHECK_EQ_INT(td_cursor_tick(hc, 100000), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  /* Activity at t=100 arms the deadline at 1100. */
  CHECK_EQ_INT(td_cursor_activity(hc, 100), TD_OK);
  CHECK_EQ_INT(td_cursor_tick(hc, 500), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  CHECK_EQ_INT(td_cursor_is_visible(hc), 1);
  CHECK_EQ_INT(td_cursor_tick(hc, 1100), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 1);
  CHECK_EQ_INT(td_cursor_is_visible(hc), 0);
  td_rect hr;
  CHECK_EQ_INT(td_cursor_rect(hc, &hr), TD_ERR_NOTFOUND);
  /* Activity shows it again and re-arms. */
  CHECK_EQ_INT(td_cursor_activity(hc, 2000), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  CHECK_EQ_INT(td_cursor_rect(hc, &hr), TD_OK);
  /* Disabling the delay clears a timeout hide. */
  CHECK_EQ_INT(td_cursor_tick(hc, 9000), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 1);
  CHECK_EQ_INT(td_cursor_set_hide_delay(hc, 0), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  /* set_visible(0) still hides regardless of the timeout. */
  CHECK_EQ_INT(td_cursor_set_visible(hc, 0), TD_OK);
  CHECK_EQ_INT(td_cursor_activity(hc, 10000), TD_OK);
  CHECK_EQ_INT(td_cursor_is_hidden(hc), 0);
  CHECK_EQ_INT(td_cursor_is_visible(hc), 0);
  CHECK_EQ_INT(td_cursor_rect(hc, &hr), TD_ERR_NOTFOUND);
  /* Validation. */
  CHECK_EQ_INT(td_cursor_set_hide_delay(NULL, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_hide_delay(NULL), 0);
  CHECK_EQ_INT(td_cursor_activity(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_tick(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_is_hidden(NULL), 0);
  td_cursor_destroy(hc);
  td_texture_destroy(htex);

  /* Validation. */
  CHECK_EQ_INT(td_cursor_set_texture(NULL, t, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_set_position(NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_set_visible(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_position(c, NULL, &y), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_position(c, &x, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_position(NULL, &x, &y), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_rect(c, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cursor_rect(NULL, &r), TD_ERR_INVALID);
  CHECK(td_cursor_texture(NULL) == NULL);
  CHECK_EQ_INT(td_cursor_is_visible(NULL), 0);
  td_cursor_destroy(NULL); /* NULL-safe */

  td_cursor_destroy(c);
  td_texture_destroy(t);

  if (g_failures != 0) {
    fprintf(stderr, "test-cursor: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-cursor: ok\n");
  return 0;
}
