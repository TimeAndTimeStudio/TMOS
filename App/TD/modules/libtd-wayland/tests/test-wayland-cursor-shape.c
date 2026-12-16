/* test-wayland-cursor-shape.c — real libwayland-client drives cursor-shape-v1:
 * get a cursor-shape device for a wl_pointer, set a valid shape (TEXT) and
 * verify the server records it, then set an invalid shape and verify the
 * server raises `invalid_shape` (breaking the connection).
 */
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

struct globals {
  uint32_t seat_name, seat_version;
  uint32_t cs_name, cs_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
    g->seat_version = version;
  } else if (strcmp(interface, "wp_cursor_shape_manager_v1") == 0) {
    g->cs_name = name;
    g->cs_version = version;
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

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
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
    .capabilities = seat_capabilities,
    .name = seat_name_ev,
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
  if (g.seat_name == 0 || g.cs_name == 0) {
    return 4;
  }

  uint32_t sver = g.seat_version < 5 ? g.seat_version : 5;
  struct wl_seat *seat =
      wl_registry_bind(reg, g.seat_name, &wl_seat_interface, sver);
  struct wp_cursor_shape_manager_v1 *mgr = wl_registry_bind(
      reg, g.cs_name, &wp_cursor_shape_manager_v1_interface, 1);
  wl_seat_add_listener(seat, &seat_listener, NULL);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }

  struct wl_pointer *pointer = wl_seat_get_pointer(seat);
  struct wp_cursor_shape_device_v1 *dev =
      wp_cursor_shape_manager_v1_get_pointer(mgr, pointer);
  if (dev == NULL) {
    return 6;
  }

  /* Valid shape (TEXT = 9). */
  wp_cursor_shape_device_v1_set_shape(dev, 0, 9);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7; /* should not fail */
  }

  /* Invalid shape (0 is not a valid enum) -> server posts invalid_shape. */
  wp_cursor_shape_device_v1_set_shape(dev, 0, 0);
  if (wl_display_roundtrip(dpy) < 0) {
    /* Expected: the connection was torn down by the protocol error. */
    return 0;
  }
  return 8; /* the error should have broken the connection */
}

int main(void) {
  char run_dir[] = "/tmp/td-wlcs-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_cursor_shape(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_cursor_shape(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_cursor_shape(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_last_cursor_shape(srv), 0);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-cs"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-cs"));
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

  CHECK(td_wl_server_cursor_shape_device_count(srv) >= 1);
  CHECK(td_wl_server_cursor_shape_count(srv) >= 1);
  CHECK_EQ_INT(td_wl_server_last_cursor_shape(srv), 9); /* TEXT */

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-cursor-shape: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-cursor-shape: ok\n");
  return 0;
}
