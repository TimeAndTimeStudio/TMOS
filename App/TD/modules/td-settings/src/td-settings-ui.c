/* td-settings-ui.c — real Settings window (M5) over the config store.
 *
 * A normal xdg-toplevel Wayland client: it lists the Settings panel registry
 * plus the animations/clock toggles, draws them with the flat dark "apps"
 * palette, and persists every change through libtd-config (the same file the
 * shell live-reloads).  Pointer and keyboard both work.
 *
 * No GTK/Qt: wl_compositor + wl_shm + xdg-shell + libtd-widget bitmap text.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>

#include "td-config.h"
#include "td-error.h"
#include "td-widget.h"
#include "xdg-shell-client-protocol.h"

#define UI_W 520
#define UI_H 560
#define ROW_Y 64
#define ROW_H 24
#define BG 0xFF0E0E14u
#define PANEL 0xFF12121Au
#define HOVER 0xFF1C1C28u
#define ACCENT 0xFFFF8A1Eu
#define TEXT 0xFFFFFFFFu
#define MUTED 0xFF9A9AA8u

struct globals {
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct wl_pointer *pointer;
  struct wl_keyboard *keyboard;
  struct xdg_wm_base *wm;
};

struct ui {
  struct globals g;
  struct wl_display *dpy;
  struct wl_surface *surface;
  struct xdg_surface *xs;
  struct xdg_toplevel *top;
  struct wl_buffer *buffer;
  uint32_t *px;
  int w;
  int h;
  int configured;
  uint32_t pending_ack;
  int running;
  int dirty;
  int released;
  int sel;
  int hover;
  td_config *cfg;
  td_panels *panels;
  char path[512];
  char rows[32][64];
  char keys[32][48];
  int kind[32]; /* 0 toggle key, 1 panel */
  int row_count;
};

static void log_line(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stdout, fmt, ap);
  va_end(ap);
  fputc('\n', stdout);
  fflush(stdout);
}

/* ------------------------------------------------------------- data model */

static void build_rows(struct ui *u) {
  u->row_count = 0;
  snprintf(u->rows[u->row_count], 64, "Animations");
  snprintf(u->keys[u->row_count], 48, "animations");
  u->kind[u->row_count++] = 0;
  snprintf(u->rows[u->row_count], 64, "Clock 24-hour");
  snprintf(u->keys[u->row_count], 48, "clock.24h");
  u->kind[u->row_count++] = 0;
  for (int i = 0; i < TD_PANEL_COUNT && u->row_count < 30; i++) {
    snprintf(u->rows[u->row_count], 64, "%s", td_panel_id((td_panel)i));
    snprintf(u->keys[u->row_count], 48, "panel-%s", td_panel_id((td_panel)i));
    u->kind[u->row_count++] = 1;
  }
}

static int row_on(struct ui *u, int row) {
  if (row < 0 || row >= u->row_count) {
    return 0;
  }
  int v = 0;
  if (u->kind[row] == 1) {
    int idx = row - 2;
    if (idx >= 0 && idx < TD_PANEL_COUNT) {
      v = td_panels_visible(u->panels, (td_panel)idx) == 1;
    }
  } else {
    (void)td_config_get_bool(u->cfg, u->keys[row], 1, &v);
  }
  return v;
}

static void persist(struct ui *u, int row, int on) {
  const char *key = u->keys[row];
  int rc = TD_OK;
  if (u->kind[row] == 1) {
    int idx = row - 2;
    if (idx >= 0 && idx < TD_PANEL_COUNT) {
      rc = td_panels_set(u->panels, (td_panel)idx, on);
    }
  } else {
    rc = td_config_set_bool(u->cfg, key, on);
  }
  int saved = td_config_save(u->cfg, u->path) == TD_OK;
  log_line("settings: set %s=%d saved=%d (rc=%d)", key, on, saved, rc);
}

static void toggle_row(struct ui *u, int row) {
  if (row < 0 || row >= u->row_count) {
    return;
  }
  persist(u, row, !row_on(u, row));
  u->dirty = 1;
}

/* ---------------------------------------------------------------- drawing */

static void fill(uint32_t *px, int w, int h, int x, int y, int rw, int rh,
                 uint32_t c) {
  for (int yy = y; yy < y + rh; yy++) {
    if (yy < 0 || yy >= h) {
      continue;
    }
    for (int xx = x; xx < x + rw; xx++) {
      if (xx >= 0 && xx < w) {
        px[(size_t)yy * w + xx] = c;
      }
    }
  }
}

