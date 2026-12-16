/* td-greeter-ui.c — the login screen as a real layer-shell client (M6).
 *
 * `td-greeter --ui [--socket NAME] [--user name[:display]]... [--password P]`
 * connects to td-compositor, maps a full-screen OVERLAY layer and draws the
 * td_greeter user list: one 44px row per user with a 110px chip (accent border
 * on the selected row), a 440x82 masked password entry and a 440x50 submit
 * button.  Up/Down (or a click) selects a user, typing fills the entry,
 * Enter/click submits against the `greeter.password` config stub.  A successful
 * login unmaps the layer, logs `greeter: login ok user=...` and exits 0; the
 * failure path logs and keeps the screen up.  PAM comes later.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <wayland-client.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include "td-config.h"
#include "td-core.h"
#include "td-widget.h"

#define G_ENTRY_W 440
#define G_ENTRY_H 82
#define G_BUTTON_H 50
#define G_ROW_H 44
#define G_CHIP_W 110
#define G_GAP 10

struct g_buf {
  struct wl_buffer *buffer;
  uint32_t *px;
  int w, h, stride;
  size_t size;
  int released;
};

static struct wl_display *g_dpy;
static struct wl_compositor *g_comp;
static struct wl_shm *g_shm;
static struct wl_seat *g_seat;
static struct wl_keyboard *g_kbd;
static struct wl_pointer *g_ptr;
static struct zwlr_layer_shell_v1 *g_ls;
static struct wl_surface *g_surf;
static struct zwlr_layer_surface_v1 *g_layer;
static uint32_t g_serial;
static int g_configured;
static uint32_t g_w = 640, g_h = 320;
static struct g_buf *g_bufs[2];
static int g_cur;
static int g_dirty = 1;
static int g_painted;
static int g_stop;
static int g_logged_in;
static int g_attempts;
static char g_password[64] = "td";
static char g_entry[64];
static size_t g_entry_len;
static double g_px, g_py;
static td_greeter *g_users;
static td_auth *g_auth;
static char g_msg[32];
static uint32_t g_msg_color;
static const char *g_session_cmd = "td-session --run";

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

static void buffer_destroy(struct g_buf *b) {
  if (b == NULL) {
    return;
  }
  if (b->buffer != NULL) {
    wl_buffer_destroy(b->buffer);
  }
  if (b->px != NULL) {
    munmap(b->px, b->size);
  }
  free(b);
}

static struct g_buf *buffer_create(int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/td-greeter-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  size_t size = (size_t)stride * (size_t)h;
  if (ftruncate(fd, (off_t)size) != 0) {
    close(fd);
    return NULL;
  }
  void *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (map == MAP_FAILED) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(g_shm, fd, (int32_t)size);
  close(fd);
  if (pool == NULL) {
    munmap(map, size);
    return NULL;
  }
  struct g_buf *b = calloc(1, sizeof(*b));
  if (b == NULL) {
    wl_shm_pool_destroy(pool);
    munmap(map, size);
    return NULL;
  }
  b->px = map;
  b->w = w;
  b->h = h;
  b->stride = stride;
  b->size = size;
  b->released = 1;
  b->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride,
                                        WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (b->buffer == NULL) {
    munmap(map, size);
    free(b);
    return NULL;
  }
  return b;
}

static void buffer_release(void *data, struct wl_buffer *b) {
  (void)b;
  ((struct g_buf *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {.release =
                                                              buffer_release};

static void draw_box(struct g_buf *b, int x, int y, int w, int h, uint32_t argb,
                     uint32_t border) {
  for (int yy = 0; yy < h; yy++) {
    for (int xx = 0; xx < w; xx++) {
      if (x + xx < 0 || y + yy < 0 || x + xx >= b->w || y + yy >= b->h) {
        continue;
      }
      int edge = xx < 1 || yy < 1 || xx >= w - 1 || yy >= h - 1;
      b->px[(size_t)(y + yy) * b->w + (x + xx)] = edge ? border : argb;
    }
  }
}

/* First word of a command line: absolute path or PATH lookup with X_OK.  Shell
 * syntax is left to /bin/sh. */
