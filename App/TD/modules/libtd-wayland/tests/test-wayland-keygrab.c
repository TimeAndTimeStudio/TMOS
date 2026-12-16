/* test-wayland-keygrab.c — keyboard grab routed through the real seat.
 *
 * Two real clients map windows: "td.grab.owner" first (bottom) and
 * "td.grab.focus" second (top, keyboard-focused).  The parent grabs the
 * keyboard for the owner's surface and injects keys:
 *
 *   grab(serial 7) -> key -> owner
 *   ungrab(stale serial) -> rejected, grab stays active -> key -> owner
 *   ungrab(7) -> key -> focused window (focus client)
 *
 * A second phase grabs a lone client's surface and kills the client; destroying
 * the wl_surface must clear the grab.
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

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, xdg_name, seat_name;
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

struct kb_state {
  int keys;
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
  (void)data;
  (void)kb;
  (void)serial;
  (void)surface;
  (void)keys;
}
static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)surface;
}
static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)kb;
  (void)serial;
  (void)time;
  (void)key;
  if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
    ((struct kb_state *)data)->keys++;
  }
}
static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t dep, uint32_t lat, uint32_t lock,
                         uint32_t group) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)dep;
  (void)lat;
  (void)lock;
  (void)group;
}
static void kb_repeat(void *data, struct wl_keyboard *kb, int32_t rate,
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
    .repeat_info = kb_repeat,
};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/gshm-XXXXXX", rd);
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

/* Maps one toplevel, counts pressed keys for `rounds` roundtrips, then exits
 * with `code` unless the count differs from `want` (exit 20+want). */
static int run_client(const char *socket_name, const char *app_id, int rounds,
                      int want, int cmd_fd) {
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
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  struct wl_seat *seat = wl_registry_bind(reg, g.seat_name, &wl_seat_interface, 3);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);
  wl_seat_add_listener(seat, &seat_listener, NULL);
  struct kb_state kst;
  memset(&kst, 0, sizeof(kst));
  struct wl_keyboard *kb = wl_seat_get_keyboard(seat);
  wl_keyboard_add_listener(kb, &kb_listener, &kst);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, app_id);
  xdg_toplevel_set_title(top, app_id);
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
    return 10;
  }
  for (int i = 0; i < rounds; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 8;
    }
  }
  if (wl_display_get_error(dpy) != 0) {
    return 9;
  }
  return kst.keys == want ? 0 : 40 + kst.keys; /* 40+N = actual key count */
}

static void wait_exit(td_loop *loop, pid_t pid, int *status) {
  for (int i = 0; i < 4000; i++) {
    if (waitpid(pid, status, WNOHANG) == pid) {
      return;
    }
    CHECK(td_loop_run_once(loop, 10) >= 0);
  }
  kill(pid, SIGKILL);
  waitpid(pid, status, 0);
}

