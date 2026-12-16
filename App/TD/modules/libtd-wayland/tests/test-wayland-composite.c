/* test-wayland-composite.c — GPU compositing of two real client windows.
 *
 * Two forked libwayland-client children each map an xdg_toplevel whose shm
 * buffer is filled with a distinct colour (red / blue).  The parent (compositor)
 * composites the window scene through libtd-render's td_vkcomp and checks the
 * resulting pixels:
 *   - the lower (first mapped) window is at (0,0), the upper at (32,32),
 *   - each window's exclusive region shows its own colour,
 *   - the overlap shows the top window,
 *   - a click on the lower window raises it (click-to-focus), so the overlap
 *     then shows that window's colour.
 *
 * Skipped (exit 0) when no Vulkan ICD/device is available.
 */
#include <errno.h>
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

#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

/* wl_shm ARGB8888 words are 0xAARRGGBB; in memory they are B,G,R,A (BGRA). */
#define RED_ARGB 0xFFFF0000u  /* opaque red */
#define BLUE_ARGB 0xFF0000FFu /* opaque blue */

/* Canonical 0xRRGGBBAA pixels returned by td_wl_server_composited_pixel(). */
#define EXPECT_RED 0xFF0000FFu
#define EXPECT_BLUE 0x0000FFFFu
#define EXPECT_BLACK 0x000000FFu

#define WIN_W 64
#define WIN_H 64
#define OUT_W 128
#define OUT_H 128

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t xdg_name, xdg_version;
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
    g->shm_version = version;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
    g->xdg_version = version;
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

struct xdg_state {
  uint32_t serial;
  int configured;
};
static void xdg_surf_configure(void *data, struct xdg_surface *s,
                               uint32_t serial) {
  (void)s;
  struct xdg_state *st = data;
  st->serial = serial;
  st->configured = 1;
}
static const struct xdg_surface_listener xdg_surf_listener = {
    .configure = xdg_surf_configure,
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
static void top_bounds(void *data, struct xdg_toplevel *t, int32_t w,
                       int32_t h) {
  (void)data;
  (void)t;
  (void)w;
  (void)h;
}
static void top_caps(void *data, struct xdg_toplevel *t, struct wl_array *c) {
  (void)data;
  (void)t;
  (void)c;
}
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
    .configure_bounds = top_bounds,
    .wm_capabilities = top_caps,
};
static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

/* Create an shm wl_buffer and fill every pixel with `argb`. */
static struct wl_buffer *c_make_buffer(struct wl_shm *shm, int w, int h,
                                       uint32_t argb) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/compshm-XXXXXX", rd);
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
  void *map = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (map == MAP_FAILED) {
    close(fd);
    return NULL;
  }
  uint32_t *px = map;
  for (int i = 0; i < w * h; i++) {
    px[i] = argb;
  }
  munmap(map, (size_t)size);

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

/* Runs in the forked child: map one toplevel, then block until the parent
 * writes a release byte on `stop_fd`. */
