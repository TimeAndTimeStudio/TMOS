/* test-wayland-pointer-grab.c — pointer grab routed through the real seat.
 *
 * Two real clients map windows ("td.ptr.a" bottom, "td.ptr.b" top).  The parent
 * grabs the pointer for A's surface:
 *   - motion is delivered to A in A-local coordinates, no enter/leave/raise,
 *   - button press/release goes to A and does NOT change keyboard focus,
 *   - a stale ungrab(serial) is rejected and the grab stays,
 *   - after ungrab the pointer routes to the window under the cursor again.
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

struct c_globals {
  uint32_t compositor_name, compositor_version, shm_name, xdg_name, seat_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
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

static uint32_t xdg_serial;
static int xdg_configured;
static void xs_configure(void *data, struct xdg_surface *s, uint32_t serial) {
  (void)data;
  (void)s;
  xdg_serial = serial;
  xdg_configured = 1;
}
static const struct xdg_surface_listener xs_listener = {.configure = xs_configure};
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

struct ptr_state {
  int motions;
  int buttons;
  int enters;
  int leaves;
  double first_x, first_y;
  double last_x, last_y;
};
static void p_enter(void *data, struct wl_pointer *p, uint32_t serial,
                    struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  (void)p;
  (void)serial;
  (void)s;
  (void)x;
  (void)y;
  ((struct ptr_state *)data)->enters++;
}
static void p_leave(void *data, struct wl_pointer *p, uint32_t serial,
                    struct wl_surface *s) {
  (void)p;
  (void)serial;
  (void)s;
  ((struct ptr_state *)data)->leaves++;
}
static void p_motion(void *data, struct wl_pointer *p, uint32_t time,
                     wl_fixed_t x, wl_fixed_t y) {
  (void)p;
  (void)time;
  struct ptr_state *st = data;
  if (st->motions == 0) {
    st->first_x = wl_fixed_to_double(x);
    st->first_y = wl_fixed_to_double(y);
  }
  st->last_x = wl_fixed_to_double(x);
  st->last_y = wl_fixed_to_double(y);
  st->motions++;
}
static void p_button(void *data, struct wl_pointer *p, uint32_t serial,
                     uint32_t time, uint32_t button, uint32_t state) {
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  (void)state;
  ((struct ptr_state *)data)->buttons++;
}
static void p_axis(void *data, struct wl_pointer *p, uint32_t time,
                   uint32_t axis, wl_fixed_t value) {
  (void)data;
  (void)p;
  (void)time;
  (void)axis;
  (void)value;
}
static void p_frame(void *data, struct wl_pointer *p) {
  (void)data;
  (void)p;
}
static void p_axis_source(void *data, struct wl_pointer *p, uint32_t src) {
  (void)data;
  (void)p;
  (void)src;
}
static void p_axis_stop(void *data, struct wl_pointer *p, uint32_t time,
                        uint32_t axis) {
  (void)data;
  (void)p;
  (void)time;
  (void)axis;
}
static void p_axis_discrete(void *data, struct wl_pointer *p, uint32_t axis,
                            int32_t d) {
  (void)data;
  (void)p;
  (void)axis;
  (void)d;
}
static const struct wl_pointer_listener ptr_listener = {
    .enter = p_enter,
    .leave = p_leave,
    .motion = p_motion,
    .button = p_button,
    .axis = p_axis,
    .frame = p_frame,
    .axis_source = p_axis_source,
    .axis_stop = p_axis_stop,
    .axis_discrete = p_axis_discrete,
};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/pgshm-XXXXXX", rd);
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

/* want_motions/want_buttons < 0 mean "at least".  first_x/first_y < -1000
 * disables the coordinate check. */
static int run_client(const char *socket_name, const char *app_id, int cmd_fd,
                      int want_motions, int want_buttons, double first_x,
                      double first_y) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.seat_name == 0) {
    return 4;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  struct wl_seat *seat = wl_registry_bind(reg, g.seat_name, &wl_seat_interface, 5);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);
  wl_seat_add_listener(seat, &seat_listener, NULL);
  struct ptr_state pst;
  memset(&pst, 0, sizeof(pst));
  struct wl_pointer *ptr = wl_seat_get_pointer(seat);
  wl_pointer_add_listener(ptr, &ptr_listener, &pst);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, app_id);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0 || !xdg_configured) {
    return 5;
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  struct wl_buffer *buf = make_buffer(shm, 64, 64);
  if (buf == NULL) {
    return 6;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }

  char go = 0;
  if (read(cmd_fd, &go, 1) != 1 || go != 'G') {
    return 8;
  }
  for (int i = 0; i < 300; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 9;
    }
  }
  if (wl_display_get_error(dpy) != 0) {
    return 10;
  }
  int mok = want_motions < 0 ? pst.motions >= -want_motions
                             : pst.motions == want_motions;
  int bok = want_buttons < 0 ? pst.buttons >= -want_buttons
                             : pst.buttons == want_buttons;
  int cok = 1;
  if (first_x > -1000.0) {
    cok = pst.motions > 0 && pst.first_x == first_x && pst.first_y == first_y;
  }
  if (mok && bok && cok) {
    return 0;
  }
  return pst.motions * 100 + pst.buttons * 10 + (cok ? 0 : 1);
}

