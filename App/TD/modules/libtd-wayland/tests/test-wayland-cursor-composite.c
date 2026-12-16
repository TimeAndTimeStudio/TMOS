/* test-wayland-cursor-composite.c — the cursor is drawn on top of the scene.
 *
 * One real client maps a (black) 64x64 toplevel.  The parent composites the scene,
 * enables a solid white cursor, and checks that cursor pixels overwrite the
 * window while the rest of the window/background is unchanged; hiding the
 * cursor restores the scene pixel.  Skipped (exit 0) without a Vulkan ICD.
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

#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define EXPECT_RED 0xFF0000FFu
#define EXPECT_WHITE 0xFFFFFFFFu
#define EXPECT_BLACK 0x000000FFu

struct c_globals {
  uint32_t compositor_name, compositor_version, shm_name, xdg_name;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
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
  }
}
static void c_reg_global_remove(void *data, struct wl_registry *reg,
                                uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener c_reg_listener = {
    .global = c_reg_global,
    .global_remove = c_reg_global_remove,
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

static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &c_reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0) {
    return 4;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);
  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.cursor");
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0 || !xdg_configured) {
    return 5;
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return 6;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/curshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return 6;
  }
  unlink(path);
  int stride = 64 * 4;
  if (ftruncate(fd, stride * 64) != 0) {
    close(fd);
    return 6;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * 64);
  close(fd);
  if (pool == NULL) {
    return 6;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, 64, 64, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (buf == NULL) {
    return 6;
  }
  /* The shm buffer starts as opaque black, which is enough to see the white
   * cursor and the black background around it. */
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }
  /* Stay up while the parent composites. */
  for (int i = 0; i < 300; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 8;
    }
  }
  return wl_display_get_error(dpy) == 0 ? 0 : 9;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlcur-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-cursor"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int32_t cx = 0, cy = 0, cs = 0;
  uint32_t crgba = 0;
  CHECK_EQ_INT(td_wl_server_cursor_info(srv, &cx, &cy, &cs, &crgba), 0);
  CHECK_EQ_INT(td_wl_server_set_cursor(NULL, 1, 1, 8, 0xFFFFFFFFu),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_set_cursor(srv, 1, 1, 0, 0xFFFFFFFFu),
               TD_ERR_INVALID);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-cursor"));
  }
  int mapped = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_window_count(srv) >= 1) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(mapped);
  if (!mapped) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 1;
  }

  int rc = td_wl_server_composite(srv, 128, 128);
  if (rc == TD_ERR_NOTFOUND) {
    printf("test-wayland-cursor-composite: SKIP (no ICD)\n");
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 0;
  }
  CHECK_EQ_INT(rc, TD_OK);
  uint32_t before = td_wl_server_composited_pixel(srv, 12, 12);
  CHECK_EQ_INT(before, 0); /* transparent shm buffer over the scene */

  CHECK_EQ_INT(td_wl_server_set_cursor(srv, 10, 10, 8, 0xFFFFFFFFu), TD_OK);
  CHECK(td_wl_server_cursor_info(srv, &cx, &cy, &cs, &crgba) == 1);
  CHECK_EQ_INT(cx, 10);
  CHECK_EQ_INT(cy, 10);
  CHECK_EQ_INT(cs, 8);
  CHECK_EQ_INT((long)crgba, 0xFFFFFFFF);
  CHECK_EQ_INT(td_wl_server_composite(srv, 128, 128), TD_OK);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 12, 12), EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10, 10), EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 17, 17), EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 18, 18), 0);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 127, 127), EXPECT_BLACK);

  td_wl_server_hide_cursor(srv);
  CHECK_EQ_INT(td_wl_server_cursor_info(srv, NULL, NULL, NULL, NULL), 0);
  CHECK_EQ_INT(td_wl_server_composite(srv, 128, 128), TD_OK);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 12, 12), 0);

  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_window_count(srv) == 0) {
      break;
    }
  }
  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-cursor-composite: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-cursor-composite: ok\n");
  return 0;
}