static void draw(struct ui *u) {
  if (u->px == NULL) {
    return;
  }
  for (int i = 0; i < u->w * u->h; i++) {
    u->px[i] = BG;
  }
  /* Opaque window border + accent title rule (the compositor draws no SSD). */
  fill(u->px, u->w, u->h, 0, 0, u->w, 1, 0xFF262634u);
  fill(u->px, u->w, u->h, 0, u->h - 1, u->w, 1, 0xFF262634u);
  fill(u->px, u->w, u->h, 0, 0, 1, u->h, 0xFF262634u);
  fill(u->px, u->w, u->h, u->w - 1, 0, 1, u->h, 0xFF262634u);
  (void)td_bitmap_text_draw((uint8_t *)u->px, u->w, u->h, u->w * 4, 20, 18,
                            "SETTINGS", TEXT, 2);
  fill(u->px, u->w, u->h, 20, 44, 96, 2, ACCENT);
  for (int r = 0; r < u->row_count; r++) {
    int y = ROW_Y + r * ROW_H;
    if (r == u->sel) {
      fill(u->px, u->w, u->h, 8, y - 2, u->w - 16, ROW_H, HOVER);
      fill(u->px, u->w, u->h, 8, y - 2, 3, ROW_H, ACCENT);
    } else if (r == u->hover) {
      fill(u->px, u->w, u->h, 8, y - 2, u->w - 16, ROW_H, PANEL);
    }
    int on = row_on(u, r);
    fill(u->px, u->w, u->h, 20, y + 4, 12, 12, on ? ACCENT : 0xFF30303Cu);
    fill(u->px, u->w, u->h, 22, y + 6, 8, 8, on ? BG : 0xFF0A0A10u);
    (void)td_bitmap_text_draw((uint8_t *)u->px, u->w, u->h, u->w * 4, 44, y,
                              u->rows[r], on ? TEXT : MUTED, 2);
  }
  (void)td_bitmap_text_draw((uint8_t *)u->px, u->w, u->h, u->w * 4, 20,
                            u->h - 20, "Space/Enter toggle   Esc close", MUTED,
                            1);
  u->dirty = 0;
}

/* --------------------------------------------------------------- wayland */

