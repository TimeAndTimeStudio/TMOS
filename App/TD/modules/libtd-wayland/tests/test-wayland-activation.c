/* test-wayland-activation.c — xdg_activation_v1 focus hand-off.
 *
 * A real libwayland-client child maps two xdg_toplevels, so the second (last
 * mapped) starts on top and focused.  It then requests an activation token for
 * the *first* surface, receives `done(token)`, and calls
 * `xdg_activation_v1.activate(token, surface1)`.  The server validates the
 * token and raises + focuses that window (the same path click-to-focus uses).
 * The parent observes the two windows, the token/activation counters, the
 * recorded activation, and that focus moved to the activated window.
 *
 * The token is single-use: a second `activate` with the same token is ignored,
 * which the parent verifies.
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
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t xdg_name, xdg_version;
  uint32_t seat_name, seat_version;
  uint32_t act_name, act_version;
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
  } else if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
    g->seat_version = version;
  } else if (strcmp(interface, "xdg_activation_v1") == 0) {
    g->act_name = name;
    g->act_version = version;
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

/* ---- xdg ---- */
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

/* ---- token ---- */
struct tok_state {
  int done;
  char token[64];
};
static void token_done(void *data, struct xdg_activation_token_v1 *t,
                       const char *token) {
  (void)t;
  struct tok_state *st = data;
  st->done = 1;
  snprintf(st->token, sizeof(st->token), "%s", token);
}
static const struct xdg_activation_token_v1_listener token_listener = {
    .done = token_done,
};

static struct wl_buffer *c_make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/actshm-XXXXXX", rd);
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

/* Map one shm-backed toplevel; out params give the surface and its serial. */
static struct wl_surface *map_toplevel(struct wl_display *dpy,
                                       struct wl_compositor *compositor,
                                       struct wl_shm *shm, struct xdg_wm_base *wm,
                                       const char *app_id, uint32_t *serial_out) {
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
  if (wl_display_roundtrip(dpy) < 0 || !xst.configured) {
    return NULL;
  }
  xdg_surface_ack_configure(xs, xst.serial);
  struct wl_buffer *buf = c_make_buffer(shm, 64, 64);
  if (buf == NULL) {
    return NULL;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return NULL;
  }
  if (serial_out != NULL) {
    *serial_out = xst.serial;
  }
  return surface;
}

static int run_client(const char *socket_name, int stop_fd, int ready_fd,
                      int act2_fd) {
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
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.seat_name == 0 || g.act_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  uint32_t xver = g.xdg_version < 6 ? g.xdg_version : 6;
  uint32_t seever = g.seat_version < 5 ? g.seat_version : 5;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm =
      wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, xver);
  struct wl_seat *seat =
      wl_registry_bind(reg, g.seat_name, &wl_seat_interface, seever);
  struct xdg_activation_v1 *act = wl_registry_bind(
      reg, g.act_name, &xdg_activation_v1_interface, g.act_version < 1 ? 1 : 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  /* First map surface1 (bottom), then surface2 (top + focused). */
  uint32_t serial1 = 0;
  struct wl_surface *s1 = map_toplevel(dpy, compositor, shm, wm, "td.act.1",
                                       &serial1);
  if (s1 == NULL) {
    return 5;
  }
  struct wl_surface *s2 = map_toplevel(dpy, compositor, shm, wm, "td.act.2",
                                       NULL);
  if (s2 == NULL) {
    return 6;
  }

  /* Request an activation token for surface1. */
  struct tok_state tok;
  memset(&tok, 0, sizeof(tok));
  struct xdg_activation_token_v1 *t =
      xdg_activation_v1_get_activation_token(act);
  xdg_activation_token_v1_add_listener(t, &token_listener, &tok);
  xdg_activation_token_v1_set_serial(t, serial1, seat);
  xdg_activation_token_v1_set_app_id(t, "td.act.1");
  xdg_activation_token_v1_set_surface(t, s1);
  xdg_activation_token_v1_commit(t);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }
  if (!tok.done || tok.token[0] == '\0') {
    return 8;
  }

  /* Activate surface1: the server must raise + focus it. */
  xdg_activation_v1_activate(act, tok.token, s1);
  if (wl_display_roundtrip(dpy) < 0) {
    return 9;
  }

  char sig = 'R';
  if (write(ready_fd, &sig, 1) != 1) {
    return 10;
  }
  close(ready_fd);

  /* The parent tells us when to try the (single-use) token again. */
  char c;
  ssize_t r;
  do {
    r = read(act2_fd, &c, 1);
  } while (r < 0 && errno == EINTR);
  close(act2_fd);
  xdg_activation_v1_activate(act, tok.token, s1);
  if (wl_display_flush(dpy) < 0) {
    return 11;
  }

  do {
    r = read(stop_fd, &c, 1);
  } while (r < 0 && errno == EINTR);
  close(stop_fd);

  xdg_activation_token_v1_destroy(t);
  xdg_activation_v1_destroy(act);
  wl_seat_destroy(seat);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlact-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_activation(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_activation(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_activation(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-act"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  CHECK_EQ_INT(td_wl_server_last_activation(srv, NULL), TD_ERR_INVALID);
  td_wl_activation_info before;
  CHECK_EQ_INT(td_wl_server_last_activation(srv, &before), TD_ERR_NOTFOUND);

  int rel[2];
  int ready[2];
  int act2[2];
  CHECK_EQ_INT(pipe(rel), 0);
  CHECK_EQ_INT(pipe(ready), 0);
  CHECK_EQ_INT(pipe(act2), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    close(ready[0]);
    close(act2[1]);
    _exit(run_client("wayland-td-act", rel[0], ready[1], act2[0]));
  }
  close(rel[0]);
  close(ready[1]);
  close(act2[0]);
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
    CHECK(0 && "activation client did not finish in time");
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }
  CHECK(child_done && "activation client failed");
  if (!child_done) {
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }

  CHECK_EQ_INT(td_wl_server_window_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_activation_token_done_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_activation_request_count(srv), 1);

  td_wl_activation_info info;
  CHECK_EQ_INT(td_wl_server_last_activation(srv, &info), TD_OK);
  CHECK(info.token[0] != '\0');
  CHECK(strcmp(info.app_id, "td.act.1") == 0);

  /* surface1 was activated: it is now the top-most and focused window. */
  td_wl_window_info w;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w), TD_OK);
  CHECK(strcmp(w.app_id, "td.act.1") == 0);
  CHECK(w.focused);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &w), TD_OK);
  CHECK(strcmp(w.app_id, "td.act.2") == 0);
  CHECK(!w.focused);

  /* Let the client re-send the same (single-use) token; the server must ignore
   * it: no new activate is recorded and geometry is unchanged. */
  CHECK_EQ_INT((int)write(act2[1], "y", 1), 1);
  close(act2[1]);
  for (int i = 0; i < 200; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_activation_request_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w), TD_OK);
  CHECK(strcmp(w.app_id, "td.act.1") == 0);
  CHECK(w.focused);

  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_window_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_activation_token_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-activation: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-activation: ok\n");
  return 0;
}
