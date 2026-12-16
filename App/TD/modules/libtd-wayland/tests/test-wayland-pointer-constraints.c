/* test-wayland-pointer-constraints.c — pointer-constraints + relative-pointer.
 *
 * A real libwayland-client child maps an shm toplevel, gets its wl_pointer, and
 * creates a relative pointer + optionally a lock/confine.  Because the
 * interesting behaviour (suppress motion while locked, clamp while confined,
 * always emit relative deltas) is driven from the compositor side, the parent
 * and child run a tiny command/response protocol over pipes:
 *
 *   parent -> child: 'l' lock, 'c' confine, 'u' release, 's' sync, 'r' report,
 *                    'q' quit
 *   child -> parent: 'R' ready, 'A'/'F' constraint activated or not, 'S'/'U'/'Q'
 *                    acks, or a struct report
 *
 * The parent injects pointer motion with td_wl_server_seat_pointer_motion() and
 * asserts both its own counters and the client-side observations the child
 * reports back.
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

#include "pointer-constraints-unstable-v1-client-protocol.h"
#include "relative-pointer-unstable-v1-client-protocol.h"
#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"
#include "xdg-shell-client-protocol.h"

#define CMD_LOCK 'l'
#define CMD_CONFINE 'c'
#define CMD_RELEASE 'u'
#define CMD_SYNC 's'
#define CMD_REPORT 'r'
#define CMD_QUIT 'q'

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t xdg_name, xdg_version;
  uint32_t seat_name, seat_version;
  uint32_t pc_name, pc_version;
  uint32_t rp_name, rp_version;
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
  } else if (strcmp(interface, "zwp_pointer_constraints_v1") == 0) {
    g->pc_name = name;
    g->pc_version = version;
  } else if (strcmp(interface, "zwp_relative_pointer_manager_v1") == 0) {
    g->rp_name = name;
    g->rp_version = version;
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

struct report {
  uint32_t motion;
  uint32_t relative;
  uint32_t locked;
  uint32_t unlocked;
  uint32_t confined;
  uint32_t unconfined;
  int32_t last_mx;
  int32_t last_my;
  int32_t last_dx;
  int32_t last_dy;
};

struct ev_state {
  struct report r;
};

/* ---- pointer ---- */
static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s, wl_fixed_t sx, wl_fixed_t sy) {
  (void)data;
  (void)p;
  (void)serial;
  (void)s;
  (void)sx;
  (void)sy;
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s) {
  (void)data;
  (void)p;
  (void)serial;
  (void)s;
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t sx, wl_fixed_t sy) {
  (void)p;
  (void)time;
  struct ev_state *st = data;
  st->r.motion++;
  st->r.last_mx = sx;
  st->r.last_my = sy;
}
static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)data;
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  (void)state;
}
static void ptr_axis(void *data, struct wl_pointer *p, uint32_t time,
                     uint32_t axis, wl_fixed_t value) {
  (void)data;
  (void)p;
  (void)time;
  (void)axis;
  (void)value;
}
static void ptr_frame(void *data, struct wl_pointer *p) {
  (void)data;
  (void)p;
}
static void ptr_axis_source(void *data, struct wl_pointer *p, uint32_t src) {
  (void)data;
  (void)p;
  (void)src;
}
static void ptr_axis_stop(void *data, struct wl_pointer *p, uint32_t time,
                          uint32_t axis) {
  (void)data;
  (void)p;
  (void)time;
  (void)axis;
}
static void ptr_axis_discrete(void *data, struct wl_pointer *p, uint32_t axis,
                              int32_t discrete) {
  (void)data;
  (void)p;
  (void)axis;
  (void)discrete;
}
static const struct wl_pointer_listener ptr_listener = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
    .frame = ptr_frame,
    .axis_source = ptr_axis_source,
    .axis_stop = ptr_axis_stop,
    .axis_discrete = ptr_axis_discrete,
};

/* ---- relative pointer ---- */
static void rel_motion(void *data, struct zwp_relative_pointer_v1 *rp,
                       uint32_t utime_hi, uint32_t utime_lo, wl_fixed_t dx,
                       wl_fixed_t dy, wl_fixed_t dxu, wl_fixed_t dyu) {
  (void)rp;
  (void)utime_hi;
  (void)utime_lo;
  (void)dxu;
  (void)dyu;
  struct ev_state *st = data;
  st->r.relative++;
  st->r.last_dx = dx;
  st->r.last_dy = dy;
}
static const struct zwp_relative_pointer_v1_listener rel_listener = {
    .relative_motion = rel_motion,
};