static int cmd_exists(const char *cmd) {
  char tok[256];
  size_t n = 0;
  while (cmd[n] != '\0' && cmd[n] != ' ' && cmd[n] != '\t') {
    if (n + 1 >= sizeof(tok)) {
      return 1;
    }
    tok[n] = cmd[n];
    n++;
  }
  tok[n] = '\0';
  if (n == 0) {
    return 0;
  }
  if (strpbrk(tok, "\"'$`;&|<>(){}*?[]~\\") != NULL) {
    return 1;
  }
  if (strchr(tok, '/') != NULL) {
    return access(tok, X_OK) == 0;
  }
  const char *path = getenv("PATH");
  if (path == NULL || path[0] == '\0') {
    path = "/usr/local/bin:/usr/bin:/bin";
  }
  const char *p = path;
  while (*p != '\0') {
    const char *end = strchr(p, ':');
    size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
    char full[512];
    if (len > 0 && len + n + 2 < sizeof(full)) {
      memcpy(full, p, len);
      full[len] = '/';
      memcpy(full + len + 1, tok, n + 1);
      if (access(full, X_OK) == 0) {
        return 1;
      }
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return 0;
}

/* Hand the logged-in user to the session manager: a detached `td-session
 * --run` child with the user and session environment exported.  The greeter
 * does not wait for it; the session outlives the login screen. */
static void spawn_session(const char *user) {
  if (g_session_cmd == NULL || g_session_cmd[0] == '\0') {
    printf("greeter: session skipped (no command)\n");
    fflush(stdout);
    return;
  }
  if (!cmd_exists(g_session_cmd)) {
    printf("greeter: session skipped (missing %s)\n", g_session_cmd);
    fflush(stdout);
    return;
  }
  pid_t pid = fork();
  if (pid < 0) {
    printf("greeter: session skipped (fork failed)\n");
    fflush(stdout);
    return;
  }
  if (pid == 0) {
    (void)setsid();
    (void)setenv("USER", user, 1);
    (void)setenv("LOGNAME", user, 1);
    (void)setenv("HOME", "/home", 0);
    (void)setenv("XDG_CURRENT_DESKTOP", "TD", 1);
    (void)setenv("XDG_SESSION_TYPE", "wayland", 1);
    (void)setenv("XDG_SESSION_DESKTOP", "td", 1);
    (void)setenv("XDG_SESSION_CLASS", "user", 1);
    execl("/bin/sh", "sh", "-c", g_session_cmd, (char *)NULL);
    _exit(127);
  }
  printf("greeter: session spawn user=%s pid=%d cmd=%s\n", user, (int)pid,
         g_session_cmd);
  fflush(stdout);
}

static void login(void) {
  if (g_logged_in) {
    return;
  }
  const char *user = "?";
  int sel = td_greeter_selected(g_users);
  if (sel >= 0) {
    const char *u = td_greeter_username_at(g_users, (uint32_t)sel);
    if (u != NULL) {
      user = u;
    }
  }
  td_auth_result ar = td_auth_check(g_auth, user, g_entry, g_password);
  if (ar == TD_AUTH_OK) {
    g_logged_in = 1;
    printf("greeter: login ok user=%s backend=%s attempts=%d\n", user,
           td_auth_backend(g_auth), g_attempts);
    fflush(stdout);
    spawn_session(user);
    if (g_layer != NULL) {
      wl_surface_attach(g_surf, NULL, 0, 0);
      wl_surface_commit(g_surf);
    }
    g_stop = 1;
    return;
  }
  g_attempts++;
  g_entry_len = 0;
  g_entry[0] = '\0';
  g_dirty = 1;
  if (ar == TD_AUTH_LOCKED) {
    snprintf(g_msg, sizeof(g_msg), "ACCOUNT LOCKED");
    g_msg_color = 0xFFFF5555u;
  } else if (ar == TD_AUTH_UNAVAILABLE) {
    snprintf(g_msg, sizeof(g_msg), "AUTH UNAVAILABLE");
    g_msg_color = 0xFFB0B0B0u;
  } else {
    snprintf(g_msg, sizeof(g_msg), "WRONG PASSWORD %d", g_attempts);
    g_msg_color = 0xFFFF5555u;
  }
  printf("greeter: login fail user=%s backend=%s result=%s attempts=%d\n", user,
         td_auth_backend(g_auth), td_auth_result_name(ar), g_attempts);
  fflush(stdout);
}

static void paint(struct g_buf *b) {
  for (int i = 0; i < b->w * b->h; i++) {
    b->px[i] = 0xFF0A0A0Fu;
  }
  uint32_t tw = (uint32_t)td_bitmap_text_width("TD", 3);
  (void)td_bitmap_text_draw((uint8_t *)b->px, b->w, b->h, b->stride,
                            (b->w - (int)tw) / 2, 10, "TD", 0xFFFF8A1Eu, 3);

  uint32_t n = td_greeter_count(g_users);
  int sel = td_greeter_selected(g_users);
  int row_w = G_ENTRY_W;
  int rx = (b->w - row_w) / 2;
  int ry = 44;
  for (uint32_t i = 0; i < n && i < 3; i++) {
    int y = ry + (int)i * (G_ROW_H + G_GAP);
    uint32_t border = ((int)i == sel) ? 0xFFFF8A1Eu : 0xFF2A2A34u;
    draw_box(b, rx, y, row_w, G_ROW_H, 0xFF16161Eu, border);
    /* 110px chip: a filled square with the label initial. */
    draw_box(b, rx + 6, y + 4, G_CHIP_W - 12, G_ROW_H - 8, 0xFF2A2A34u,
             0xFF2A2A34u);
    const char *label = td_greeter_label_at(g_users, i);
    char initial[2] = {0, 0};
    if (label != NULL && label[0] != '\0') {
      initial[0] = label[0];
    }
    (void)td_bitmap_text_draw((uint8_t *)b->px, b->w, b->h, b->stride,
                              rx + 30, y + (G_ROW_H - 14) / 2, initial,
                              0xFFFFFFFFu, 2);
    if (label != NULL) {
      (void)td_bitmap_text_draw((uint8_t *)b->px, b->w, b->h, b->stride,
                                rx + G_CHIP_W + 12, y + (G_ROW_H - 7) / 2,
                                label, 0xFFFFFFFFu, 1);
    }
  }

  int ey = ry + (int)(n > 3 ? 3 : n) * (G_ROW_H + G_GAP);
  if (ey + G_ENTRY_H + G_GAP + G_BUTTON_H > b->h) {
    ey = b->h - G_ENTRY_H - G_GAP - G_BUTTON_H;
  }
  int ex = (b->w - G_ENTRY_W) / 2;
  draw_box(b, ex, ey, G_ENTRY_W, G_ENTRY_H, 0xFF16161Eu, 0xFFFF8A1Eu);
  int glyphs = (int)g_entry_len;
  int dot = 10;
  int32_t dx = ex + (G_ENTRY_W - glyphs * (dot + 8)) / 2;
  for (int i = 0; i < glyphs; i++) {
    for (int yy = 0; yy < dot; yy++) {
      for (int xx = 0; xx < dot; xx++) {
        b->px[(size_t)(ey + (G_ENTRY_H - dot) / 2 + yy) * b->w +
              (dx + i * (dot + 8) + xx)] = 0xFFFFFFFFu;
      }
    }
  }
  int by = ey + G_ENTRY_H + G_GAP;
  draw_box(b, ex, by, G_ENTRY_W, G_BUTTON_H, 0xFFFF8A1Eu, 0xFFFF8A1Eu);
  uint32_t lw = (uint32_t)td_bitmap_text_width("SIGN IN", 2);
  (void)td_bitmap_text_draw((uint8_t *)b->px, b->w, b->h, b->stride,
                            ex + (G_ENTRY_W - (int)lw) / 2,
                            by + (G_BUTTON_H - 14) / 2, "SIGN IN", 0xFF101018u,
                            2);
  if (g_msg[0] != '\0') {
    (void)td_bitmap_text_draw((uint8_t *)b->px, b->w, b->h, b->stride, 24,
                              by + G_BUTTON_H + 6, g_msg, g_msg_color, 1);
  }
}

static char key_char(uint32_t key) {
  /* evdev+8 for a US layout: 16..25 = q..p, 30..38 = a..l, 44..50 = z..m. */
  static const char *row1 = "qwertyuiop";
  static const char *row2 = "asdfghjkl";
  static const char *row3 = "zxcvbnm";
  if (key >= 16 && key <= 25) {
    return row1[key - 16];
  }
  if (key >= 30 && key <= 38) {
    return row2[key - 30];
  }
  if (key >= 44 && key <= 50) {
    return row3[key - 44];
  }
  if (key >= 2 && key <= 10) {
    return (char)('1' + (key - 2));
  }
  if (key == 11) {
    return '0';
  }
  return 0;
}

static void kbd_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                    uint32_t time, uint32_t key, uint32_t state) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)time;
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED || g_logged_in) {
    return;
  }
  if (key == 103 || key == 108) { /* Up / Down */
    uint32_t n = td_greeter_count(g_users);
    int sel = td_greeter_selected(g_users);
    if (n > 0) {
      int next = (key == 103) ? (sel <= 0 ? (int)n - 1 : sel - 1)
                              : (sel + 1) % (int)n;
      (void)td_greeter_select(g_users, (uint32_t)next);
      g_dirty = 1;
    }
    return;
  }
  if (key == 14) { /* backspace */
    if (g_entry_len > 0) {
      g_entry[--g_entry_len] = '\0';
      g_msg[0] = '\0';
      g_dirty = 1;
    }
    return;
  }
  if (key == 28 || key == 96) { /* Enter */
    login();
    return;
  }
  char c = key_char(key);
  if (c != 0 && g_entry_len + 1 < sizeof(g_entry)) {
    g_entry[g_entry_len++] = c;
    g_entry[g_entry_len] = '\0';
    g_msg[0] = '\0';
    g_dirty = 1;
  }
}

