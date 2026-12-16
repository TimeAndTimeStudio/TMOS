/* test-wayland-layer-composite.c — layer surfaces composite as panels.
 *
 * A real client maps a blue xdg toplevel and a red zwlr_layer_shell panel
 * anchored TOP|LEFT|RIGHT (32px tall, exclusive zone 12).  The parent
 * composites 128x128 and checks:
 *   - the panel (TOP layer) covers the overlapping top part of the window,
 *   - below the panel the window is visible again,
 *   - the rest is the black background,
 *   - td_wl_server_layer_exclusive() reports top=12 and nothing on the other
 *     edges; after the client exits both the panel and the exclusive zone are
 *     gone.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define EXPECT_RED 0xFF0000FFu
#define EXPECT_BLUE 0x0000FFFFu
#define EXPECT_BLACK 0x000000FFu

struct c_globals {
  uint32_t compositor_name, compositor_version, shm_name, xdg_name, layer_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
  } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
    g->layer_name = name;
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

static uint32_t layer_serial;
static int layer_configured;
static void lsurf_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)w;
  (void)h;
  layer_serial = serial;
  layer_configured = 1;
}
static void lsurf_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = lsurf_configure,
    .closed = lsurf_closed,
};

/* shm buffer filled with one ARGB colour (0xAARRGGBB). */
static struct wl_buffer *fill_buffer(struct wl_shm *shm, int w, int h,
                                     uint32_t argb) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/lshm-XXXXXX", rd);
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
  uint32_t *px = mmap(NULL, (size_t)stride * h, PROT_READ | PROT_WRITE,
                      MAP_SHARED, fd, 0);
  if (px == MAP_FAILED) {
    close(fd);
    return NULL;
  }
  for (int i = 0; i < w * h; i++) {
    px[i] = argb;
  }
  munmap(px, (size_t)stride * h);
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

static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.layer_name == 0) {
    return 4;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  struct zwlr_layer_shell_v1 *shell =
      wl_registry_bind(reg, g.layer_name, &zwlr_layer_shell_v1_interface, 4);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  /* Window: blue 64x64 at the cascade position. */
  struct wl_surface *ws = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, ws);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.layer.window");
  wl_surface_commit(ws);
  if (wl_display_roundtrip(dpy) < 0 || !xdg_configured) {
    return 5;
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  struct wl_buffer *wb = fill_buffer(shm, 64, 64, 0xFF0000FFu);
  if (wb == NULL) {
    return 6;
  }
  wl_surface_attach(ws, wb, 0, 0);
  wl_surface_damage(ws, 0, 0, 64, 64);
  wl_surface_commit(ws);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }

  /* Panel: red, TOP layer, anchored top/left/right, 64px tall, zone 12. */
  struct wl_surface *ls = wl_compositor_create_surface(compositor);
  struct zwlr_layer_surface_v1 *layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, ls, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "td-test-panel");
  zwlr_layer_surface_v1_add_listener(layer, &layer_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(layer, 0, 32);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 12);
  wl_surface_commit(ls);
  for (int i = 0; i < 200 && !layer_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 8;
    }
  }
  if (!layer_configured) {
    return 9;
  }
  zwlr_layer_surface_v1_ack_configure(layer, layer_serial);
  struct wl_buffer *lb = fill_buffer(shm, 32, 32, 0xFFFF0000u);
  if (lb == NULL) {
    return 10;
  }
  wl_surface_attach(ls, lb, 0, 0);
  wl_surface_damage(ls, 0, 0, 32, 32);
  wl_surface_commit(ls);
  for (int i = 0; i < 300; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 11;
    }
  }
  return wl_display_get_error(dpy) == 0 ? 0 : 12;
}

int main(void) {
  char run_dir[] = "/tmp/td-wllayer-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-layer"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int32_t top = -1, bottom = -1, left = -1, right = -1;
  CHECK_EQ_INT(td_wl_server_layer_exclusive(NULL, &top, &bottom, &left, &right),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right),
               TD_OK);
  CHECK_EQ_INT(top, 0);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-layer"));
  }

  int ready = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_window_count(srv) >= 1 &&
        td_wl_server_layer_surface_count(srv) >= 1 &&
        td_wl_server_layer_mapped_count(srv) >= 1) {
      ready = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(ready && "window + mapped panel did not appear");
  if (!ready) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 1;
  }
  CHECK_EQ_INT(td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right),
               TD_OK);
  CHECK_EQ_INT(top, 12);
  CHECK_EQ_INT(bottom, 0);
  CHECK_EQ_INT(left, 0);
  CHECK_EQ_INT(right, 0);

  int rc = td_wl_server_composite(srv, 128, 128);
  if (rc == TD_ERR_NOTFOUND) {
    printf("test-wayland-layer-composite: SKIP (no ICD)\n");
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    rmdir(run_dir);
    return 0;
  }
  CHECK_EQ_INT(rc, TD_OK);
  /* Panel covers the top 32px, including the window's top part. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 5, 5), EXPECT_RED);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 40, 20), EXPECT_RED);
  /* Below the panel the window (at 0,0) is visible, then background. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 40, 40), EXPECT_BLUE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 5, 100), EXPECT_BLACK);

  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_layer_surface_count(srv) == 0 &&
        td_wl_server_window_count(srv) == 0) {
      break;
    }
  }
  CHECK_EQ_INT(td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right),
               TD_OK);
  CHECK_EQ_INT(top, 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-layer-composite: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-layer-composite: ok\n");
  return 0;
}