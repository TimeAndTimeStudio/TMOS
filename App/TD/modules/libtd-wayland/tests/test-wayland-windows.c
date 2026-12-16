/* test-wayland-windows.c — multi-window scene + focus routing.
 *
 * Two real libwayland-client children each map an xdg_toplevel with a shm
 * buffer.  The parent (compositor) then:
 *   - sees two mapped windows with a cascade position and stacking order,
 *   - keyboard focus starts on the top-most (last mapped) window,
 *   - moving the pointer over a window sends pointer enter/leave + motion,
 *   - a pointer press raises + focuses the window under the cursor
 *     (click-to-focus),
 *   - injected keys reach only the focused window's client.
 *
 * The clients are forked so each has its own connection/client object; they
 * block in wl_display_roundtrip() serviced by the parent's td_loop_run_once().
 */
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

#define TD_KEY_ONE 30

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t xdg_name, xdg_version;
  uint32_t seat_name, seat_version;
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

/* ---- keyboard ---- */
struct kb_state {
  int focused;
  int got_key;
};
static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)data;
  (void)kb;
  (void)format;
  (void)size;
  if (fd >= 0) {
    close(fd);
  }
}
static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface, struct wl_array *keys) {
  (void)kb;
  (void)serial;
  (void)surface;
  (void)keys;
  struct kb_state *st = data;
  st->focused = 1;
}
static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface) {
  (void)kb;
  (void)serial;
  (void)surface;
  struct kb_state *st = data;
  st->focused = 0;
}
static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)kb;
  (void)serial;
  (void)time;
  if (state == WL_KEYBOARD_KEY_STATE_PRESSED && key == TD_KEY_ONE) {
    struct kb_state *st = data;
    st->got_key = 1;
  }
}
static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t mods_depressed, uint32_t mods_latched,
                         uint32_t mods_locked, uint32_t group) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)mods_depressed;
  (void)mods_latched;
  (void)mods_locked;
  (void)group;
}
static void kb_repeat_info(void *data, struct wl_keyboard *kb, int32_t rate,
                           int32_t delay) {
  (void)data;
  (void)kb;
  (void)rate;
  (void)delay;
}
static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat_info,
};

/* ---- pointer ---- */
struct ptr_state {
  int entered;
  int pressed;
};
static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy) {
  (void)p;
  (void)serial;
  (void)surface;
  (void)sx;
  (void)sy;
  ((struct ptr_state *)data)->entered = 1;
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface) {
  (void)p;
  (void)serial;
  (void)surface;
  ((struct ptr_state *)data)->entered = 0;
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t sx, wl_fixed_t sy) {
  (void)data;
  (void)p;
  (void)time;
  (void)sx;
  (void)sy;
}
static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    ((struct ptr_state *)data)->pressed = 1;
  }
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

/* ---- seat ---- */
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
  snprintf(path, sizeof(path), "%s/winshm-XXXXXX", rd);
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

/* Runs in the forked child.  Maps one toplevel (app_id/width/height from the
 * args), then waits until a TD_KEY_ONE press arrives on the keyboard. */
static int run_client(const char *socket_name, const char *app_id, int w,
                      int h) {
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
      g.seat_name == 0) {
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
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);
  wl_seat_add_listener(seat, &seat_listener, NULL);

  struct kb_state kbst;
  memset(&kbst, 0, sizeof(kbst));
  struct ptr_state ptrst;
  memset(&ptrst, 0, sizeof(ptrst));
  struct wl_keyboard *kb = wl_seat_get_keyboard(seat);
  wl_keyboard_add_listener(kb, &kb_listener, &kbst);
  struct wl_pointer *ptr = wl_seat_get_pointer(seat);
  wl_pointer_add_listener(ptr, &ptr_listener, &ptrst);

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
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (!xst.configured) {
    return 6;
  }
  xdg_surface_ack_configure(xs, xst.serial);

  struct wl_buffer *buf = c_make_buffer(shm, w, h);
  if (buf == NULL) {
    return 7;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, w, h);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }

  /* Wait for the keyboard key the parent injects into the focused window. */
  for (int i = 0; i < 500 && !kbst.got_key; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 9;
    }
  }
  if (!kbst.got_key) {
    return 10;
  }
  return 0;
}

