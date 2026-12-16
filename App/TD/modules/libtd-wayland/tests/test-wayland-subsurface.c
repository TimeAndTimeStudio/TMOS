/* test-wayland-subsurface.c — core wl_subcompositor / wl_subsurface.
 *
 * A real libwayland-client child creates a parent and a child surface, turns
 * the child into a subsurface, sets its position, restacks it above the parent
 * and toggles sync/desync.  The server (parent) records the placement state and
 * the child's teardown drops the subsurface (no leak).
 */
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t subcompositor_name, subcompositor_version;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                         const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_subcompositor") == 0) {
    g->subcompositor_name = name;
    g->subcompositor_version = version;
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

/* Runs in the forked child. */
static int run_client(const char *socket_name, int stop_fd) {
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
  if (g.compositor_name == 0 || g.subcompositor_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t scver =
      g.subcompositor_version < 1 ? g.subcompositor_version : 1;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_subcompositor *subcompositor = wl_registry_bind(
      reg, g.subcompositor_name, &wl_subcompositor_interface, scver);

  struct wl_surface *parent = wl_compositor_create_surface(compositor);
  struct wl_surface *child = wl_compositor_create_surface(compositor);
  struct wl_subsurface *sub =
      wl_subcompositor_get_subsurface(subcompositor, child, parent);

  wl_subsurface_set_position(sub, 10, 20);
  wl_subsurface_place_above(sub, parent);
  wl_subsurface_set_desync(sub);
  wl_subsurface_set_sync(sub); /* last call: synchronized */
  wl_surface_commit(child);
  wl_surface_commit(parent);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }

  /* Stay alive until the parent is done observing. */
  char c;
  ssize_t n;
  do {
    n = read(stop_fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  close(stop_fd);

  wl_subsurface_destroy(sub);
  wl_surface_destroy(child);
  wl_surface_destroy(parent);
  wl_subcompositor_destroy(subcompositor);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlsub-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-subsurface"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int rel[2];
  CHECK_EQ_INT(pipe(rel), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    _exit(run_client("wayland-td-subsurface", rel[0]));
  }
  close(rel[0]);

  /* Wait until the client has set a subsurface position. */
  int seen = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_subsurface_position_count(srv) >= 1) {
      seen = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(seen && "subsurface set_position did not arrive");

  CHECK_EQ_INT(td_wl_server_subsurface_count(srv), 1);
  CHECK(td_wl_server_subsurface_position_count(srv) >= 1);
  CHECK(td_wl_server_subsurface_place_count(srv) >= 1);

  td_wl_subsurface_info info;
  CHECK_EQ_INT(td_wl_server_last_subsurface(srv, &info), TD_OK);
  CHECK_EQ_INT(info.x, 10);
  CHECK_EQ_INT(info.y, 20);
  CHECK_EQ_INT(info.sync, 1); /* last set_sync wins */
  CHECK(info.has_parent);

  /* Release the client and let the disconnect be processed. */
  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  int status = 0;
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 100 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  /* The subsurface role (and its object) is gone with the client. */
  CHECK_EQ_INT(td_wl_server_subsurface_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-subsurface: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-subsurface: ok\n");
  return 0;
}