static void kbd_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                       int32_t fd, uint32_t size) {
  (void)data;
  (void)kb;
  (void)format;
  (void)size;
  if (fd >= 0) {
    close(fd);
  }
}
static void kbd_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                      struct wl_surface *s, struct wl_array *keys) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)s;
  (void)keys;
}
static void kbd_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                      struct wl_surface *s) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)s;
}
static void kbd_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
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
static void kbd_repeat(void *data, struct wl_keyboard *kb, int32_t rate,
                       int32_t delay) {
  (void)data;
  (void)kb;
  (void)rate;
  (void)delay;
}
static const struct wl_keyboard_listener kbd_listener = {
    .keymap = kbd_keymap,
    .enter = kbd_enter,
    .leave = kbd_leave,
    .key = kbd_key,
    .modifiers = kbd_modifiers,
    .repeat_info = kbd_repeat,
};

static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)p;
  (void)serial;
  (void)s;
  g_px = wl_fixed_to_double(x);
  g_py = wl_fixed_to_double(y);
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s) {
  (void)data;
  (void)p;
  (void)serial;
  (void)s;
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)p;
  (void)time;
  g_px = wl_fixed_to_double(x);
  g_py = wl_fixed_to_double(y);
}
static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)data;
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  if (state != WL_POINTER_BUTTON_STATE_PRESSED || g_logged_in) {
    return;
  }
  uint32_t n = td_greeter_count(g_users);
  int rx = ((int)g_w - G_ENTRY_W) / 2;
  int ry = 44;
  for (uint32_t i = 0; i < n && i < 3; i++) {
    int y = ry + (int)i * (G_ROW_H + G_GAP);
    if (g_px >= rx && g_px < rx + G_ENTRY_W && g_py >= y &&
        g_py < y + G_ROW_H) {
      (void)td_greeter_select(g_users, i);
      g_dirty = 1;
      return;
    }
  }
  int ey = ry + (int)(n > 3 ? 3 : n) * (G_ROW_H + G_GAP);
  if (ey + G_ENTRY_H + G_GAP + G_BUTTON_H > (int)g_h) {
    ey = (int)g_h - G_ENTRY_H - G_GAP - G_BUTTON_H;
  }
  int by = ey + G_ENTRY_H + G_GAP;
  if (g_px >= rx && g_px < rx + G_ENTRY_W && g_py >= by &&
      g_py < by + G_BUTTON_H) {
    login();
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

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  (void)data;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && g_kbd == NULL) {
    g_kbd = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(g_kbd, &kbd_listener, NULL);
  }
  if ((caps & WL_SEAT_CAPABILITY_POINTER) && g_ptr == NULL) {
    g_ptr = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(g_ptr, &ptr_listener, NULL);
  }
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data;
  (void)seat;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {.capabilities = seat_caps,
                                                      .name = seat_name};

