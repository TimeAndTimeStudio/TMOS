/* test-wayland-decoration.c — real libwayland-client drives xdg-decoration:
 * create an xdg_toplevel, bind a zxdg_toplevel_decoration_v1, and verify the
 * compositor answers every set_mode/unset_mode with `configure(client_side)`
 * (this compositor has no server-side decorations).
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t xdg_name, xdg_version;
  uint32_t deco_name, deco_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
    g->xdg_version = version;
  } else if (strcmp(interface, "zxdg_decoration_manager_v1") == 0) {
    g->deco_name = name;
    g->deco_version = version;
  }
}
static void reg_global_remove(void *data, struct wl_registry *reg,
                              uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener reg_listener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static void xs_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
  (void)data;
  xdg_surface_ack_configure(xs, serial);
}
static const struct xdg_surface_listener xs_listener = {
    .configure = xs_configure,
};

static void top_configure(void *data, struct xdg_toplevel *t, int32_t w,
                          int32_t h, struct wl_array *states) {
  (void)data;
  (void)t;
  (void)w;
  (void)h;
  (void)states;
}
static void top_close(void *data, struct xdg_toplevel *t) {
  (void)data;
  (void)t;
}
static void top_configure_bounds(void *data, struct xdg_toplevel *t, int32_t w,
                                 int32_t h) {
  (void)data;
  (void)t;
  (void)w;
  (void)h;
}
static void top_wm_capabilities(void *data, struct xdg_toplevel *t,
                                struct wl_array *caps) {
  (void)data;
  (void)t;
  (void)caps;
}
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
    .configure_bounds = top_configure_bounds,
    .wm_capabilities = top_wm_capabilities,
};

struct deco_state {
  int configures;
  uint32_t mode;
};
static void deco_configure(void *data,
                           struct zxdg_toplevel_decoration_v1 *deco,
                           uint32_t mode) {
  (void)deco;
  struct deco_state *st = data;
  st->configures++;
  st->mode = mode;
}
static const struct zxdg_toplevel_decoration_v1_listener deco_listener = {
    .configure = deco_configure,
};

/* Runs in the forked child.  Returns 0 on success. */
static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.xdg_name == 0 || g.deco_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t xver = g.xdg_version < 6 ? g.xdg_version : 6;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, xver);
  struct zxdg_decoration_manager_v1 *mgr = wl_registry_bind(
      reg, g.deco_name, &zxdg_decoration_manager_v1_interface, 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_title(top, "TD decoration test");
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }

  struct zxdg_toplevel_decoration_v1 *deco =
      zxdg_decoration_manager_v1_get_toplevel_decoration(mgr, top);
  struct deco_state st = {0};
  zxdg_toplevel_decoration_v1_add_listener(deco, &deco_listener, &st);

  zxdg_toplevel_decoration_v1_set_mode(
      deco, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }
  if (st.configures != 1 ||
      st.mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE) {
    return 7;
  }

  /* Requesting server-side falls back to client-side (not implemented). */
  zxdg_toplevel_decoration_v1_set_mode(
      deco, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }
  if (st.configures != 2 ||
      st.mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE) {
    return 9;
  }

  zxdg_toplevel_decoration_v1_unset_mode(deco);
  if (wl_display_roundtrip(dpy) < 0) {
    return 10;
  }
  if (st.configures != 3 ||
      st.mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE) {
    return 11;
  }

  zxdg_toplevel_decoration_v1_destroy(deco);
  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  zxdg_decoration_manager_v1_destroy(mgr);
  xdg_wm_base_destroy(wm);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wldeco-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_decoration(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_decoration(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_decoration(NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-deco"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-deco"));
  }

  int status = 0;
  int saw_child = 0;
  for (int i = 0; i < 800; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      saw_child = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  if (!saw_child) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "client did not finish in time");
  } else {
    CHECK(WIFEXITED(status));
    CHECK_EQ_INT(WEXITSTATUS(status), 0);
  }

  CHECK(td_wl_server_decoration_count(srv) >= 1);
  CHECK(td_wl_server_decoration_configure_count(srv) >= 3);
  CHECK_EQ_INT(td_wl_server_last_decoration_mode(srv), 1); /* client_side */

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-decoration: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-decoration: ok\n");
  return 0;
}