/* test-wayland-cursor-sprite.c — wp_cursor_shape drives the composited sprite.
 *
 * A real client sets the pointer shape to TEXT and then DEFAULT.  The parent
 * composites with the cursor at (10,10) and checks the shape-specific pixels:
 * the text I-beam bar/serifs are white while the arrow area is background, then
 * the default arrow fills the top-left triangle.  Skipped without an ICD.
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

#include "cursor-shape-v1-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define EXPECT_WHITE 0xFFFFFFFFu
#define EXPECT_BLACK 0x000000FFu

struct globals {
  uint32_t seat_name, mgr_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  (void)version;
  struct globals *g = data;
  if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
  } else if (strcmp(interface, "wp_cursor_shape_manager_v1") == 0) {
    g->mgr_name = name;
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

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  (void)data;
  (void)seat;
  (void)caps;
}
static void seat_name_ev(void *data, struct wl_seat *seat, const char *name) {
  (void)data;
  (void)seat;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name_ev,
};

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
  if (g.seat_name == 0 || g.mgr_name == 0) {
    return 4;
  }
  struct wl_seat *seat = wl_registry_bind(reg, g.seat_name, &wl_seat_interface, 5);
  wl_seat_add_listener(seat, &seat_listener, NULL);
  struct wp_cursor_shape_manager_v1 *mgr = wl_registry_bind(
      reg, g.mgr_name, &wp_cursor_shape_manager_v1_interface, 1);
  struct wl_pointer *pointer = wl_seat_get_pointer(seat);
  struct wp_cursor_shape_device_v1 *dev =
      wp_cursor_shape_manager_v1_get_pointer(mgr, pointer);
  wp_cursor_shape_device_v1_set_shape(
      dev, 0, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT);
  for (int i = 0; i < 150; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 5;
    }
  }
  wp_cursor_shape_device_v1_set_shape(
      dev, 0, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  for (int i = 0; i < 300; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 6;
    }
  }
  return wl_display_get_error(dpy) == 0 ? 0 : 7;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlsprite-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_cursor_shape(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-sprite"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-sprite"));
  }

  int text_seen = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_last_cursor_shape(srv) ==
        WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT) {
      text_seen = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(text_seen && "client did not set the TEXT cursor shape");
  if (!text_seen) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 1;
  }

  CHECK_EQ_INT(td_wl_server_set_cursor(srv, 10, 10, 16, 0xFFFFFFFFu), TD_OK);
  int rc = td_wl_server_composite(srv, 64, 64);
  if (rc == TD_ERR_NOTFOUND) {
    printf("test-wayland-cursor-sprite: SKIP (no ICD)\n");
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 0;
  }
  CHECK_EQ_INT(rc, TD_OK);
  /* Text I-beam: bar at x=7..8, top serif x=5..10 at y=2. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 7, 10 + 5),
               EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 7, 10 + 2),
               EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 2, 10 + 2),
               EXPECT_BLACK); /* no arrow triangle for TEXT */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 7, 10 + 14),
               EXPECT_BLACK);

  int default_seen = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_last_cursor_shape(srv) ==
        WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT) {
      default_seen = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(default_seen && "client did not switch to DEFAULT");
  CHECK_EQ_INT(td_wl_server_composite(srv, 64, 64), TD_OK);
  /* Arrow triangle: row 2 fills x=0..2, row 5 fills x=0..5. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 2, 10 + 2),
               EXPECT_WHITE);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 7, 10 + 5),
               EXPECT_BLACK);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10 + 1, 10 + 12),
               EXPECT_WHITE); /* tail */

  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 2000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 10) >= 0);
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
    fprintf(stderr, "test-wayland-cursor-sprite: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-cursor-sprite: ok\n");
  return 0;
}