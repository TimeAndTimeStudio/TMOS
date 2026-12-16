/* test-wayland-input.c — real libwayland-client exercises wl_seat + wl_output:
 * bind both, obtain a keyboard (receive its XKB_V1 keymap) and a pointer, read
 * the output's current mode, then receive an injected key press and pointer
 * motion.
 *
 * The server runs in the parent; the client is a forked child so its blocking
 * wl_display_roundtrip() is serviced by the parent's td_loop_run_once().  The
 * parent injects input via td_wl_server_seat_key() /
 * td_wl_server_seat_pointer_motion() once the client's devices exist.
 */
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

#define TD_KEY_A 30
#define TD_INJECT_TIME 1000u

struct state {
  /* registry */
  uint32_t seat_name;
  uint32_t seat_version;
  uint32_t output_name;
  uint32_t output_version;
  /* seat */
  uint32_t caps;
  int caps_seen;
  /* keyboard */
  int keymap_seen;
  uint32_t keymap_format;
  uint32_t keymap_bytes;
  int repeat_seen;
  int key_seen;
  uint32_t key_code;
  uint32_t key_state;
  /* pointer */
  int motion_seen;
  /* output */
  int mode_seen;
  int32_t mode_w;
  int32_t mode_h;
  uint32_t mode_flags;
};

/* ---- registry ---- */
static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct state *st = data;
  if (strcmp(interface, "wl_seat") == 0) {
    st->seat_name = name;
    st->seat_version = version;
  } else if (strcmp(interface, "wl_output") == 0) {
    st->output_name = name;
    st->output_version = version;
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

/* ---- seat ---- */
static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  (void)seat;
  struct state *st = data;
  st->caps = caps;
  st->caps_seen = 1;
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data;
  (void)seat;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name,
};

/* ---- keyboard ---- */
static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)kb;
  struct state *st = data;
  st->keymap_seen = 1;
  st->keymap_format = format;
  char buf[512];
  uint32_t want = size < sizeof(buf) ? size : (uint32_t)sizeof(buf);
  ssize_t n = read(fd, buf, want);
  if (n > 0) {
    st->keymap_bytes = (uint32_t)n;
  }
  close(fd);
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
  struct state *st = data;
  st->key_seen = 1;
  st->key_code = key;
  st->key_state = state;
}
static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t depressed, uint32_t latched,
                         uint32_t locked, uint32_t group) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)depressed;
  (void)latched;
  (void)locked;
  (void)group;
}
static void kb_repeat(void *data, struct wl_keyboard *kb, int32_t rate,
                      int32_t delay) {
  (void)kb;
  (void)rate;
  (void)delay;
  struct state *st = data;
  st->repeat_seen = 1;
}
static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat,
};

/* ---- pointer ---- */
static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t sx,
                      wl_fixed_t sy) {
  (void)data;
  (void)p;
  (void)serial;
  (void)surface;
  (void)sx;
  (void)sy;
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface) {
  (void)data;
  (void)p;
  (void)serial;
  (void)surface;
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t sx, wl_fixed_t sy) {
  (void)p;
  (void)time;
  (void)sx;
  (void)sy;
  struct state *st = data;
  st->motion_seen = 1;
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
static const struct wl_pointer_listener ptr_listener = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
    .frame = ptr_frame,
};

/* ---- output ---- */
static void out_geometry(void *data, struct wl_output *o, int32_t x, int32_t y,
                         int32_t pw, int32_t ph, int32_t subpixel,
                         const char *make, const char *model,
                         int32_t transform) {
  (void)data;
  (void)o;
  (void)x;
  (void)y;
  (void)pw;
  (void)ph;
  (void)subpixel;
  (void)make;
  (void)model;
  (void)transform;
}
static void out_mode(void *data, struct wl_output *o, uint32_t flags,
                     int32_t width, int32_t height, int32_t refresh) {
  (void)o;
  (void)refresh;
  struct state *st = data;
  st->mode_seen = 1;
  st->mode_flags = flags;
  st->mode_w = width;
  st->mode_h = height;
}
static void out_done(void *data, struct wl_output *o) {
  (void)data;
  (void)o;
}
static void out_scale(void *data, struct wl_output *o, int32_t factor) {
  (void)data;
  (void)o;
  (void)factor;
}
static void out_name(void *data, struct wl_output *o, const char *name) {
  (void)data;
  (void)o;
  (void)name;
}
static void out_description(void *data, struct wl_output *o,
                            const char *description) {
  (void)data;
  (void)o;
  (void)description;
}
static const struct wl_output_listener out_listener = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_description,
};