int main(void) {
  char run_dir[] = "/tmp/td-wlgrab-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-grab"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int po[2], pf[2];
  CHECK_EQ_INT(pipe(po), 0);
  CHECK_EQ_INT(pipe(pf), 0);
  pid_t powner = fork();
  CHECK(powner >= 0);
  if (powner == 0) {
    close(po[1]);
    close(pf[0]);
    close(pf[1]);
    _exit(run_client("wayland-td-grab", "td.grab.owner", 300, 2, po[0]));
  }
  pid_t pfocus = fork();
  CHECK(pfocus >= 0);
  if (pfocus == 0) {
    close(pf[1]);
    close(po[0]);
    close(po[1]);
    _exit(run_client("wayland-td-grab", "td.grab.focus", 300, 1, pf[0]));
  }
  close(po[0]);
  close(pf[0]);

  int mapped = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_window_count(srv) >= 2) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(mapped && "two windows did not map");
  if (!mapped) {
    kill(powner, SIGKILL);
    kill(pfocus, SIGKILL);
    waitpid(powner, NULL, 0);
    waitpid(pfocus, NULL, 0);
    return 1;
  }

  uint64_t n = td_wl_server_window_count(srv);
  int64_t owner_idx = -1;
  for (uint64_t i = 0; i < n; i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) == TD_OK &&
        strcmp(wi.app_id, "td.grab.owner") == 0) {
      owner_idx = (int64_t)i;
      break;
    }
  }
  CHECK(owner_idx >= 0);
  /* Capture the owner surface before any click: click-to-focus raises the
   * clicked window, which reorders the list and would invalidate the index. */
  struct wl_resource *owner_surface = NULL;
  CHECK_EQ_INT(td_wl_server_window_surface_resource(srv, (uint64_t)owner_idx,
                                                    &owner_surface),
               TD_OK);
  CHECK(owner_surface != NULL);

  /* Map order between the two forks is not deterministic, so make the focus
   * window keyboard-focused explicitly with a click in its exclusive area. */
  td_wl_window_info fi;
  memset(&fi, 0, sizeof(fi));
  int have_focus = 0;
  for (uint64_t i = 0; i < n; i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) == TD_OK &&
        strcmp(wi.app_id, "td.grab.focus") == 0) {
      fi = wi;
      have_focus = 1;
      break;
    }
  }
  CHECK(have_focus);
  int32_t px = fi.x == 0 ? fi.x + 4 : fi.x + 48;
  int32_t py = fi.y == 0 ? fi.y + 4 : fi.y + 48;
  (void)td_wl_server_seat_pointer_motion(srv, 90, px, py);
  (void)td_wl_server_seat_pointer_button(srv, 91, 0x110, 1);
  (void)td_wl_server_seat_pointer_button(srv, 92, 0x110, 0);
  int focus_found = 0;
  for (uint64_t i = 0; i < td_wl_server_window_count(srv); i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) == TD_OK &&
        strcmp(wi.app_id, "td.grab.focus") == 0 && wi.focused) {
      focus_found = 1;
      break;
    }
  }
  CHECK(focus_found);

  CHECK_EQ_INT(td_wl_server_keyboard_grab(srv, owner_surface, 7), TD_OK);
  CHECK(td_wl_server_keyboard_grab_active(srv));
  CHECK_EQ_INT((long)td_wl_server_keyboard_grab_serial(srv), 7);

  CHECK_EQ_INT(td_wl_server_seat_key(srv, 1, 30, 1), 1); /* -> owner */
  CHECK_EQ_INT(td_wl_server_keyboard_ungrab(srv, 999), TD_ERR_INVALID);
  CHECK(td_wl_server_keyboard_grab_active(srv));
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 2, 31, 1), 1); /* -> owner */
  CHECK_EQ_INT(td_wl_server_keyboard_ungrab(srv, 7), TD_OK);
  CHECK(!td_wl_server_keyboard_grab_active(srv));
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 3, 32, 1), 1); /* -> focus */
  CHECK_EQ_INT(td_wl_server_keyboard_grab_key_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_keyboard_grab_end_count(srv), 1);

  int st_o = 0, st_f = 0;
  CHECK_EQ_INT(write(po[1], "G", 1), 1);
  CHECK_EQ_INT(write(pf[1], "G", 1), 1);
  close(po[1]);
  close(pf[1]);
  wait_exit(loop, powner, &st_o);
  wait_exit(loop, pfocus, &st_f);
  CHECK(WIFEXITED(st_o));
  CHECK_EQ_INT(WEXITSTATUS(st_o), 0);
  CHECK(WIFEXITED(st_f));
  CHECK_EQ_INT(WEXITSTATUS(st_f), 0);

  /* Phase 2: destroying the grabbed surface clears the grab. */
  int ps3[2];
  CHECK_EQ_INT(pipe(ps3), 0);
  pid_t psolo = fork();
  CHECK(psolo >= 0);
  if (psolo == 0) {
    close(ps3[1]);
    _exit(run_client("wayland-td-grab", "td.grab.solo", 800, 0, ps3[0]));
  }
  close(ps3[0]);
  int solo_mapped = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_window_count(srv) >= 1) {
      solo_mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(solo_mapped);
  struct wl_resource *solo_surface = NULL;
  CHECK_EQ_INT(td_wl_server_window_surface_resource(srv, 0, &solo_surface),
               TD_OK);
  CHECK_EQ_INT(td_wl_server_keyboard_grab(srv, solo_surface, 42), TD_OK);
  CHECK(td_wl_server_keyboard_grab_active(srv));
  CHECK_EQ_INT(write(ps3[1], "G", 1), 1);
  close(ps3[1]);
  kill(psolo, SIGKILL);
  waitpid(psolo, NULL, 0);
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_window_count(srv) == 0) {
      break;
    }
  }
  CHECK(!td_wl_server_keyboard_grab_active(srv));

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-keygrab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-keygrab: ok\n");
  return 0;
}