struct g_globals {
  uint32_t comp, shm, seat, layer;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  struct g_globals *g = data;
  if (strcmp(iface, "wl_compositor") == 0) {
    g->comp = name;
    (void)version;
  } else if (strcmp(iface, "wl_shm") == 0) {
    g->shm = name;
  } else if (strcmp(iface, "wl_seat") == 0) {
    g->seat = name;
  } else if (strcmp(iface, "zwlr_layer_shell_v1") == 0) {
    g->layer = name;
  }
  (void)reg;
}
static void reg_remove(void *data, struct wl_registry *reg, uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener reg_listener = {.global = reg_global,
                                                         .global_remove =
                                                             reg_remove};

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  g_serial = serial;
  g_w = w;
  g_h = h;
  g_configured = 1;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
}
static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
  g_stop = 1;
}
static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed,
};

static int ensure_buffers(void) {
  if (g_bufs[0] != NULL && g_bufs[1] != NULL) {
    return 0;
  }
  if (!g_configured || g_w == 0 || g_h == 0) {
    return -1;
  }
  for (int i = 0; i < 2; i++) {
    g_bufs[i] = buffer_create((int)g_w, (int)g_h);
    if (g_bufs[i] == NULL) {
      return -1;
    }
    wl_buffer_add_listener(g_bufs[i]->buffer, &buffer_listener, g_bufs[i]);
  }
  g_cur = 0;
  return 0;
}

