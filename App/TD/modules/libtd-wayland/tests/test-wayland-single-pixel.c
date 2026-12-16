/* test-wayland-single-pixel.c — real libwayland-client drives
 * single-pixel-buffer-v1: create a 1x1 solid-colour wl_buffer, attach it to a
 * surface and commit, and verify the server records the colour and releases
 * the buffer.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "single-pixel-buffer-v1-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t sp_name, sp_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wp_single_pixel_buffer_manager_v1") == 0) {
    g->sp_name = name;
    g->sp_version = version;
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

struct buffer_state {
  int released;
};
static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((struct buffer_state *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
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
  if (g.compositor_name == 0 || g.sp_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wp_single_pixel_buffer_manager_v1 *mgr = wl_registry_bind(
      reg, g.sp_name, &wp_single_pixel_buffer_manager_v1_interface, 1);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct wl_buffer *buf = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
      mgr, 0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u);
  if (buf == NULL) {
    return 5;
  }
  struct buffer_state st = {0};
  wl_buffer_add_listener(buf, &buffer_listener, &st);

  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 1, 1);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }
  if (!st.released) {
    return 7;
  }

  wl_buffer_destroy(buf);
  wl_surface_destroy(surface);
  wp_single_pixel_buffer_manager_v1_destroy(mgr);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlsp-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_single_pixel_buffer(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_single_pixel_buffer(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_single_pixel_buffer(NULL), TD_ERR_INVALID);

  td_wl_solid_buffer_info info;
  CHECK_EQ_INT(td_wl_server_last_single_pixel_buffer(srv, &info),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_last_single_pixel_buffer(srv, NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-sp"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-sp"));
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

  CHECK(td_wl_server_single_pixel_buffer_count(srv) >= 1);
  CHECK_EQ_INT(td_wl_server_last_single_pixel_buffer(srv, &info), TD_OK);
  CHECK_EQ_INT(info.r, 0x11223344u);
  CHECK_EQ_INT(info.g, 0x55667788u);
  CHECK_EQ_INT(info.b, 0x99aabbccu);
  CHECK_EQ_INT(info.a, 0xddeeff00u);
  CHECK_EQ_INT(info.width, 1);
  CHECK_EQ_INT(info.height, 1);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-single-pixel: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-single-pixel: ok\n");
  return 0;
}