static void buffer_release(void *data, struct wl_buffer *b) {
  (void)b;
  ((struct ui *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {.release =
                                                              buffer_release};

static int make_buffer(struct ui *u) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  char path[300];
  snprintf(path, sizeof(path), "%s/td-settings-XXXXXX",
           rd != NULL ? rd : "/tmp");
  int fd = mkstemp(path);
  if (fd < 0) {
    return -1;
  }
  unlink(path);
  int stride = u->w * 4;
  if (ftruncate(fd, (off_t)stride * u->h) != 0) {
    close(fd);
    return -1;
  }
  u->px = mmap(NULL, (size_t)stride * u->h, PROT_READ | PROT_WRITE, MAP_SHARED,
               fd, 0);
  if (u->px == MAP_FAILED) {
    u->px = NULL;
    close(fd);
    return -1;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(u->g.shm, fd, stride * u->h);
  close(fd);
  if (pool == NULL) {
    return -1;
  }
  u->buffer = wl_shm_pool_create_buffer(pool, 0, u->w, u->h, stride,
                                        WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (u->buffer == NULL) {
    return -1;
  }
  wl_buffer_add_listener(u->buffer, &buffer_listener, u);
  u->released = 1;
  return 0;
}

static void present(struct ui *u) {
  if (!u->configured || u->buffer == NULL || !u->released) {
    return;
  }
  u->released = 0;
  draw(u);
  wl_surface_attach(u->surface, u->buffer, 0, 0);
  wl_surface_damage(u->surface, 0, 0, u->w, u->h);
  wl_surface_commit(u->surface);
}

static void xs_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
  struct ui *u = data;
  (void)xs;
  /* The server only accepts an ack for its *latest* serial, and it may send a
   * new configure before our ack arrives.  Ack from the event loop after the
   * pending batch is drained, so only the newest serial is acknowledged. */
  u->pending_ack = serial;
}
static const struct xdg_surface_listener xs_listener = {.configure =
                                                            xs_configure};

static void top_configure(void *data, struct xdg_toplevel *t, int32_t w,
                          int32_t h, struct wl_array *states) {
  (void)data;
  (void)t;
  (void)w;
  (void)h;
  (void)states;
}
static void top_close(void *data, struct xdg_toplevel *t) {
  (void)t;
  ((struct ui *)data)->running = 0;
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

static int row_at(struct ui *u, wl_fixed_t fy) {
  int y = (int)wl_fixed_to_double(fy);
  if (y < ROW_Y - 2) {
    return -1;
  }
  int r = (y - (ROW_Y - 2)) / ROW_H;
  return (r >= 0 && r < u->row_count) ? r : -1;
}

static void ptr_enter(void *d, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  (void)d;
  (void)p;
  (void)serial;
  (void)s;
  (void)x;
  (void)y;
}
static void ptr_leave(void *d, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s) {
  (void)d;
  (void)p;
  (void)serial;
  (void)s;
}
static void ptr_motion(void *d, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)p;
  (void)time;
  (void)x;
  struct ui *u = d;
  int r = row_at(u, y);
  if (r != u->hover) {
    u->hover = r;
    u->dirty = 1;
  }
}
static void ptr_button(void *d, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  struct ui *u = d;
  if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
    return;
  }
  if (u->hover >= 0) {
    u->sel = u->hover;
    toggle_row(u, u->sel);
  }
}
static void ptr_axis(void *d, struct wl_pointer *p, uint32_t time,
                     uint32_t axis, wl_fixed_t value) {
  (void)d;
  (void)p;
  (void)time;
  (void)axis;
  (void)value;
}
static const struct wl_pointer_listener ptr_listener = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
};

static void kb_keymap(void *d, struct wl_keyboard *k, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)d;
  (void)k;
  (void)format;
  (void)size;
  if (fd >= 0) {
    close(fd);
  }
}
static void kb_enter(void *d, struct wl_keyboard *k, uint32_t serial,
                     struct wl_surface *s, struct wl_array *keys) {
  (void)d;
  (void)k;
  (void)serial;
  (void)s;
  (void)keys;
}
static void kb_leave(void *d, struct wl_keyboard *k, uint32_t serial,
                     struct wl_surface *s) {
  (void)d;
  (void)k;
  (void)serial;
  (void)s;
}
static void kb_key(void *d, struct wl_keyboard *k, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)k;
  (void)serial;
  (void)time;
  struct ui *u = d;
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    return;
  }
  if (key == 1) { /* Esc */
    u->running = 0;
  } else if (key == 103) { /* Up */
    if (u->sel > 0) {
      u->sel--;
    }
    u->dirty = 1;
  } else if (key == 108) { /* Down */
    if (u->sel + 1 < u->row_count) {
      u->sel++;
    }
    u->dirty = 1;
  } else if (key == 28 || key == 57) { /* Enter/Space */
    toggle_row(u, u->sel);
  }
}
static void kb_mods(void *d, struct wl_keyboard *k, uint32_t serial,
                    uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
  (void)d;
  (void)k;
  (void)serial;
  (void)dep;
  (void)lat;
  (void)lock;
  (void)group;
}
static void kb_repeat(void *d, struct wl_keyboard *k, int32_t rate,
                      int32_t delay) {
  (void)d;
  (void)k;
  (void)rate;
  (void)delay;
}
static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_mods,
    .repeat_info = kb_repeat,
};