/* Runs in the forked child.  Returns a small exit code; 0 = success. */
static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  static struct state st;
  memset(&st, 0, sizeof(st));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  if (reg == NULL) {
    return 3;
  }
  wl_registry_add_listener(reg, &reg_listener, &st);
  if (wl_display_roundtrip(dpy) < 0) {
    return 4;
  }
  if (st.seat_name == 0 || st.output_name == 0) {
    return 5;
  }

  uint32_t sver = st.seat_version < 5 ? st.seat_version : 5;
  struct wl_seat *seat =
      wl_registry_bind(reg, st.seat_name, &wl_seat_interface, sver);
  wl_seat_add_listener(seat, &seat_listener, &st);
  struct wl_keyboard *kb = wl_seat_get_keyboard(seat);
  wl_keyboard_add_listener(kb, &kb_listener, &st);
  struct wl_pointer *ptr = wl_seat_get_pointer(seat);
  wl_pointer_add_listener(ptr, &ptr_listener, &st);

  uint32_t over = st.output_version < 4 ? st.output_version : 4;
  struct wl_output *out =
      wl_registry_bind(reg, st.output_name, &wl_output_interface, over);
  wl_output_add_listener(out, &out_listener, &st);

  /* Second roundtrip: capabilities, name, keymap, output mode. */
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }

  /* Wait (bounded) for the input the parent injects.  Each roundtrip lets the
   * parent service our connection. */
  for (int i = 0; i < 400 && !(st.key_seen && st.motion_seen); i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 7;
    }
  }

  int rc = 0;
  if (!st.caps_seen ||
      (st.caps & (WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_POINTER)) !=
          (WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_POINTER)) {
    rc = 8;
  } else if (!st.keymap_seen ||
             st.keymap_format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 ||
             st.keymap_bytes == 0) {
    rc = 9;
  } else if (!st.mode_seen || st.mode_w != 1920 || st.mode_h != 1080 ||
             (st.mode_flags & WL_OUTPUT_MODE_CURRENT) == 0) {
    rc = 10;
  } else if (!st.key_seen || st.key_code != TD_KEY_A ||
             st.key_state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    rc = 11;
  } else if (!st.motion_seen) {
    rc = 12;
  }

  wl_keyboard_destroy(kb);
  wl_pointer_destroy(ptr);
  wl_seat_destroy(seat);
  wl_output_destroy(out);
  wl_display_disconnect(dpy);
  return rc;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlinput-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  /* each global installs once */
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_seat(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_install_output(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 0, TD_KEY_A, 99), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-input"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-input"));
  }

  int status = 0;
  int saw_child = 0;
  int injected = 0;
  for (int i = 0; i < 800; i++) { /* up to ~40 s */
    if (waitpid(pid, &status, WNOHANG) == pid) {
      saw_child = 1;
      break;
    }
    if (!injected && td_wl_server_keyboard_count(srv) >= 1 &&
        td_wl_server_pointer_count(srv) >= 1) {
      CHECK(td_wl_server_seat_key(srv, TD_INJECT_TIME, TD_KEY_A,
                                  WL_KEYBOARD_KEY_STATE_PRESSED) >= 1);
      CHECK(td_wl_server_seat_pointer_motion(srv, TD_INJECT_TIME + 1, 10.5,
                                             20.25) >= 1);
      injected = 1;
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
  CHECK_EQ_INT(injected, 1);

  /* server-observed input state */
  CHECK(td_wl_server_key_count(srv) >= 1);
  CHECK(td_wl_server_pointer_event_count(srv) >= 1);

  uint32_t key = 0, state = 0;
  double x = 0, y = 0;
  CHECK_EQ_INT(td_wl_server_last_input(srv, &key, &state, &x, &y), TD_OK);
  CHECK_EQ_INT((long)key, TD_KEY_A);
  CHECK_EQ_INT((long)state, WL_KEYBOARD_KEY_STATE_PRESSED);
  CHECK(x > 10.4 && x < 10.6);
  CHECK(y > 20.2 && y < 20.3);
  CHECK_EQ_INT(td_wl_server_last_input(NULL, &key, &state, &x, &y),
               TD_ERR_INVALID);

  /* after the client disconnects, its input objects are unlinked */
  for (int i = 0; i < 100 && td_wl_server_keyboard_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK_EQ_INT((long)td_wl_server_keyboard_count(srv), 0);
  CHECK_EQ_INT((long)td_wl_server_pointer_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-input: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-input: ok\n");
  return 0;
}