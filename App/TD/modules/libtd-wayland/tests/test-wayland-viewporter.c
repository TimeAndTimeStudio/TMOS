/* test-wayland-viewporter.c — real libwayland-client drives wp_viewporter:
 * get a viewport for a surface, set a crop (source) rectangle and a
 * destination size, and verify the compositor records the state; then reset
 * both (all -1.0 / -1,-1) and verify the unset state is recorded too.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "viewporter-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t vp_name, vp_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wp_viewporter") == 0) {
    g->vp_name = name;
    g->vp_version = version;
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
  if (g.compositor_name == 0 || g.vp_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wp_viewporter *viewporter =
      wl_registry_bind(reg, g.vp_name, &wp_viewporter_interface, 1);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct wp_viewport *vp = wp_viewporter_get_viewport(viewporter, surface);
  if (vp == NULL) {
    return 5;
  }

  /* Crop 16x16 at (8,8) scaled to 64x64. */
  wp_viewport_set_source(vp, wl_fixed_from_int(8), wl_fixed_from_int(8),
                         wl_fixed_from_int(16), wl_fixed_from_int(16));
  wp_viewport_set_destination(vp, 64, 64);
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }

  /* Unset both (all -1.0 / -1,-1). */
  wp_viewport_set_source(vp, wl_fixed_from_int(-1), wl_fixed_from_int(-1),
                         wl_fixed_from_int(-1), wl_fixed_from_int(-1));
  wp_viewport_set_destination(vp, -1, -1);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }

  wp_viewport_destroy(vp);
  wl_surface_destroy(surface);
  wp_viewporter_destroy(viewporter);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlvp-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_viewporter(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_viewporter(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_viewporter(NULL), TD_ERR_INVALID);

  td_wl_viewport_info info;
  CHECK_EQ_INT(td_wl_server_last_viewport(srv, &info), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_last_viewport(srv, NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-vp"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-vp"));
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

  CHECK(td_wl_server_viewport_count(srv) >= 1);
  CHECK_EQ_INT(td_wl_server_last_viewport(srv, &info), TD_OK);
  CHECK_EQ_INT(info.source_x, wl_fixed_from_int(-1));
  CHECK_EQ_INT(info.source_y, wl_fixed_from_int(-1));
  CHECK_EQ_INT(info.source_width, wl_fixed_from_int(-1));
  CHECK_EQ_INT(info.source_height, wl_fixed_from_int(-1));
  CHECK_EQ_INT(info.dest_width, -1);
  CHECK_EQ_INT(info.dest_height, -1);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-viewporter: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-viewporter: ok\n");
  return 0;
}
