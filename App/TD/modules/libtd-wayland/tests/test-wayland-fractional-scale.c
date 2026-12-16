/* test-wayland-fractional-scale.c — real libwayland-client drives
 * fractional-scale-v1: get a fractional-scale object for a surface and verify
 * the server sends `preferred_scale` (120 = 1.0x for our emulated output).
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "fractional-scale-v1-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t fs_name, fs_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wp_fractional_scale_manager_v1") == 0) {
    g->fs_name = name;
    g->fs_version = version;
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

struct fs_state {
  int scales;
  uint32_t last_scale;
};
static void fs_preferred_scale(void *data, struct wp_fractional_scale_v1 *fs,
                               uint32_t scale) {
  (void)fs;
  struct fs_state *st = data;
  st->scales++;
  st->last_scale = scale;
}
static const struct wp_fractional_scale_v1_listener fs_listener = {
    .preferred_scale = fs_preferred_scale,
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
  if (g.compositor_name == 0 || g.fs_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wp_fractional_scale_manager_v1 *mgr = wl_registry_bind(
      reg, g.fs_name, &wp_fractional_scale_manager_v1_interface, 1);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct wp_fractional_scale_v1 *fs =
      wp_fractional_scale_manager_v1_get_fractional_scale(mgr, surface);
  if (fs == NULL) {
    return 5;
  }
  struct fs_state st = {0};
  wp_fractional_scale_v1_add_listener(fs, &fs_listener, &st);
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }
  if (st.scales < 1 || st.last_scale != 120) {
    return 7;
  }

  wp_fractional_scale_v1_destroy(fs);
  wl_surface_destroy(surface);
  wp_fractional_scale_manager_v1_destroy(mgr);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlfs-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_fractional_scale(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_fractional_scale(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_fractional_scale(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_last_fractional_scale(srv), 0);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-fs"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-fs"));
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

  CHECK(td_wl_server_fractional_scale_count(srv) >= 1);
  CHECK_EQ_INT(td_wl_server_last_fractional_scale(srv), 120);
  CHECK_EQ_INT(td_wl_server_fractional_scale_count(NULL), 0);
  CHECK_EQ_INT(td_wl_server_last_fractional_scale(NULL), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-fractional-scale: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-fractional-scale: ok\n");
  return 0;
}
