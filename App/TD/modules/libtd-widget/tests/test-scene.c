/* test-scene.c — libtd-widget scene graph + damage tracking (phase M3).
 *
 * Exercises render ordering across layers, raise/lower, layer moves, hit
 * testing, node state, and the damage bounding box (including "no needless
 * redraw" when nothing changed).
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static int rect_eq(const td_rect *r, int32_t x, int32_t y, int32_t w,
                   int32_t h) {
  return r->x == x && r->y == y && r->w == w && r->h == h;
}

int main(void) {
  /* Empty scene: nothing to draw. */
  td_scene *s = td_scene_create();
  CHECK(s != NULL);
  CHECK_EQ_INT(td_scene_node_count(s), 0);
  td_rect d;
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_ERR_NOTFOUND);

  /* Three nodes across two layers. */
  td_scene_node *a = td_scene_add(s, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(s, TD_LAYER_TOP);
  td_scene_node *c = td_scene_add(s, TD_LAYER_TOP);
  CHECK(a != NULL && b != NULL && c != NULL);
  CHECK_EQ_INT(td_scene_node_count(s), 3);
  CHECK_EQ_INT(td_scene_node_set_geometry(a, 0, 0, 100, 100), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(b, 50, 50, 100, 100), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(c, 0, 0, 20, 20), TD_OK);

  /* Render order: NORMAL(a) below TOP(b, then c). */
  CHECK(td_scene_render_node(s, 0) == a);
  CHECK(td_scene_render_node(s, 1) == b);
  CHECK(td_scene_render_node(s, 2) == c);
  CHECK(td_scene_render_node(s, 3) == NULL);

  /* Hit testing returns the top-most visible node. */
  CHECK(td_scene_node_at(s, 10, 10) == c);   /* c is above a there */
  CHECK(td_scene_node_at(s, 30, 30) == a);   /* only a spans here */
  CHECK(td_scene_node_at(s, 60, 60) == b);   /* b is above a there */
  CHECK(td_scene_node_at(s, 500, 500) == NULL);

  /* Clear the damage the setup produced. */
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_ERR_NOTFOUND);

  /* Lower c to the bottom of its layer: a, c, b. */
  CHECK_EQ_INT(td_scene_node_lower(c), TD_OK);
  CHECK(td_scene_render_node(s, 0) == a);
  CHECK(td_scene_render_node(s, 1) == c);
  CHECK(td_scene_render_node(s, 2) == b);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK(rect_eq(&d, 0, 0, 20, 20)); /* only c's rect is affected */

  /* Raise c again: a, b, c. */
  CHECK_EQ_INT(td_scene_node_raise(c), TD_OK);
  CHECK(td_scene_render_node(s, 2) == c);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);

  /* Move c to BACKGROUND (top of that layer): c, a, b. */
  CHECK_EQ_INT(td_scene_node_set_layer(c, TD_LAYER_BACKGROUND), TD_OK);
  CHECK(td_scene_render_node(s, 0) == c);
  CHECK(td_scene_render_node(s, 1) == a);
  CHECK(td_scene_render_node(s, 2) == b);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);

  /* Geometry change damages the union of the old and new rects. */
  CHECK_EQ_INT(td_scene_node_set_geometry(a, 10, 10, 100, 100), TD_OK);
  CHECK_EQ_INT(td_scene_damage(s, &d), TD_OK); /* peek, does not clear */
  CHECK(rect_eq(&d, 0, 0, 110, 110));
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK(rect_eq(&d, 0, 0, 110, 110));
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_ERR_NOTFOUND);

  /* Hiding a node damages its rect and removes it from hit testing. */
  CHECK(td_scene_node_at(s, 30, 30) == a); /* only a spans here */
  CHECK_EQ_INT(td_scene_node_set_visible(a, 0), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK(rect_eq(&d, 10, 10, 100, 100));
  CHECK(td_scene_node_at(s, 30, 30) == NULL); /* a hidden */
  CHECK_EQ_INT(td_scene_node_set_visible(a, 1), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);

  /* Node state round-trips. */
  CHECK_EQ_INT(td_scene_node_set_opaque(b, 1), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_color(b, 10, 20, 30, 255), TD_OK);
  td_scene_node_info info;
  CHECK_EQ_INT(td_scene_node_get_info(b, &info), TD_OK);
  CHECK_EQ_INT(info.layer, TD_LAYER_TOP);
  CHECK_EQ_INT(info.x, 50);
  CHECK_EQ_INT(info.w, 100);
  CHECK(info.visible == 1);
  CHECK(info.opaque == 1);
  CHECK(info.texture == NULL);
  CHECK_EQ_INT(info.has_color, 1);
  CHECK_EQ_INT(info.color[0], 10);
  CHECK_EQ_INT(info.color[1], 20);
  CHECK_EQ_INT(info.color[2], 30);
  CHECK_EQ_INT(info.color[3], 255);

  /* Removing a node damages its rect and keeps the order valid. */
  CHECK(td_scene_node_at(s, 120, 120) == b); /* only b reaches here */
  td_scene_remove(s, b);
  CHECK_EQ_INT(td_scene_node_count(s), 2);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK(rect_eq(&d, 50, 50, 100, 100));
  CHECK(td_scene_node_at(s, 120, 120) == NULL); /* b gone */

  /* invalidate_all damages every remaining node. */
  td_scene_invalidate_all(s);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(s, &d), TD_ERR_NOTFOUND);

  /* Argument validation. */
  CHECK_EQ_INT(td_scene_node_set_geometry(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_layer(NULL, TD_LAYER_TOP), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_layer(a, TD_LAYER_COUNT), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_visible(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_opaque(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_texture(NULL, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_set_color(NULL, 0, 0, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_raise(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_lower(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_get_info(NULL, &info), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_node_get_info(a, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_take_damage(NULL, &d), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_damage(NULL, &d), TD_ERR_INVALID);
  CHECK(td_scene_add(NULL, TD_LAYER_NORMAL) == NULL);
  CHECK(td_scene_add(s, TD_LAYER_COUNT) == NULL);
  CHECK(td_scene_node_at(NULL, 0, 0) == NULL);
  CHECK(td_scene_render_node(NULL, 0) == NULL);
  td_scene_remove(s, NULL); /* NULL-safe */
  td_scene_remove(NULL, a); /* NULL-safe */
  td_scene_damage_node(NULL); /* NULL-safe */
  td_scene_destroy(NULL);     /* NULL-safe */

  td_scene_destroy(s);

  if (g_failures != 0) {
    fprintf(stderr, "test-scene: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-scene: ok\n");
  return 0;
}
