/* test-wayland-dnd.c — wl_data_device_manager drag-and-drop session.
 *
 * Two real libwayland-client children each map an xdg_toplevel and bind the
 * data-device manager.  The source child starts a drag with a real
 * wl_data_source offering "text/plain"; the parent (compositor) moves the
 * pointer over the target window, which must receive
 * data_offer -> enter -> motion -> drop.  The target calls receive() and reads
 * the payload the source writes through the forwarded wl_data_source.send()
 * pipe, then finish(), which must reach the source as dnd_finished + action.
 *
 * A second drag is moved off every window and released: the source must get
 * cancelled() and the compositor must report a cancelled session.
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

#define PAYLOAD "dnd-payload"

static int g_cmd_fd = -1;
static struct wl_display *g_target_dpy;

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, xdg_name, seat_name, mgr_name;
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
  } else if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
  } else if (strcmp(interface, "wl_data_device_manager") == 0) {
    g->mgr_name = name;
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

static uint32_t xdg_serial;
static int xdg_configured;
static void xdg_surf_configure(void *data, struct xdg_surface *s, uint32_t serial) {
  (void)data;
  (void)s;
  xdg_serial = serial;
  xdg_configured = 1;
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
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
};
static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static struct wl_buffer *c_make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/dndshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  if (ftruncate(fd, stride * h) != 0) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * h);
  close(fd);
  if (pool == NULL) {
    return NULL;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  return buf;
}

/* ------------------------------------------------------------- target side */

struct target_state {
  int enters, motions, leaves, drops;
  int mime_count;
  int source_actions;
  int action;
  struct wl_data_offer *offer;
  int got_payload;
};

static void t_offer_mime(void *data, struct wl_data_offer *o,
                         const char *mime_type) {
  (void)o;
  (void)mime_type;
  ((struct target_state *)data)->mime_count++;
}
static void t_offer_source_actions(void *data, struct wl_data_offer *o,
                                   uint32_t actions) {
  (void)o;
  ((struct target_state *)data)->source_actions = (int)actions;
}
static void t_offer_action(void *data, struct wl_data_offer *o,
                           uint32_t action) {
  (void)o;
  ((struct target_state *)data)->action = (int)action;
}
static const struct wl_data_offer_listener target_offer_listener = {
    .offer = t_offer_mime,
    .source_actions = t_offer_source_actions,
    .action = t_offer_action,
};