static void paint_and_commit(void) {
  int nxt = 1 - g_cur;
  if (g_bufs[nxt] == NULL || !g_bufs[nxt]->released) {
    return;
  }
  g_bufs[nxt]->released = 0;
  paint(g_bufs[nxt]);
  wl_surface_attach(g_surf, g_bufs[nxt]->buffer, 0, 0);
  wl_surface_damage(g_surf, 0, 0, (int)g_w, (int)g_h);
  wl_surface_commit(g_surf);
  g_cur = nxt;
  g_dirty = 0;
}

int td_greeter_run_ui(const char *socket_name, td_greeter *users,
                      const char *password, const char *session_cmd) {
  g_users = users;
  if (session_cmd != NULL) {
    g_session_cmd = session_cmd;
  }
  if (password != NULL && password[0] != '\0') {
    snprintf(g_password, sizeof(g_password), "%s", password);
  }
  const char *backend = getenv("TD_AUTH_BACKEND");
  td_auth_mode mode = TD_AUTH_AUTO;
  if (backend != NULL) {
    if (strcmp(backend, "pam") == 0) {
      mode = TD_AUTH_PAM;
    } else if (strcmp(backend, "fallback") == 0) {
      mode = TD_AUTH_FALLBACK;
    }
  }
  g_auth = td_auth_create("td-login", mode);
  int sel = td_greeter_selected(g_users);
  if (sel < 0 && td_greeter_count(g_users) > 0) {
    (void)td_greeter_select(g_users, 0);
  }
  g_dpy = wl_display_connect(socket_name);
  if (g_dpy == NULL) {
    fprintf(stderr, "td-greeter: cannot connect to Wayland\n");
    return 1;
  }
  struct g_globals gl;
  memset(&gl, 0, sizeof(gl));
  struct wl_registry *reg = wl_display_get_registry(g_dpy);
  wl_registry_add_listener(reg, &reg_listener, &gl);
  if (wl_display_roundtrip(g_dpy) < 0 || gl.comp == 0 || gl.shm == 0 ||
      gl.layer == 0) {
    fprintf(stderr, "td-greeter: missing Wayland globals\n");
    wl_display_disconnect(g_dpy);
    return 1;
  }
  g_comp = wl_registry_bind(reg, gl.comp, &wl_compositor_interface, 4);
  g_shm = wl_registry_bind(reg, gl.shm, &wl_shm_interface, 1);
  g_ls = wl_registry_bind(reg, gl.layer, &zwlr_layer_shell_v1_interface, 1);
  if (gl.seat != 0) {
    g_seat = wl_registry_bind(reg, gl.seat, &wl_seat_interface, 5);
    wl_seat_add_listener(g_seat, &seat_listener, NULL);
  }

  g_surf = wl_compositor_create_surface(g_comp);
  g_layer = zwlr_layer_shell_v1_get_layer_surface(
      g_ls, g_surf, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "td-greeter");
  zwlr_layer_surface_v1_add_listener(g_layer, &layer_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_surf);

  printf("greeter: auth backend=%s\n", td_auth_backend(g_auth));
  printf("greeter: users=%u selected=%s\n", td_greeter_count(g_users),
         td_greeter_selected(g_users) >= 0
             ? td_greeter_username_at(g_users,
                                      (uint32_t)td_greeter_selected(g_users))
             : "-");
  fflush(stdout);

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  struct pollfd pfd;
  pfd.fd = wl_display_get_fd(g_dpy);
  pfd.events = POLLIN;
  while (!g_stop) {
    while (wl_display_prepare_read(g_dpy) != 0) {
      if (wl_display_dispatch_pending(g_dpy) < 0) {
        g_stop = 1;
        break;
      }
    }
    if (g_stop) {
      break;
    }
    if (wl_display_flush(g_dpy) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(g_dpy);
      break;
    }
    int pr = poll(&pfd, 1, 50);
    if (pr > 0 && (pfd.revents & POLLIN)) {
      if (wl_display_read_events(g_dpy) < 0) {
        break;
      }
    } else {
      wl_display_cancel_read(g_dpy);
    }
    if (wl_display_dispatch_pending(g_dpy) < 0) {
      break;
    }
    if (ensure_buffers() == 0 && (g_dirty || !g_painted)) {
      paint_and_commit();
      g_painted = 1;
    }
  }

  buffer_destroy(g_bufs[0]);
  buffer_destroy(g_bufs[1]);
  if (g_layer != NULL) {
    zwlr_layer_surface_v1_destroy(g_layer);
  }
  if (g_surf != NULL) {
    wl_surface_destroy(g_surf);
  }
  if (g_kbd != NULL) {
    wl_keyboard_destroy(g_kbd);
  }
  if (g_ptr != NULL) {
    wl_pointer_destroy(g_ptr);
  }
  if (g_seat != NULL) {
    wl_seat_destroy(g_seat);
  }
  if (g_ls != NULL) {
    zwlr_layer_shell_v1_destroy(g_ls);
  }
  if (g_shm != NULL) {
    wl_shm_destroy(g_shm);
  }
  if (g_comp != NULL) {
    wl_compositor_destroy(g_comp);
  }
  wl_registry_destroy(reg);
  wl_display_disconnect(g_dpy);
  td_auth_destroy(g_auth);
  g_auth = NULL;
  return g_logged_in ? 0 : 1;
}