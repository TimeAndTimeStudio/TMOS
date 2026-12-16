/* test-wayland-work-area.c — panel exclusive zone becomes the window work area.
 *
 * Mirrors the compositor flow: a client maps a TOP panel (exclusive 24), the
 * parent aggregates the exclusive zone, sets the work area, and only then lets
 * the client map a toplevel.  The toplevel must be placed below the panel.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version, shm_name, xdg_name, shell_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
  } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
    g->shell_name = name;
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

static uint32_t ls_serial;
static int ls_configured;
static void ls_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)w;
  (void)h;
  ls_serial = serial;
  ls_configured = 1;
}
static void ls_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener ls_listener = {
    .configure = ls_configure,
    .closed = ls_closed,
};

static uint32_t xdg_serial;
static int xdg_configured;
static void xs_configure(void *data, struct xdg_surface *s, uint32_t serial) {
  (void)data;
  (void)s;
  xdg_serial = serial;
  xdg_configured = 1;
}
static const struct xdg_surface_listener xs_listener = {.configure = xs_configure};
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
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
};
static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/washm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  if (ftruncate(fd, stride * h) != 0) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * h);
  close(fd);
  if (pool == NULL) {
    return NULL;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  return buf;
}

static int run_client(const char *socket_name, int go_fd) {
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
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.shell_name == 0) {
    return 4;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  struct zwlr_layer_shell_v1 *shell =
      wl_registry_bind(reg, g.shell_name, &zwlr_layer_shell_v1_interface, 4);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  /* Panel first, exclusive 24. */
  struct wl_surface *ps = wl_compositor_create_surface(compositor);
  struct zwlr_layer_surface_v1 *ls = zwlr_layer_shell_v1_get_layer_surface(
      shell, ps, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "wa-panel");
  zwlr_layer_surface_v1_add_listener(ls, &ls_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(ls, 0, 24);
  zwlr_layer_surface_v1_set_exclusive_zone(ls, 24);
  wl_surface_commit(ps);
  for (int i = 0; i < 200 && !ls_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 5;
    }
  }
  if (!ls_configured) {
    return 6;
  }
  zwlr_layer_surface_v1_ack_configure(ls, ls_serial);
  struct wl_buffer *pb = make_buffer(shm, 64, 24);
  if (pb == NULL) {
    return 7;
  }
  wl_surface_attach(ps, pb, 0, 0);
  wl_surface_damage(ps, 0, 0, 64, 24);
  wl_surface_commit(ps);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }

  char go = 0;
  if (read(go_fd, &go, 1) != 1 || go != 'G') {
    return 9;
  }

  /* Window after the work area is reserved. */
  struct wl_surface *ws = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, ws);
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.wa.window");
  wl_surface_commit(ws);
  for (int i = 0; i < 200 && !xdg_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 10;
    }
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  struct wl_buffer *wb = make_buffer(shm, 64, 64);
  if (wb == NULL) {
    return 11;
  }
  wl_surface_attach(ws, wb, 0, 0);
  wl_surface_damage(ws, 0, 0, 64, 64);
  wl_surface_commit(ws);
  for (int i = 0; i < 300; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 12;
    }
  }
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlwa-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-wa"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int32_t wt = -1, wl = -1, wr = -1, wb = -1;
  td_wl_server_work_area(srv, &wt, &wl, &wr, &wb);
  CHECK_EQ_INT(wt, 0);
  CHECK_EQ_INT(td_wl_server_set_work_area(srv, -1, 0, 0, 0), TD_ERR_INVALID);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(pfd[1]);
    _exit(run_client("wayland-td-wa", pfd[0]));
  }
  close(pfd[0]);

  int panel = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_layer_mapped_count(srv) >= 1) {
      panel = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(panel && "panel did not map");
  int32_t top = 0, bottom = 0, left = 0, right = 0;
  CHECK_EQ_INT(td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right),
               TD_OK);
  CHECK_EQ_INT(top, 24);
  CHECK_EQ_INT(td_wl_server_set_work_area(srv, top, left, right, bottom),
               TD_OK);
  td_wl_server_work_area(srv, &wt, &wl, &wr, &wb);
  CHECK_EQ_INT(wt, 24);

  CHECK_EQ_INT(write(pfd[1], "G", 1), 1);
  close(pfd[1]);

  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_window_count(srv) >= 1) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(mapped && "window did not map");

  td_wl_window_info wi;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &wi), TD_OK);
  CHECK_EQ_INT(wi.y, 24); /* work area top, no cascade offset for #0 */
  CHECK_EQ_INT(wi.x, 0);

  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 2000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(reaped);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-work-area: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-work-area: ok\n");
  return 0;
}