/* test-wayland-xdg.c — real libwayland-client exercises xdg-shell:
 * bind xdg_wm_base, create an xdg_toplevel, run the initial configure/ack
 * handshake, commit a shm buffer, and create/configure/destroy an
 * xdg_positioner + xdg_popup.
 *
 * The server runs in the parent; the client is a forked child so its blocking
 * wl_display_roundtrip() is serviced by the parent's td_loop_run_once().  The
 * parent also sends xdg_wm_base.ping once the toplevel exists, and the client
 * must answer pong.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct cfg_state {
  uint32_t serial;
  int got;
};

struct top_state {
  int configured;
  int32_t width;
  int32_t height;
  int closed;
};

struct wm_state {
  int ponged;
};

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t xdg_name, xdg_version;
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
    g->shm_version = version;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
    g->xdg_version = version;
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

/* ---- xdg_wm_base ---- */
static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  struct wm_state *st = data;
  st->ponged = 1;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {
    .ping = wm_ping,
};

/* ---- xdg_surface ---- */
static void surface_configure(void *data, struct xdg_surface *s,
                              uint32_t serial) {
  (void)s;
  struct cfg_state *st = data;
  st->serial = serial;
  st->got = 1;
}
static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = surface_configure,
};

/* ---- xdg_toplevel ---- */
static void top_configure(void *data, struct xdg_toplevel *t, int32_t width,
                          int32_t height, struct wl_array *states) {
  (void)t;
  (void)states;
  struct top_state *st = data;
  st->configured = 1;
  st->width = width;
  st->height = height;
}
static void top_close(void *data, struct xdg_toplevel *t) {
  (void)t;
  struct top_state *st = data;
  st->closed = 1;
}
static void top_configure_bounds(void *data, struct xdg_toplevel *t,
                                 int32_t width, int32_t height) {
  (void)data;
  (void)t;
  (void)width;
  (void)height;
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

/* ---- xdg_popup ---- */
static void popup_configure(void *data, struct xdg_popup *p, int32_t x,
                            int32_t y, int32_t width, int32_t height) {
  (void)p;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
  struct cfg_state *st = data;
  st->got = 2; /* popup configure seen */
}
static void popup_done(void *data, struct xdg_popup *p) {
  (void)p;
  struct cfg_state *st = data;
  st->serial = 0; /* mark popup done */
}
static void popup_repositioned(void *data, struct xdg_popup *p,
                               uint32_t token) {
  (void)data;
  (void)p;
  (void)token;
}
static const struct xdg_popup_listener popup_listener = {
    .configure = popup_configure,
    .popup_done = popup_done,
    .repositioned = popup_repositioned,
};

/* ---- shm buffer ---- */
static int buf_released = 0;
static void buf_release(void *data, struct wl_buffer *b) {
  (void)data;
  (void)b;
  buf_released = 1;
}
static const struct wl_buffer_listener buf_listener = {
    .release = buf_release,
};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/xdgshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  int size = stride * h;
  if (ftruncate(fd, size) != 0) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
  close(fd);
  if (pool == NULL) {
    return NULL;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  return buf;
}

/* Runs in the forked child.  Returns a small exit code; 0 = success. */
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
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  uint32_t xver = g.xdg_version < 6 ? g.xdg_version : 6;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm =
      wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, xver);
  struct wm_state wmst = {0};
  xdg_wm_base_add_listener(wm, &wm_listener, &wmst);

  /* --- toplevel handshake --- */
  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  struct cfg_state xs_cfg = {0};
  xdg_surface_add_listener(xs, &xdg_surface_listener, &xs_cfg);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  struct top_state topst = {0};
  xdg_toplevel_add_listener(top, &top_listener, &topst);
  xdg_toplevel_set_title(top, "TD XDG Test");
  xdg_toplevel_set_app_id(top, "td.test");
  xdg_toplevel_set_min_size(top, 1, 1);
  xdg_toplevel_set_max_size(top, 4096, 4096);

  wl_surface_commit(surface); /* initial commit: no buffer */
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (!topst.configured || !xs_cfg.got || xs_cfg.serial == 0) {
    return 6;
  }
  xdg_surface_ack_configure(xs, xs_cfg.serial);

  struct wl_buffer *buf = make_buffer(shm, 64, 64);
  if (buf == NULL) {
    return 7;
  }
  wl_buffer_add_listener(buf, &buf_listener, NULL);
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }
  if (!buf_released) {
    return 9;
  }

  /* --- positioner + popup --- */
  struct wl_surface *psurf = wl_compositor_create_surface(compositor);
  struct xdg_surface *pxs = xdg_wm_base_get_xdg_surface(wm, psurf);
  struct cfg_state pxs_cfg = {0};
  xdg_surface_add_listener(pxs, &xdg_surface_listener, &pxs_cfg);
  struct xdg_positioner *pos = xdg_wm_base_create_positioner(wm);
  xdg_positioner_set_size(pos, 100, 50);
  xdg_positioner_set_anchor_rect(pos, 0, 0, 1, 1);
  xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
  xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  struct xdg_popup *pop = xdg_surface_get_popup(pxs, xs, pos);
  struct cfg_state popst = {0};
  xdg_popup_add_listener(pop, &popup_listener, &popst);

  wl_surface_commit(psurf); /* initial popup commit: no buffer */
  if (wl_display_roundtrip(dpy) < 0) {
    return 10;
  }
  if (popst.got != 2 || !pxs_cfg.got || pxs_cfg.serial == 0) {
    return 11;
  }
  xdg_surface_ack_configure(pxs, pxs_cfg.serial);
  /* Flush the popup ack before the (possibly skipped) ping wait loop. */
  if (wl_display_roundtrip(dpy) < 0) {
    return 12;
  }

  /* Let the parent's ping arrive and answer it. */
  for (int i = 0; i < 50 && !wmst.ponged; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 12;
    }
  }

  xdg_popup_destroy(pop);
  xdg_positioner_destroy(pos);
  xdg_surface_destroy(pxs);
  wl_surface_destroy(psurf);

  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  wl_buffer_destroy(buf);

  int rc = 0;
  if (!wmst.ponged) {
    rc = 13;
  }
  xdg_wm_base_destroy(wm);
  wl_shm_destroy(shm);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return rc;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlxgd-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_xdg(NULL), TD_ERR_INVALID);
  /* ping with no clients is a no-op */
  CHECK_EQ_INT(td_wl_server_xdg_ping(srv), 0);
  CHECK_EQ_INT(td_wl_server_xdg_ping(NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-xdg"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-xdg"));
  }

  int status = 0;
  int saw_child = 0;
  int pinged = 0;
  for (int i = 0; i < 800; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      saw_child = 1;
      break;
    }
    if (!pinged && td_wl_server_xdg_toplevel_count(srv) >= 1) {
      CHECK(td_wl_server_xdg_ping(srv) >= 1);
      pinged = 1;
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

  CHECK(td_wl_server_xdg_configure_count(srv) >= 2); /* toplevel + popup */
  CHECK(td_wl_server_xdg_ack_count(srv) >= 2);
  CHECK(td_wl_server_xdg_toplevel_count(srv) >= 1);
  CHECK(td_wl_server_xdg_popup_count(srv) >= 1);
  CHECK(td_wl_server_xdg_pong_count(srv) >= 1);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-xdg: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-xdg: ok\n");
  return 0;
}