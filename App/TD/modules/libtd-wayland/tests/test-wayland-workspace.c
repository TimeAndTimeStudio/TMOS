/* test-wayland-workspace.c — per-window virtual workspace visibility (M3).
 *
 * The window list is built directly (no client) so the test can exercise the
 * rule that only windows on the server's active workspace are visible to
 * compositing, hit-testing and focus.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server.h>

#include "td-wl-internal.h"

#include "test.h"
#include "td-error.h"
#include "td-wayland.h"

static void add_window(struct td_wl_server *srv, struct td_wl_window *win,
                       struct td_wl_surface *surf, int workspace, int32_t x) {
  memset(win, 0, sizeof(*win));
  memset(surf, 0, sizeof(*surf));
  win->srv = srv;
  win->surface = surf;
  win->x = x;
  win->y = 10;
  win->width = 100;
  win->height = 80;
  win->mapped = 1;
  win->workspace = workspace;
  wl_list_insert(srv->windows.prev, &win->link);
}

int main(void) {
  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  struct td_wl_window w0, w1;
  struct td_wl_surface s0, s1;
  add_window(srv, &w0, &s0, 0, 0);
  add_window(srv, &w1, &s1, 0, 200);

  /* Start: both windows on workspace 0, the active one. */
  CHECK_EQ_INT(td_wl_server_active_workspace(srv), 0);
  CHECK_EQ_INT(td_wl_server_visible_window_count(srv), 2);

  td_wl_window_info info;
  CHECK_EQ_INT(td_wl_server_window_at(srv, 10, 20, &info), TD_OK);
  CHECK_EQ_INT(info.workspace, 0);
  CHECK_EQ_INT(info.visible, 1);

  /* A window parked on workspace 1 is hidden while workspace 0 is active. */
  CHECK_EQ_INT(td_wl_server_window_set_workspace(srv, 1, 1), TD_OK);
  CHECK_EQ_INT(td_wl_server_visible_window_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_window_at(srv, 210, 20, &info), TD_ERR_NOTFOUND);

  uint32_t ws = 99;
  CHECK_EQ_INT(td_wl_server_window_workspace(srv, 1, &ws), TD_OK);
  CHECK_EQ_INT(ws, 1);

  /* Switching makes the parked window visible and hides the old one. */
  CHECK_EQ_INT(td_wl_server_set_active_workspace(srv, 1), TD_OK);
  CHECK_EQ_INT(td_wl_server_active_workspace(srv), 1);
  CHECK_EQ_INT(td_wl_server_visible_window_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_window_at(srv, 10, 20, &info), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_window_at(srv, 210, 20, &info), TD_OK);
  CHECK_EQ_INT(info.visible, 1);
  CHECK_EQ_INT(info.workspace, 1);

  /* Focus never stays on a hidden window.  Raising w0 puts it at index 1
   * (list becomes [w1, w0]) and focuses it. */
  CHECK_EQ_INT(td_wl_server_window_raise(srv, 0), TD_OK);
  CHECK((srv->focused == &w0));
  CHECK_EQ_INT(td_wl_server_set_active_workspace(srv, 0), TD_OK);
  CHECK((srv->focused == &w0));

  /* Moving the focused window away drops focus (nothing visible to take it). */
  CHECK_EQ_INT(td_wl_server_window_set_workspace(srv, 1, 2), TD_OK);
  CHECK((srv->focused == NULL));

  /* Bounds. */
  CHECK_EQ_INT(td_wl_server_set_active_workspace(srv, TD_WL_MAX_WORKSPACES),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_window_set_workspace(srv, 0, TD_WL_MAX_WORKSPACES),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_window_set_workspace(srv, 9, 0), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_set_active_workspace(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_visible_window_count(NULL), 0);

  /* A workspace switch back restores exactly the windows parked there. */
  CHECK_EQ_INT(td_wl_server_set_active_workspace(srv, 2), TD_OK);
  CHECK_EQ_INT(td_wl_server_visible_window_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_window_at(srv, 10, 20, &info), TD_OK);
  CHECK_EQ_INT(info.workspace, 2);

  td_wl_server_destroy(srv);
  return g_failures != 0;
}