static void seat_caps(void *d, struct wl_seat *seat, uint32_t caps) {
  struct ui *u = (struct ui *)d; /* globals is the first member of struct ui */
  if ((caps & WL_SEAT_CAPABILITY_POINTER) && u->g.pointer == NULL) {
    u->g.pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(u->g.pointer, &ptr_listener, u);
  }
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && u->g.keyboard == NULL) {
    u->g.keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(u->g.keyboard, &kb_listener, u);
  }
}
static void seat_name(void *d, struct wl_seat *s, const char *name) {
  (void)d;
  (void)s;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {.capabilities =
                                                          seat_caps,
                                                      .name = seat_name};

static void reg_global(void *d, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  struct globals *g = d;
  if (strcmp(iface, wl_compositor_interface.name) == 0) {
    g->compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                     version < 4 ? version : 4);
  } else if (strcmp(iface, wl_shm_interface.name) == 0) {
    g->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, wl_seat_interface.name) == 0) {
    g->seat = wl_registry_bind(reg, name, &wl_seat_interface,
                               version < 5 ? version : 5);
    /* `g` is the first member of struct ui, so the listener can recover the
     * whole UI state (passing the wl_seat itself was the original bug: pointer
     * and keyboard objects were never created). */
    wl_seat_add_listener(g->seat, &seat_listener, g);
  } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
    g->wm = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    xdg_wm_base_add_listener(g->wm, &wm_listener, g);
  }
}
static void reg_remove(void *d, struct wl_registry *reg, uint32_t name) {
  (void)d;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener reg_listener = {.global = reg_global,
                                                         .global_remove =
                                                             reg_remove};

/* ------------------------------------------------------------------- run */

int td_settings_run_ui(const char *config_path) {
  struct ui u;
  memset(&u, 0, sizeof(u));
  const char *path = config_path;
  if (path == NULL || path[0] == '\0') {
    path = getenv("TD_SETTINGS_CONFIG");
  }
  if (path == NULL || path[0] == '\0') {
    path = "/etc/tmos/td-shell.conf";
  }
  snprintf(u.path, sizeof(u.path), "%s", path);
  u.cfg = td_config_new("td-settings");
  u.panels = td_panels_create();
  if (u.cfg == NULL || u.panels == NULL) {
    fprintf(stderr, "td-settings: cannot create config/panel store\n");
    return 1;
  }
  (void)td_config_load_or_empty(u.cfg, u.path);
  (void)td_panels_from_config(u.panels, u.cfg);
  build_rows(&u);

  u.dpy = wl_display_connect(NULL);
  if (u.dpy == NULL) {
    fprintf(stderr, "td-settings: cannot connect to Wayland\n");
    return 1;
  }
  struct wl_registry *reg = wl_display_get_registry(u.dpy);
  wl_registry_add_listener(reg, &reg_listener, &u.g);
  if (wl_display_roundtrip(u.dpy) < 0 || u.g.compositor == NULL ||
      u.g.shm == NULL || u.g.wm == NULL) {
    fprintf(stderr, "td-settings: missing compositor/shm/xdg-shell\\n");
    wl_display_disconnect(u.dpy);
    return 1;
  }
  u.w = UI_W;
  u.h = UI_H;
  u.sel = 0;
  u.hover = -1;
  u.running = 1;
  u.surface = wl_compositor_create_surface(u.g.compositor);
  u.xs = xdg_wm_base_get_xdg_surface(u.g.wm, u.surface);
  xdg_surface_add_listener(u.xs, &xs_listener, &u);
  u.top = xdg_surface_get_toplevel(u.xs);
  xdg_toplevel_add_listener(u.top, &top_listener, &u);
  xdg_toplevel_set_title(u.top, "Settings");
  xdg_toplevel_set_app_id(u.top, "th.tmos.TD.Settings");
  xdg_toplevel_set_min_size(u.top, UI_W, UI_H);
  wl_surface_commit(u.surface);

  int fd = wl_display_get_fd(u.dpy);
  while (u.running) {
    wl_display_flush(u.dpy);
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int pr = poll(&pfd, 1, 50);
    if (pr > 0 && (pfd.revents & POLLIN)) {
      /* wl_display_dispatch handles prepare/read/cancel internally; the old
       * hand-rolled prepare_read/cancel_read pair could abort the client. */
      if (wl_display_dispatch(u.dpy) < 0) {
        break;
      }
    } else if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
      break;
    } else if (wl_display_dispatch_pending(u.dpy) < 0) {
      break;
    }
    if (u.pending_ack != 0) {
      uint32_t serial = u.pending_ack;
      u.pending_ack = 0;
      xdg_surface_ack_configure(u.xs, serial);
      if (!u.configured) {
        u.configured = 1;
        if (u.w <= 0 || u.h <= 0) {
          u.w = UI_W;
          u.h = UI_H;
        }
        if (make_buffer(&u) == 0) {
          present(&u);
          log_line("settings: window up %dx%d rows=%d", u.w, u.h,
                   u.row_count);
          FILE *con = fopen("/dev/console", "w");
          if (con != NULL) {
            fputs("td-settings: window up\n", con);
            fclose(con);
          }
        }
      }
    }
    if (u.dirty && u.released) {
      present(&u);
    }
  }
  if (u.buffer != NULL) {
    wl_buffer_destroy(u.buffer);
  }
  if (u.g.keyboard != NULL) {
    wl_keyboard_destroy(u.g.keyboard);
  }
  if (u.g.pointer != NULL) {
    wl_pointer_destroy(u.g.pointer);
  }
  if (u.top != NULL) {
    xdg_toplevel_destroy(u.top);
  }
  if (u.xs != NULL) {
    xdg_surface_destroy(u.xs);
  }
  if (u.surface != NULL) {
    wl_surface_destroy(u.surface);
  }
  wl_display_disconnect(u.dpy);
  td_panels_destroy(u.panels);
  td_config_free(u.cfg);
  log_line("settings: closed");
  return 0;
}