static void t_dev_data_offer(void *data, struct wl_data_device *dev,
                             struct wl_data_offer *id) {
  (void)dev;
  struct target_state *st = data;
  st->offer = id;
  wl_data_offer_add_listener(id, &target_offer_listener, st);
}
static void t_dev_enter(void *data, struct wl_data_device *dev, uint32_t serial,
                        struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y,
                        struct wl_data_offer *id) {
  (void)dev;
  (void)serial;
  (void)surface;
  (void)x;
  (void)y;
  struct target_state *st = data;
  st->enters++;
  st->offer = id;
  if (id != NULL) {
    wl_data_offer_set_actions(id, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                              WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  }
}
static void t_dev_leave(void *data, struct wl_data_device *dev) {
  (void)dev;
  struct target_state *st = data;
  st->leaves++;
  if (st->offer != NULL) {
    wl_data_offer_destroy(st->offer);
    st->offer = NULL;
  }
}
static void t_dev_motion(void *data, struct wl_data_device *dev, uint32_t time,
                         wl_fixed_t x, wl_fixed_t y) {
  (void)dev;
  (void)time;
  (void)x;
  (void)y;
  ((struct target_state *)data)->motions++;
}
static void t_dev_drop(void *data, struct wl_data_device *dev) {
  (void)dev;
  struct target_state *st = data;
  st->drops++;
  if (st->offer == NULL) {
    return;
  }
  int p[2];
  if (pipe(p) != 0) {
    return;
  }
  wl_data_offer_accept(st->offer, 0, "text/plain");
  wl_data_offer_receive(st->offer, "text/plain", p[1]);
  close(p[1]);
  if (g_target_dpy != NULL) {
    wl_display_flush(g_target_dpy);
  }
  char buf[64];
  ssize_t n = read(p[0], buf, sizeof(buf) - 1);
  close(p[0]);
  if (n > 0) {
    buf[n] = '\0';
    if (strcmp(buf, PAYLOAD) == 0) {
      st->got_payload = 1;
    }
  }
  wl_data_offer_finish(st->offer);
  wl_data_offer_destroy(st->offer);
  st->offer = NULL;
}
static void t_dev_selection(void *data, struct wl_data_device *dev,
                            struct wl_data_offer *id) {
  (void)data;
  (void)dev;
  (void)id;
}
static const struct wl_data_device_listener target_dev_listener = {
    .data_offer = t_dev_data_offer,
    .enter = t_dev_enter,
    .leave = t_dev_leave,
    .motion = t_dev_motion,
    .drop = t_dev_drop,
    .selection = t_dev_selection,
};

/* ------------------------------------------------------------- source side */

struct source_state {
  int targets, cancels, drop_performed, finished, actions;
  char mime[64];
  uint32_t action;
};

static void s_src_target(void *data, struct wl_data_source *s,
                         const char *mime_type) {
  (void)s;
  struct source_state *st = data;
  st->targets++;
  snprintf(st->mime, sizeof(st->mime), "%s", mime_type != NULL ? mime_type : "");
}
static void s_src_send(void *data, struct wl_data_source *s,
                       const char *mime_type, int32_t fd) {
  (void)data;
  (void)s;
  (void)mime_type;
  ssize_t ignored = write(fd, PAYLOAD, strlen(PAYLOAD));
  (void)ignored;
  close(fd);
}
static void s_src_cancelled(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->cancels++;
}
static void s_src_drop_performed(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->drop_performed++;
}
static void s_src_finished(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->finished++;
}
static void s_src_action(void *data, struct wl_data_source *s, uint32_t action) {
  (void)s;
  struct source_state *st = data;
  st->actions++;
  st->action = action;
}
static const struct wl_data_source_listener source_listener = {
    .target = s_src_target,
    .send = s_src_send,
    .cancelled = s_src_cancelled,
    .dnd_drop_performed = s_src_drop_performed,
    .dnd_finished = s_src_finished,
    .action = s_src_action,
};

/* ------------------------------------------------------------ connect/map */

struct conn {
  struct wl_display *dpy;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct xdg_wm_base *wm;
  struct wl_seat *seat;
  struct wl_data_device_manager *mgr;
  struct wl_data_device *dev;
};

static int conn_open(struct conn *c, const char *socket_name) {
  memset(c, 0, sizeof(*c));
  c->dpy = wl_display_connect(socket_name);
  if (c->dpy == NULL) {
    return 1;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(c->dpy);
  wl_registry_add_listener(reg, &c_reg_listener, &g);
  if (wl_display_roundtrip(c->dpy) < 0) {
    return 2;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.seat_name == 0 || g.mgr_name == 0) {
    return 3;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  c->compositor = wl_registry_bind(reg, g.compositor_name,
                                   &wl_compositor_interface, cver);
  c->shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  c->wm = wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  c->seat = wl_registry_bind(reg, g.seat_name, &wl_seat_interface, 3);
  c->mgr = wl_registry_bind(reg, g.mgr_name, &wl_data_device_manager_interface,
                            3);
  xdg_wm_base_add_listener(c->wm, &wm_listener, NULL);
  wl_seat_add_listener(c->seat, &seat_listener, NULL);
  c->dev = wl_data_device_manager_get_data_device(c->mgr, c->seat);
  return 0;
}

static struct wl_surface *map_toplevel(struct conn *c, const char *app_id,
                                       int w, int h) {
  struct wl_surface *surface = wl_compositor_create_surface(c->compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(c->wm, surface);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xdg_surf_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, app_id);
  xdg_toplevel_set_title(top, app_id);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(c->dpy) < 0 || !xdg_configured) {
    return NULL;
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  struct wl_buffer *buf = c_make_buffer(c->shm, w, h);
  if (buf == NULL) {
    return NULL;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, w, h);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(c->dpy) < 0) {
    return NULL;
  }
  return surface;
}

static int run_target(const char *socket_name) {
  struct conn c;
  if (conn_open(&c, socket_name) != 0) {
    return 2;
  }
  struct target_state st;
  memset(&st, 0, sizeof(st));
  wl_data_device_add_listener(c.dev, &target_dev_listener, &st);
  g_target_dpy = c.dpy;
  if (map_toplevel(&c, "td.dnd.target", 64, 64) == NULL) {
    return 3;
  }
  /* Stay up while the parent checks the finished session + runs the cancel
   * phase, then exit. */
  for (int i = 0; i < 2000; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 4;
    }
  }
  if (st.enters != 2 || st.drops != 1 || !st.got_payload) {
    return 5;
  }
  if (st.mime_count < 1) {
    return 6;
  }
  if (st.source_actions != (WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
                             WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE)) {
    return 7;
  }
  if (st.action != WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) {
    return 8;
  }
  return 0;
}

static int run_source(const char *socket_name) {
  struct conn c;
  if (conn_open(&c, socket_name) != 0) {
    return 2;
  }
  struct source_state st;
  memset(&st, 0, sizeof(st));
  struct wl_data_source *src = wl_data_device_manager_create_data_source(c.mgr);
  wl_data_source_add_listener(src, &source_listener, &st);
  wl_data_source_offer(src, "text/plain");
  wl_data_source_offer(src, "text/uri-list");
  wl_data_source_set_actions(src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
                                      WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
  struct wl_surface *origin = map_toplevel(&c, "td.dnd.source", 64, 64);
  if (origin == NULL) {
    return 3;
  }

  char cmd;
  /* 1. full drop */
  if (read(g_cmd_fd, &cmd, 1) != 1 || cmd != 'D') {
    return 4;
  }
  wl_data_device_start_drag(c.dev, src, origin, NULL, 0);
  for (int i = 0; i < 400 && st.finished == 0; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 5;
    }
  }
  if (st.finished != 1 || st.drop_performed != 1 || st.targets < 1) {
    return 6;
  }
  if (st.mime[0] == '\0' || strcmp(st.mime, "text/plain") != 0) {
    return 7;
  }
  if (st.action != WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) {
    return 8;
  }

  /* 2. cancelled drag */
  if (read(g_cmd_fd, &cmd, 1) != 1 || cmd != 'C') {
    return 9;
  }
  wl_data_device_start_drag(c.dev, src, origin, NULL, 0);
  for (int i = 0; i < 400 && st.cancels == 0; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 10;
    }
  }
  if (st.cancels != 1) {
    return 11;
  }
  return 0;
}

