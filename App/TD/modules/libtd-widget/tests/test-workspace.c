/* test-workspace.c — libtd-widget workspace model (phase M3).
 *
 * Exercises workspace assignment, visibility driven by the active workspace,
 * damage-on-switch, the "switch to the active workspace is a no-op" case, and
 * argument validation.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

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
  CHECK(a != NULL && b != NULL && c != NULL);
  CHECK_EQ_INT(td_scene_node_set_geometry(a, 0, 0, 100, 100), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(b, 100, 0, 100, 100), TD_OK);
  CHECK_EQ_INT(td_scene_node_set_geometry(c, 200, 0, 100, 100), TD_OK);

  td_workspace_set *ws = td_workspace_set_create(2);
  CHECK(ws != NULL);
  CHECK_EQ_INT(td_workspace_count(ws), 2);
  CHECK_EQ_INT(td_workspace_active(ws), 0);

  /* Assign a, b to the active workspace 0 and c to inactive workspace 1. */
  CHECK_EQ_INT(td_workspace_assign(ws, 0, a), TD_OK);
  CHECK_EQ_INT(td_workspace_assign(ws, 0, b), TD_OK);
  CHECK_EQ_INT(td_workspace_assign(ws, 1, c), TD_OK);
  CHECK_EQ_INT(td_workspace_node_count(ws, 0), 2);
  CHECK_EQ_INT(td_workspace_node_count(ws, 1), 1);
  CHECK_EQ_INT(td_workspace_of(ws, a), 0);
  CHECK_EQ_INT(td_workspace_of(ws, c), 1);
  /* Active workspace's nodes stay visible; the other workspace's nodes hide. */
  CHECK_EQ_INT(node_visible(a), 1);
  CHECK_EQ_INT(node_visible(b), 1);
  CHECK_EQ_INT(node_visible(c), 0);

  /* Clear setup damage, then switch to workspace 1: c shows, a/b hide. */
  td_rect d;
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_ERR_NOTFOUND);

  CHECK_EQ_INT(td_workspace_switch(ws, 1), TD_OK);
  CHECK_EQ_INT(td_workspace_active(ws), 1);
  CHECK_EQ_INT(node_visible(c), 1);
  CHECK_EQ_INT(node_visible(a), 0);
  CHECK_EQ_INT(node_visible(b), 0);
  /* Every node changed visibility, so the switch damaged something. */
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_ERR_NOTFOUND);

  /* Switching to the already-active workspace is a no-op (no needless redraw). */
  CHECK_EQ_INT(td_workspace_switch(ws, 1), TD_OK);
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_ERR_NOTFOUND);

  /* Back to workspace 0. */
  CHECK_EQ_INT(td_workspace_switch(ws, 0), TD_OK);
  CHECK_EQ_INT(node_visible(a), 1);
  CHECK_EQ_INT(node_visible(c), 0);
  CHECK_EQ_INT(td_scene_take_damage(sc, &d), TD_OK);

  /* Moving a to the inactive workspace 1 hides it. */
  CHECK_EQ_INT(td_workspace_assign(ws, 1, a), TD_OK);
  CHECK_EQ_INT(td_workspace_of(ws, a), 1);
  CHECK_EQ_INT(td_workspace_node_count(ws, 0), 1);
  CHECK_EQ_INT(td_workspace_node_count(ws, 1), 2);
  CHECK_EQ_INT(node_visible(a), 0);
  /* Re-assigning to the same workspace keeps the count stable. */
  CHECK_EQ_INT(td_workspace_assign(ws, 1, a), TD_OK);
  CHECK_EQ_INT(td_workspace_node_count(ws, 1), 2);

  /* Unassign. */
  CHECK_EQ_INT(td_workspace_unassign(ws, a), TD_OK);
  CHECK_EQ_INT(td_workspace_of(ws, a), -1);
  CHECK_EQ_INT(td_workspace_node_count(ws, 1), 1);
  CHECK_EQ_INT(td_workspace_unassign(ws, a), TD_ERR_NOTFOUND);

  /* Argument validation. */
  CHECK(td_workspace_set_create(0) == NULL);
  CHECK(td_workspace_set_create(-1) == NULL);
  CHECK(td_workspace_set_create(65) == NULL);
  CHECK_EQ_INT(td_workspace_switch(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_switch(ws, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_switch(ws, 2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_assign(ws, -1, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_assign(ws, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_assign(NULL, 0, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_unassign(NULL, a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_unassign(ws, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_workspace_of(NULL, a), -1);
  CHECK_EQ_INT(td_workspace_of(ws, NULL), -1);
  CHECK_EQ_INT(td_workspace_node_count(NULL, 0), 0);
  CHECK_EQ_INT(td_workspace_node_count(ws, -1), 0);
  CHECK_EQ_INT(td_workspace_node_count(ws, 2), 0);
  CHECK_EQ_INT(td_workspace_count(NULL), 0);
  CHECK_EQ_INT(td_workspace_active(NULL), -1);
  td_workspace_set_destroy(NULL); /* NULL-safe */

  td_workspace_set_destroy(ws);
  td_scene_destroy(sc);

  if (g_failures != 0) {
    fprintf(stderr, "test-workspace: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-workspace: ok\n");
  return 0;
}