static void wait_exit(td_loop *loop, pid_t pid, int *status) {
  for (int i = 0; i < 3000; i++) {
    if (waitpid(pid, status, WNOHANG) == pid) {
      return;
    }
    CHECK(td_loop_run_once(loop, 10) >= 0);
  }
  kill(pid, SIGKILL);
  waitpid(pid, status, 0);
}

int main(void) {
  char run_dir[] = "/tmp/td-wlpgrab-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-pgrab"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int pa[2], pb[2];
  CHECK_EQ_INT(pipe(pa), 0);
  CHECK_EQ_INT(pipe(pb), 0);
  pid_t pid_a = fork();
  CHECK(pid_a >= 0);
  if (pid_a == 0) {
    close(pa[1]);
    close(pb[0]);
    close(pb[1]);
    _exit(run_client("wayland-td-pgrab", "td.ptr.a", pa[0], 2, 2, 8.0, 8.0));
  }
  pid_t pid_b = fork();
  CHECK(pid_b >= 0);
  if (pid_b == 0) {
    close(pb[1]);
    close(pa[0]);
    close(pa[1]);
    _exit(run_client("wayland-td-pgrab", "td.ptr.b", pb[0], -1, 0, -2000, -2000));
  }
  close(pa[0]);
  close(pb[0]);

  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_window_count(srv) >= 2) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(mapped && "two windows did not map");
  if (!mapped) {
    kill(pid_a, SIGKILL);
    kill(pid_b, SIGKILL);
    waitpid(pid_a, NULL, 0);
    waitpid(pid_b, NULL, 0);
    return 1;
  }

  td_wl_window_info wa, wb;
  memset(&wa, 0, sizeof(wa));
  memset(&wb, 0, sizeof(wb));
  struct wl_resource *surface_a = NULL;
  int have_a = 0, have_b = 0;
  for (uint64_t i = 0; i < td_wl_server_window_count(srv); i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) != TD_OK) {
      continue;
    }
    if (strcmp(wi.app_id, "td.ptr.a") == 0) {
      wa = wi;
      have_a = 1;
      CHECK_EQ_INT(td_wl_server_window_surface_resource(srv, i, &surface_a),
                   TD_OK);
    } else if (strcmp(wi.app_id, "td.ptr.b") == 0) {
      wb = wi;
      have_b = 1;
    }
  }
  CHECK(have_a && have_b && surface_a != NULL);

  uint64_t focus_before = td_wl_server_focus_change_count(srv);
  int32_t ax = wa.x, ay = wa.y;
  int32_t bx = wb.x, by = wb.y;
  int32_t a1x = ax + 8, a1y = ay + 8;
  int32_t a2x = ax + 20, a2y = ay + 20;
  int32_t bex = bx == 0 ? bx + 4 : bx + 48;
  int32_t bey = by == 0 ? by + 4 : by + 48;

  CHECK_EQ_INT(td_wl_server_pointer_grab(srv, surface_a, 5), TD_OK);
  CHECK(td_wl_server_pointer_grab_active(srv));
  CHECK_EQ_INT((long)td_wl_server_pointer_grab_serial(srv), 5);

  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 1, a1x, a1y), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 2, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 3, 0x110, 0), 1);
  CHECK_EQ_INT(td_wl_server_pointer_grab_motion_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_pointer_grab_button_count(srv), 2);
  /* Grab buttons must not raise or change keyboard focus. */
  CHECK_EQ_INT((long)td_wl_server_focus_change_count(srv), (long)focus_before);

  CHECK_EQ_INT(td_wl_server_pointer_ungrab(srv, 999), TD_ERR_INVALID);
  CHECK(td_wl_server_pointer_grab_active(srv));
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 4, a2x, a2y), 1);
  CHECK_EQ_INT(td_wl_server_pointer_grab_motion_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_pointer_ungrab(srv, 5), TD_OK);
  CHECK(!td_wl_server_pointer_grab_active(srv));
  CHECK_EQ_INT(td_wl_server_pointer_grab_end_count(srv), 1);

  /* After ungrab the pointer goes to the window under the cursor (B). */
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 5, bex, bey), 1);

  CHECK_EQ_INT(write(pa[1], "G", 1), 1);
  CHECK_EQ_INT(write(pb[1], "G", 1), 1);
  close(pa[1]);
  close(pb[1]);

  int st_a = 0, st_b = 0;
  wait_exit(loop, pid_a, &st_a);
  wait_exit(loop, pid_b, &st_b);
  CHECK(WIFEXITED(st_a));
  CHECK_EQ_INT(WEXITSTATUS(st_a), 0);
  CHECK(WIFEXITED(st_b));
  CHECK_EQ_INT(WEXITSTATUS(st_b), 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-pointer-grab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-pointer-grab: ok\n");
  return 0;
}