static void drain_until(td_loop *loop, pid_t pid, int *status) {
  for (int i = 0; i < 2000; i++) {
    pid_t r = waitpid(pid, status, WNOHANG);
    if (r == pid) {
      return;
    }
    (void)td_loop_run_once(loop, 5);
  }
  *status = -1;
}

int main(void) {
  char run_dir[] = "/tmp/td-wldnd-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);
  g_cmd_fd = pfd[0];

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_data_device(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-dnd"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pt = fork();
  CHECK(pt >= 0);
  if (pt == 0) {
    _exit(run_target("wayland-td-dnd"));
  }
  pid_t ps = fork();
  CHECK(ps >= 0);
  if (ps == 0) {
    _exit(run_source("wayland-td-dnd"));
  }
  close(pfd[0]);

  int mapped = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_window_count(srv) >= 2) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(mapped && "both windows did not map in time");
  if (!mapped) {
    kill(ps, SIGKILL);
    kill(pt, SIGKILL);
    waitpid(ps, NULL, 0);
    waitpid(pt, NULL, 0);
    return 1;
  }

  /* Find the target window and pick a point covered only by it (the two
   * windows are cascaded by 32px; which child maps first is not fixed). */
  int32_t tx = -1, ty = -1;
  uint64_t wn = td_wl_server_window_count(srv);
  for (uint64_t i = 0; i < wn; i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, (uint64_t)i, &wi) == TD_OK &&
        strcmp(wi.app_id, "td.dnd.target") == 0) {
      tx = wi.x;
      ty = wi.y;
      break;
    }
  }
  CHECK(tx >= 0 && ty >= 0);
  int32_t px = tx + 4;
  int32_t py = ty + 4;
  /* Pointer over the target window only. */
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 1, px, py), 0);
  CHECK_EQ_INT(write(pfd[1], "D", 1), 1);

  int entered = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_drag_enter_count(srv) >= 1) {
      entered = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(entered && "drag never entered the target window");

  td_wl_drag_info di;
  CHECK_EQ_INT(td_wl_server_drag_info(srv, &di), TD_OK);
  CHECK(di.active);
  CHECK(di.has_target);
  CHECK(strcmp(di.app_id, "td.dnd.target") == 0);

  /* Let the target's set_actions reach the source. */
  for (int i = 0; i < 50 && di.action == 0; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    CHECK_EQ_INT(td_wl_server_drag_info(srv, &di), TD_OK);
  }
  CHECK_EQ_INT(di.action, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  CHECK(td_wl_server_drag_action_count(srv) >= 1);

  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 2, px + 1, py + 1), 0);
  CHECK_EQ_INT(td_wl_server_drag_motion_count(srv), 1);

  CHECK_EQ_INT(td_wl_server_seat_pointer_button(
                   srv, 3, 0x110, WL_POINTER_BUTTON_STATE_RELEASED),
               1);
  CHECK_EQ_INT(td_wl_server_drag_drop_count(srv), 1);

  int finished = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_drag_finished_count(srv) >= 1) {
      finished = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(finished && "dnd_finished never reached the source");
  CHECK_EQ_INT(td_wl_server_drag_cancel_count(srv), 0);

  /* Second drag: move off every window and release -> cancelled. */
  CHECK_EQ_INT(write(pfd[1], "C", 1), 1);
  int entered2 = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_drag_enter_count(srv) >= 2) {
      entered2 = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(entered2 && "second drag never entered the target");
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 4, 500, 500), 0);
  CHECK(td_wl_server_drag_leave_count(srv) >= 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(
                   srv, 5, 0x110, WL_POINTER_BUTTON_STATE_RELEASED),
               1);
  CHECK_EQ_INT(td_wl_server_drag_cancel_count(srv), 1);

  int st_t = 0, st_s = 0;
  drain_until(loop, pt, &st_t);
  drain_until(loop, ps, &st_s);
  CHECK(WIFEXITED(st_t));
  CHECK_EQ_INT(WEXITSTATUS(st_t), 0);
  CHECK(WIFEXITED(st_s));
  CHECK_EQ_INT(WEXITSTATUS(st_s), 0);

  /* Nothing leaks once both clients are gone. */
  for (int i = 0; i < 200; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_window_count(srv) == 0 &&
        td_wl_server_data_offer_count(srv) == 0) {
      break;
    }
  }
  CHECK_EQ_INT(td_wl_server_window_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_data_offer_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_data_source_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_data_device_count(srv), 0);

  close(pfd[1]);
  td_wl_server_destroy(srv);
  td_loop_free(loop);
  return g_failures != 0;
}