/* ---- locked / confined ---- */
static void locked_locked(void *data, struct zwp_locked_pointer_v1 *lp) {
  (void)lp;
  ((struct ev_state *)data)->r.locked++;
}
static void locked_unlocked(void *data, struct zwp_locked_pointer_v1 *lp) {
  (void)lp;
  ((struct ev_state *)data)->r.unlocked++;
}
static const struct zwp_locked_pointer_v1_listener locked_listener = {
    .locked = locked_locked,
    .unlocked = locked_unlocked,
};
static void confined_confined(void *data, struct zwp_confined_pointer_v1 *cp) {
  (void)cp;
  ((struct ev_state *)data)->r.confined++;
}
static void confined_unconfined(void *data, struct zwp_confined_pointer_v1 *cp) {
  (void)cp;
  ((struct ev_state *)data)->r.unconfined++;
}
static const struct zwp_confined_pointer_v1_listener confined_listener = {
    .confined = confined_confined,
    .unconfined = confined_unconfined,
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

static struct wl_buffer *c_make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/pcshm-XXXXXX", rd);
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

static int read_byte(int fd) {
  char c;
  ssize_t n;
  do {
    n = read(fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  if (n != 1) {
    return -1;
  }
  return (unsigned char)c;
}

static int write_byte(int fd, char c) {
  ssize_t n;
  do {
    n = write(fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  return n == 1 ? 0 : -1;
}

static int run_client(const char *socket_name, int cmd_fd, int resp_fd) {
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
      g.seat_name == 0 || g.pc_name == 0 || g.rp_name == 0) {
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
  struct zwp_pointer_constraints_v1 *pc = wl_registry_bind(
      reg, g.pc_name, &zwp_pointer_constraints_v1_interface, 1);
  struct zwp_relative_pointer_manager_v1 *rpm = wl_registry_bind(
      reg, g.rp_name, &zwp_relative_pointer_manager_v1_interface, 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  struct ev_state st;
  memset(&st, 0, sizeof(st));
  struct wl_pointer *pointer = wl_seat_get_pointer(seat);
  wl_pointer_add_listener(pointer, &ptr_listener, &st);
  struct zwp_relative_pointer_v1 *rel =
      zwp_relative_pointer_manager_v1_get_relative_pointer(rpm, pointer);
  zwp_relative_pointer_v1_add_listener(rel, &rel_listener, &st);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  struct xdg_state xst;
  memset(&xst, 0, sizeof(xst));
  xdg_surface_add_listener(xs, &xdg_surf_listener, &xst);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.pc");
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0 || !xst.configured) {
    return 5;
  }
  xdg_surface_ack_configure(xs, xst.serial);
  struct wl_buffer *buf = c_make_buffer(shm, 64, 64);
  if (buf == NULL) {
    return 6;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }

  struct zwp_locked_pointer_v1 *lock = NULL;
  struct zwp_confined_pointer_v1 *confine = NULL;

  if (write_byte(resp_fd, 'R') != 0) {
    return 8;
  }

  for (;;) {
    int c = read_byte(cmd_fd);
    if (c < 0) {
      return 9;
    }
    if (c == CMD_LOCK) {
      lock = zwp_pointer_constraints_v1_lock_pointer(
          pc, surface, pointer, NULL,
          ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
      zwp_locked_pointer_v1_add_listener(lock, &locked_listener, &st);
      for (int i = 0; i < 200 && st.r.locked == 0; i++) {
        if (wl_display_roundtrip(dpy) < 0) {
          return 10;
        }
      }
      if (write_byte(resp_fd, st.r.locked > 0 ? 'A' : 'F') != 0) {
        return 11;
      }
    } else if (c == CMD_CONFINE) {
      confine = zwp_pointer_constraints_v1_confine_pointer(
          pc, surface, pointer, NULL,
          ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
      zwp_confined_pointer_v1_add_listener(confine, &confined_listener, &st);
      for (int i = 0; i < 200 && st.r.confined == 0; i++) {
        if (wl_display_roundtrip(dpy) < 0) {
          return 12;
        }
      }
      if (write_byte(resp_fd, st.r.confined > 0 ? 'A' : 'F') != 0) {
        return 13;
      }
    } else if (c == CMD_RELEASE) {
      if (lock != NULL) {
        zwp_locked_pointer_v1_destroy(lock);
        lock = NULL;
      }
      if (confine != NULL) {
        zwp_confined_pointer_v1_destroy(confine);
        confine = NULL;
      }
      if (wl_display_roundtrip(dpy) < 0) {
        return 14;
      }
      if (write_byte(resp_fd, 'U') != 0) {
        return 15;
      }
    } else if (c == CMD_SYNC) {
      if (wl_display_roundtrip(dpy) < 0) {
        return 16;
      }
      if (write_byte(resp_fd, 'S') != 0) {
        return 17;
      }
    } else if (c == CMD_REPORT) {
      ssize_t n = write(resp_fd, &st.r, sizeof(st.r));
      if (n != (ssize_t)sizeof(st.r)) {
        return 18;
      }
    } else if (c == CMD_QUIT) {
      if (write_byte(resp_fd, 'Q') != 0) {
        return 19;
      }
      break;
    } else {
      return 20;
    }
  }

  zwp_relative_pointer_v1_destroy(rel);
  zwp_relative_pointer_manager_v1_destroy(rpm);
  zwp_pointer_constraints_v1_destroy(pc);
  wl_seat_destroy(seat);
  wl_display_disconnect(dpy);
  return 0;
}

/* -------- parent-side helpers (service the server loop while waiting) ------ */

struct pctx {
  td_loop *loop;
  int cmd_fd;
  int resp_fd;
  pid_t pid;
};

static int p_send(struct pctx *c, char cmd) {
  return write_byte(c->cmd_fd, cmd);
}

/* Pump the server loop until one byte is available on resp_fd. */
static int p_wait(struct pctx *c, char *out) {
  for (int i = 0; i < 5000; i++) {
    char b;
    ssize_t n = read(c->resp_fd, &b, 1);
    if (n == 1) {
      *out = b;
      return 0;
    }
    if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      return -1;
    }
    if (td_loop_run_once(c->loop, 20) < 0) {
      return -1;
    }
  }
  return -1;
}

static int p_wait_ack(struct pctx *c, char expect) {
  char b = 0;
  if (p_wait(c, &b) != 0) {
    return -1;
  }
  return b == expect ? 0 : -1;
}

static int p_report(struct pctx *c, struct report *out) {
  size_t got = 0;
  while (got < sizeof(*out)) {
    ssize_t n = read(c->resp_fd, (char *)out + got, sizeof(*out) - got);
    if (n > 0) {
      got += (size_t)n;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
      if (td_loop_run_once(c->loop, 20) < 0) {
        return -1;
      }
      continue;
    }
    return -1;
  }
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlpc-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_pointer_constraints(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_pointer_constraints(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_pointer_constraints(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_install_relative_pointer(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_relative_pointer(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_relative_pointer(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-pc"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  CHECK_EQ_INT(td_wl_server_last_relative_motion(srv, NULL, NULL),
               TD_ERR_INVALID);
  int32_t ddx, ddy;
  CHECK_EQ_INT(td_wl_server_last_relative_motion(srv, &ddx, &ddy),
               TD_ERR_NOTFOUND);

  int cmd[2];
  int resp[2];
  CHECK_EQ_INT(pipe(cmd), 0);
  CHECK_EQ_INT(pipe(resp), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(cmd[1]);
    close(resp[0]);
    _exit(run_client("wayland-td-pc", cmd[0], resp[1]));
  }
  close(cmd[0]);
  close(resp[1]);
  CHECK_EQ_INT(fcntl(resp[0], F_SETFL, O_NONBLOCK), 0);

  struct pctx ctx = {.loop = loop, .cmd_fd = cmd[1], .resp_fd = resp[0],
                     .pid = pid};

  /* Child is ready once it has mapped its window. */
  char ready = 0;
  CHECK_EQ_INT(p_wait(&ctx, &ready), 0);
  CHECK_EQ_INT(ready, 'R');

  /* The window should be mapped now. */
  CHECK_EQ_INT(td_wl_server_window_count(srv), 1);
  td_wl_window_info wi;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &wi), TD_OK);
  CHECK_EQ_INT(wi.width, 64);
  CHECK_EQ_INT(wi.height, 64);
  int32_t wx = wi.x;
  int32_t wy = wi.y;

  /* 1) Baseline: no constraint.  Pointer enters the window and gets motion. */
  CHECK(td_wl_server_seat_pointer_motion(srv, 1, wx + 10, wy + 10) >= 1);
  CHECK_EQ_INT(p_send(&ctx, CMD_SYNC), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'S'), 0);
  CHECK_EQ_INT(p_send(&ctx, CMD_REPORT), 0);
  struct report r1;
  CHECK_EQ_INT(p_report(&ctx, &r1), 0);
  CHECK(r1.motion >= 1);
  CHECK(r1.relative >= 1);
  uint32_t motion_base = r1.motion;
  CHECK(td_wl_server_relative_motion_count(srv) >= 1);

  /* 2) Lock: the client gets `locked`, then motion is suppressed while the
   *    relative pointer still sees the delta. */
  CHECK_EQ_INT(p_send(&ctx, CMD_LOCK), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'A'), 0);
  CHECK_EQ_INT(td_wl_server_pointer_lock_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_pointer_lock_active_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_locked_pointer_event_count(srv), 1);

  uint64_t rel_before = td_wl_server_relative_motion_count(srv);
  int sent = td_wl_server_seat_pointer_motion(srv, 2, wx + 30, wy + 25);
  CHECK(sent >= 1); /* the pointer is still over the window (frame only) */
  CHECK_EQ_INT(p_send(&ctx, CMD_SYNC), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'S'), 0);
  CHECK_EQ_INT(p_send(&ctx, CMD_REPORT), 0);
  struct report r2;
  CHECK_EQ_INT(p_report(&ctx, &r2), 0);
  CHECK_EQ_INT(r2.motion, motion_base);       /* no new wl_pointer.motion */
  CHECK(r2.relative > r1.relative);           /* but relative motion arrived */
  CHECK_EQ_INT(td_wl_server_relative_motion_count(srv), rel_before + 1);
  /* dx = (wx+30) - (wx+10) = 20 -> fixed 20*256 */
  int32_t dx_last, dy_last;
  CHECK_EQ_INT(td_wl_server_last_relative_motion(srv, &dx_last, &dy_last),
               TD_OK);
  CHECK_EQ_INT(dx_last, 20 * 256);
  CHECK_EQ_INT(dy_last, 15 * 256);

  /* 3) Release the lock: motion flows again. */
  CHECK_EQ_INT(p_send(&ctx, CMD_RELEASE), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'U'), 0);
  CHECK_EQ_INT(td_wl_server_pointer_lock_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_pointer_lock_active_count(srv), 0);

  CHECK(td_wl_server_seat_pointer_motion(srv, 3, wx + 40, wy + 40) >= 1);
  CHECK_EQ_INT(p_send(&ctx, CMD_SYNC), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'S'), 0);
  CHECK_EQ_INT(p_send(&ctx, CMD_REPORT), 0);
  struct report r3;
  CHECK_EQ_INT(p_report(&ctx, &r3), 0);
  CHECK(r3.motion > motion_base);

  /* 4) Confine: the pointer sticks to the surface and is clamped to its edge
   *    even when the raw position leaves the window. */
  CHECK_EQ_INT(p_send(&ctx, CMD_CONFINE), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'A'), 0);
  CHECK_EQ_INT(td_wl_server_pointer_confine_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_pointer_confine_active_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_confined_pointer_event_count(srv), 1);

  CHECK(td_wl_server_seat_pointer_motion(srv, 4, wx + 200, wy + 200) >= 1);
  CHECK_EQ_INT(p_send(&ctx, CMD_SYNC), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'S'), 0);
  CHECK_EQ_INT(p_send(&ctx, CMD_REPORT), 0);
  struct report r4;
  CHECK_EQ_INT(p_report(&ctx, &r4), 0);
  CHECK_EQ_INT(r4.last_mx, 64 * 256); /* clamped to the 64px surface width */
  CHECK_EQ_INT(r4.last_my, 64 * 256);

  /* 5) Release the confine. */
  CHECK_EQ_INT(p_send(&ctx, CMD_RELEASE), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'U'), 0);
  CHECK_EQ_INT(td_wl_server_pointer_confine_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_pointer_confine_active_count(srv), 0);

  /* 6) Quit; the child tears down cleanly. */
  CHECK_EQ_INT(p_send(&ctx, CMD_QUIT), 0);
  CHECK_EQ_INT(p_wait_ack(&ctx, 'Q'), 0);
  close(cmd[1]);
  close(resp[0]);

  int status = 0;
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_pointer_lock_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_pointer_confine_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_relative_pointer_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-pointer-constraints: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-pointer-constraints: ok\n");
  return 0;
}