static int run_client(const char *socket_name, const char *app_id,
                      uint32_t argb, int stop_fd) {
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
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  uint32_t xver = g.xdg_version < 6 ? g.xdg_version : 6;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm =
      wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, xver);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  struct xdg_state xst;
  memset(&xst, 0, sizeof(xst));
  xdg_surface_add_listener(xs, &xdg_surf_listener, &xst);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_title(top, app_id);
  xdg_toplevel_set_app_id(top, app_id);

  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (!xst.configured) {
    return 6;
  }
  xdg_surface_ack_configure(xs, xst.serial);

  struct wl_buffer *buf = c_make_buffer(shm, WIN_W, WIN_H, argb);
  if (buf == NULL) {
    return 7;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }

  /* Stay mapped (and keep the buffer alive) until the parent is done. */
  char c;
  ssize_t n;
  do {
    n = read(stop_fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  close(stop_fd);

  wl_buffer_destroy(buf);
  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  xdg_wm_base_destroy(wm);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

static uint32_t expect_for(const char *app_id) {
  return strcmp(app_id, "td.comp.red") == 0 ? EXPECT_RED : EXPECT_BLUE;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlcomp-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-composite"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int rel[2];
  CHECK_EQ_INT(pipe(rel), 0);
  pid_t pa = fork();
  CHECK(pa >= 0);
  if (pa == 0) {
    close(rel[1]);
    _exit(run_client("wayland-td-composite", "td.comp.red", RED_ARGB, rel[0]));
  }
  pid_t pb = fork();
  CHECK(pb >= 0);
  if (pb == 0) {
    close(rel[1]);
    _exit(run_client("wayland-td-composite", "td.comp.blue", BLUE_ARGB, rel[0]));
  }
  close(rel[0]);

  /* Wait until both toplevels are mapped. */
  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_window_count(srv) >= 2) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(mapped && "both windows did not map in time");
  if (!mapped) {
    kill(pa, SIGKILL);
    kill(pb, SIGKILL);
    waitpid(pa, NULL, 0);
    waitpid(pb, NULL, 0);
    return 1;
  }

  td_wl_window_info w0, w1;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &w0), TD_OK);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  /* Cascade: bottom at (0,0), top at (32,32). */
  CHECK_EQ_INT(w0.x, 0);
  CHECK_EQ_INT(w1.x, 32);
  CHECK_EQ_INT(w0.y, 0);
  CHECK_EQ_INT(w1.y, 32);

  int crc = td_wl_server_composite(srv, OUT_W, OUT_H);
  if (crc == TD_ERR_NOTFOUND) {
    printf("test-wayland-composite: SKIP (no Vulkan ICD/device)\n");
    (void)write(rel[1], "xx", 2);
    close(rel[1]);
    waitpid(pa, NULL, 0);
    waitpid(pb, NULL, 0);
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 0;
  }
  CHECK_EQ_INT(crc, TD_OK);

  printf("test-wayland-composite: device '%s' software=%d\n",
         td_wl_server_composite_device(srv),
         td_wl_server_composite_is_software(srv));

  /* Exclusive regions + overlap (top window wins) + background. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 5, 5), expect_for(w0.app_id));
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 80, 80),
               expect_for(w1.app_id));
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 40, 40),
               expect_for(w1.app_id));
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 120, 120), EXPECT_BLACK);
  CHECK_EQ_INT(td_wl_server_composite_count(srv), 1);
  CHECK(td_wl_server_composite_time_ns(srv) != 0);

  /* Click the lower window (at 5,5): it raises and becomes the top layer.
   * (The clients register no wl_pointer, so the send count is 0; the server
   * still updates the pointer position and applies click-to-focus.) */
  CHECK(td_wl_server_seat_pointer_motion(srv, 1, 5, 5) >= 0);
  CHECK(td_wl_server_seat_pointer_button(
            srv, 2, 0x110, WL_POINTER_BUTTON_STATE_PRESSED) >= 0);

  /* The clicked (formerly lower) window is now the top-most entry. */
  td_wl_window_info wa, wb;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &wa), TD_OK);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &wb), TD_OK);
  CHECK(strcmp(wb.app_id, w0.app_id) == 0);

  CHECK_EQ_INT(td_wl_server_composite(srv, OUT_W, OUT_H), TD_OK);
  CHECK_EQ_INT(td_wl_server_composite_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 40, 40),
               expect_for(w0.app_id)); /* raised window now on top */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 5, 5), expect_for(w0.app_id));
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 80, 80),
               expect_for(w1.app_id));

  /* Release both children and reap them. */
  CHECK_EQ_INT((int)write(rel[1], "xx", 2), 2);
  close(rel[1]);
  int status_a = 0, status_b = 0;
  waitpid(pa, &status_a, 0);
  waitpid(pb, &status_b, 0);
  CHECK(WIFEXITED(status_a));
  CHECK(WIFEXITED(status_b));
  CHECK_EQ_INT(WEXITSTATUS(status_a), 0);
  CHECK_EQ_INT(WEXITSTATUS(status_b), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-composite: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-composite: ok\n");
  return 0;
}