/* test-wayland-xdg-output.c — zxdg_output_manager_v1 with a real client.
 *
 * A real libwayland-client child binds `wl_output` plus the xdg-output manager
 * and asks for a `zxdg_output_v1`.  The server must report the virtual output's
 * logical geometry (0,0 1920x1080) and identity (name/description).  A second
 * manager bound at v2 must additionally receive the (deprecated-in-v3) `done`
 * event, while the v3 object must not.
 */
#include <errno.h>
#include <fcntl.h>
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
#include "xdg-output-unstable-v1-client-protocol.h"

struct c_globals {
  uint32_t output_name, output_version;
  uint32_t mgr_name, mgr_version;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                         const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_output") == 0) {
    g->output_name = name;
    g->output_version = version;
  } else if (strcmp(interface, "zxdg_output_manager_v1") == 0) {
    g->mgr_name = name;
    g->mgr_version = version;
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

struct out_state {
  int positions, sizes, dones, names, descriptions;
  int32_t lx, ly, lw, lh;
  char name[64];
  char description[128];
};

static void xo_logical_position(void *data, struct zxdg_output_v1 *xo, int32_t x,
                                int32_t y) {
  (void)xo;
  struct out_state *st = data;
  st->positions++;
  st->lx = x;
  st->ly = y;
}
static void xo_logical_size(void *data, struct zxdg_output_v1 *xo, int32_t w,
                            int32_t h) {
  (void)xo;
  struct out_state *st = data;
  st->sizes++;
  st->lw = w;
  st->lh = h;
}
static void xo_done(void *data, struct zxdg_output_v1 *xo) {
  (void)xo;
  ((struct out_state *)data)->dones++;
}
static void xo_name(void *data, struct zxdg_output_v1 *xo, const char *name) {
  (void)xo;
  struct out_state *st = data;
  st->names++;
  snprintf(st->name, sizeof(st->name), "%s", name);
}
static void xo_description(void *data, struct zxdg_output_v1 *xo,
                           const char *description) {
  (void)xo;
  struct out_state *st = data;
  st->descriptions++;
  snprintf(st->description, sizeof(st->description), "%s", description);
}
static const struct zxdg_output_v1_listener xo_listener = {
    .logical_position = xo_logical_position,
    .logical_size = xo_logical_size,
    .done = xo_done,
    .name = xo_name,
    .description = xo_description,
};

/* Runs in the child.  Writes 'R' when all checks pass, then blocks until the
 * parent releases it so the live-object counts can be observed. */
static int run_client(const char *socket_name, int stop_fd, int ready_fd) {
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
  if (g.output_name == 0 || g.mgr_name == 0) {
    return 4;
  }

  uint32_t out_ver = g.output_version < 4 ? g.output_version : 4;
  struct wl_output *output =
      wl_registry_bind(reg, g.output_name, &wl_output_interface, out_ver);

  /* v3 manager: name/description but no `done`. */
  struct zxdg_output_manager_v1 *mgr = wl_registry_bind(
      reg, g.mgr_name, &zxdg_output_manager_v1_interface, 3);
  struct out_state st3;
  memset(&st3, 0, sizeof(st3));
  struct zxdg_output_v1 *xo3 = zxdg_output_manager_v1_get_xdg_output(mgr, output);
  zxdg_output_v1_add_listener(xo3, &xo_listener, &st3);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (st3.positions < 1 || st3.sizes < 1) {
    return 6;
  }
  if (st3.lx != 0 || st3.ly != 0 || st3.lw != 1920 || st3.lh != 1080) {
    return 7;
  }
  if (st3.names < 1 || strcmp(st3.name, "TD-1") != 0) {
    return 8;
  }
  if (st3.descriptions < 1 || st3.description[0] == '\0') {
    return 9;
  }
  if (st3.dones != 0) {
    return 10; /* v3 must not send done */
  }

  /* v2 manager: same geometry plus the `done` event. */
  struct zxdg_output_manager_v1 *mgr2 = wl_registry_bind(
      reg, g.mgr_name, &zxdg_output_manager_v1_interface, 2);
  struct out_state st2;
  memset(&st2, 0, sizeof(st2));
  struct zxdg_output_v1 *xo2 =
      zxdg_output_manager_v1_get_xdg_output(mgr2, output);
  zxdg_output_v1_add_listener(xo2, &xo_listener, &st2);
  if (wl_display_roundtrip(dpy) < 0) {
    return 11;
  }
  if (st2.dones < 1) {
    return 12; /* v2 must send done */
  }
  if (st2.lx != 0 || st2.lw != 1920 || st2.lh != 1080) {
    return 13;
  }

  char sig = 'R';
  if (write(ready_fd, &sig, 1) != 1) {
    return 14;
  }
  close(ready_fd);

  char c;
  ssize_t r;
  do {
    r = read(stop_fd, &c, 1);
  } while (r < 0 && errno == EINTR);
  close(stop_fd);

  zxdg_output_v1_destroy(xo2);
  zxdg_output_manager_v1_destroy(mgr2);
  zxdg_output_v1_destroy(xo3);
  zxdg_output_manager_v1_destroy(mgr);
  wl_output_destroy(output);
  wl_registry_destroy(reg);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlxout-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-xout"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  CHECK_EQ_INT(td_wl_server_last_xdg_output(srv, NULL), TD_ERR_INVALID);
  td_wl_output_info before;
  CHECK_EQ_INT(td_wl_server_last_xdg_output(srv, &before), TD_ERR_NOTFOUND);

  int rel[2];
  int ready[2];
  CHECK_EQ_INT(pipe(rel), 0);
  CHECK_EQ_INT(pipe(ready), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    close(ready[0]);
    _exit(run_client("wayland-td-xout", rel[0], ready[1]));
  }
  close(rel[0]);
  close(ready[1]);
  CHECK_EQ_INT(fcntl(ready[0], F_SETFL, O_NONBLOCK), 0);

  int child_done = 0;
  int child_exited = 0;
  int status = 0;
  for (int i = 0; i < 3000; i++) {
    char b;
    if (read(ready[0], &b, 1) == 1) {
      child_done = 1;
      break;
    }
    if (waitpid(pid, &status, WNOHANG) == pid) {
      child_exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  close(ready[0]);

  if (!child_done && !child_exited) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "xdg-output client did not finish in time");
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }
  CHECK(child_done && "xdg-output client failed");
  if (!child_done) {
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }

  /* Two live zxdg_output_v1 objects (v3 + v2) while the client is connected. */
  CHECK_EQ_INT(td_wl_server_xdg_output_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_xdg_output_created_count(srv), 2);

  td_wl_output_info info;
  CHECK_EQ_INT(td_wl_server_last_xdg_output(srv, &info), TD_OK);
  CHECK_EQ_INT(info.logical_x, 0);
  CHECK_EQ_INT(info.logical_y, 0);
  CHECK_EQ_INT(info.width, 1920);
  CHECK_EQ_INT(info.height, 1080);
  CHECK(strcmp(info.name, "TD-1") == 0);
  CHECK(info.description[0] != '\0');

  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_xdg_output_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-xdg-output: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-xdg-output: ok\n");
  return 0;
}