static int wait_child(pid_t pid, int *status, int *exited) {
  pid_t r = waitpid(pid, status, WNOHANG);
  if (r == pid) {
    *exited = 1;
    return 0;
  }
  *exited = 0;
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlwin-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-windows"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pa = fork();
  CHECK(pa >= 0);
  if (pa == 0) {
    _exit(run_client("wayland-td-windows", "td.win.a", 64, 64));
  }
  pid_t pb = fork();
  CHECK(pb >= 0);
  if (pb == 0) {
    _exit(run_client("wayland-td-windows", "td.win.b", 64, 64));
  }

  /* Wait until both toplevels are mapped. */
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
    kill(pa, SIGKILL);
    kill(pb, SIGKILL);
    waitpid(pa, NULL, 0);
    waitpid(pb, NULL, 0);
    return 1;
  }

  /* Two mapped windows, cascaded, with the last mapped on top + focused. */
  CHECK_EQ_INT(td_wl_server_window_count(srv), 2);
  td_wl_window_info w0, w1;
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &w0), TD_OK);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  CHECK_EQ_INT(w0.width, 64);
  CHECK_EQ_INT(w0.height, 64);
  CHECK_EQ_INT(w1.width, 64);
  CHECK_EQ_INT(w1.height, 64);
  /* Cascade: the two windows are offset by one 32px step. */
  CHECK_EQ_INT(w1.x - w0.x, 32);
  CHECK_EQ_INT(w1.y - w0.y, 32);
  CHECK((strcmp(w0.app_id, "td.win.a") == 0 &&
         strcmp(w1.app_id, "td.win.b") == 0) ||
        (strcmp(w0.app_id, "td.win.b") == 0 &&
         strcmp(w1.app_id, "td.win.a") == 0));
  CHECK(!w0.focused);
  CHECK(w1.focused);

  /* A point covered only by the given window (they differ by 32px). */
  int32_t top_only_x = w1.x == 0 ? 5 : 90;
  int32_t top_only_y = w1.y == 0 ? 5 : 90;
  int32_t low_only_x = w0.x == 0 ? 5 : 90;
  int32_t low_only_y = w0.y == 0 ? 5 : 90;

  /* The overlapping point (40,40) resolves to the top window. */
  td_wl_window_info hit;
  CHECK_EQ_INT(td_wl_server_window_at(srv, 40, 40, &hit), TD_OK);
  CHECK(strcmp(hit.app_id, w1.app_id) == 0);
  CHECK_EQ_INT(td_wl_server_window_at(srv, low_only_x, low_only_y, &hit),
               TD_OK);
  CHECK(strcmp(hit.app_id, w0.app_id) == 0);

  /* Key goes to the focused (top) client only. */
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 1, TD_KEY_ONE,
                                     WL_KEYBOARD_KEY_STATE_PRESSED),
               1);

  /* Pointer motion inside the top window: enter it, no leave yet. */
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 2, top_only_x,
                                                top_only_y),
               1);
  CHECK_EQ_INT(td_wl_server_pointer_enter_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_pointer_leave_count(srv), 0);

  /* Motion to the lower window: leave top, enter lower; focus stays on top. */
  CHECK_EQ_INT(td_wl_server_seat_pointer_motion(srv, 3, low_only_x,
                                                low_only_y),
               1);
  CHECK_EQ_INT(td_wl_server_pointer_enter_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_pointer_leave_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_focus_change_count(srv), 2); /* A then B */
  char clicked_app[64];
  snprintf(clicked_app, sizeof(clicked_app), "%s", w0.app_id);

  /* Click on the lower window: raises + focuses it (click-to-focus). */
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(
                   srv, 4, 0x110, WL_POINTER_BUTTON_STATE_PRESSED),
               1);
  CHECK_EQ_INT(td_wl_server_focus_change_count(srv), 3);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &w0), TD_OK);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  /* The clicked (formerly lower) window is now on top and focused. */
  CHECK(strcmp(w1.app_id, clicked_app) == 0);
  CHECK(w1.focused);
  CHECK(!w0.focused);
  CHECK_EQ_INT(td_wl_server_window_at(srv, 40, 40, &hit), TD_OK);
  CHECK(strcmp(hit.app_id, w1.app_id) == 0);

  /* --- interactive WM hooks: move, configure-resize, raise/focus --- */
  int32_t o0x = w0.x;
  int32_t o0y = w0.y;
  char other_app[64];
  snprintf(other_app, sizeof(other_app), "%s",
           strcmp(w0.app_id, clicked_app) == 0 ? w1.app_id : w0.app_id);
  CHECK_EQ_INT(td_wl_server_window_move(srv, 1, 300, 200), TD_OK);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  CHECK_EQ_INT(w1.x, 300);
  CHECK_EQ_INT(w1.y, 200);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &w0), TD_OK);
  CHECK_EQ_INT(w0.x, o0x); /* the other window did not move */
  CHECK_EQ_INT(w0.y, o0y);
  CHECK(td_wl_server_window_move(srv, 7, 0, 0) != TD_OK);

  /* Resize goes through xdg configure; the client ignores the size, so the
   * committed buffer stays 64x64 while the request is recorded. */
  CHECK_EQ_INT((int)td_wl_server_window_configure_count(srv), 0);
  CHECK(td_wl_server_last_window_configure(srv, NULL, NULL, NULL) != TD_OK);
  CHECK_EQ_INT(td_wl_server_window_request_size(srv, 1, 320, 200), TD_OK);
  CHECK_EQ_INT((int)td_wl_server_window_configure_count(srv), 1);
  int32_t cw = 0, ch = 0;
  uint32_t cserial = 0;
  CHECK_EQ_INT(td_wl_server_last_window_configure(srv, &cw, &ch, &cserial),
               TD_OK);
  CHECK_EQ_INT(cw, 320);
  CHECK_EQ_INT(ch, 200);
  CHECK(cserial != 0);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  CHECK_EQ_INT(w1.width, 64);
  CHECK(td_wl_server_window_request_size(srv, 1, 0, 200) != TD_OK);
  CHECK(td_wl_server_window_request_size(srv, 9, 320, 200) != TD_OK);
  CHECK_EQ_INT((int)td_wl_server_window_configure_count(srv), 1);

  /* Raise the other window: it becomes top + focused, then raise the clicked
   * window back so the key check below still targets the same client. */
  uint64_t focus0 = td_wl_server_focus_change_count(srv);
  CHECK_EQ_INT(td_wl_server_window_raise(srv, 0), TD_OK);
  CHECK_EQ_INT(td_wl_server_focus_change_count(srv), focus0 + 1);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  CHECK(strcmp(w1.app_id, other_app) == 0);
  CHECK(w1.focused);
  /* The raised window is now index 1, so restoring means raising index 0. */
  CHECK_EQ_INT(td_wl_server_window_raise(srv, 0), TD_OK);
  CHECK_EQ_INT(td_wl_server_focus_change_count(srv), focus0 + 2);
  CHECK_EQ_INT(td_wl_server_window_info(srv, 1, &w1), TD_OK);
  CHECK(strcmp(w1.app_id, clicked_app) == 0);
  CHECK(w1.focused);
  CHECK_EQ_INT(td_wl_server_window_raise(srv, 9), TD_ERR_NOTFOUND);

  /* Key now goes to the raised window only. */
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 5, TD_KEY_ONE,
                                     WL_KEYBOARD_KEY_STATE_PRESSED),
               1);

  /* Service until both children exit (they got their key). */
  int exited_a = 0, exited_b = 0, status_a = 0, status_b = 0;
  for (int i = 0; i < 1000 && !(exited_a && exited_b); i++) {
    if (!exited_a) {
      wait_child(pa, &status_a, &exited_a);
    }
    if (!exited_b) {
      wait_child(pb, &status_b, &exited_b);
    }
    if (!(exited_a && exited_b)) {
      CHECK(td_loop_run_once(loop, 50) >= 0);
    }
  }
  if (!exited_a) {
    kill(pa, SIGKILL);
    waitpid(pa, &status_a, 0);
  }
  if (!exited_b) {
    kill(pb, SIGKILL);
    waitpid(pb, &status_b, 0);
  }
  CHECK(exited_a && exited_b);
  CHECK(WIFEXITED(status_a));
  CHECK(WIFEXITED(status_b));
  CHECK_EQ_INT(WEXITSTATUS(status_a), 0);
  CHECK_EQ_INT(WEXITSTATUS(status_b), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-windows: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-windows: ok\n");
  return 0;
}