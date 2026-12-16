/* td-shell-panel.c — the shell top bar as a real layer-shell client (M4).
 *
 * `td-shell --panel [--socket NAME] [--height N] [--color 0xRRGGBB]`
 * connects to td-compositor, creates a TOP layer surface anchored to the top
 * edge with an exclusive zone equal to its height, and fills it with a solid
 * colour.  It stays up until SIGINT/SIGTERM.
 */
#include <dirent.h>
#include <fnmatch.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>

#include "td-error.h"
#include "td-widget.h"
#include "td-audio.h"
#include "td-config.h"
#include "td-polkit.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

struct panel_buffer;
struct globals {
  uint32_t compositor_name, compositor_version, shm_name, shell_name, seat_name;
};

static int32_t g_clock_x;
static int32_t g_clock_w;
/* Tray: specs published by td-trayd, drawn as small tiles. */
#define TRAY_MAX 3
static char g_tray_specs[TRAY_MAX][96];
static char g_tray_titles[TRAY_MAX][64];
static int32_t g_tray_x[TRAY_MAX];
static int g_tray_count;
static char g_mpris_title[96];
static int g_mpris_status; /* 0 stopped, 1 paused, 2 playing, -1 none */
static int32_t g_tray_y0 = 7;
static int32_t g_tray_size = 10;

static void mpris_reload(void) {
  g_mpris_status = -1;
  g_mpris_title[0] = '\0';
  FILE *f = fopen("/run/tmos/mpris/state", "r");
  if (f == NULL) return;
  char line[160];
  while (fgets(line, sizeof(line), f) != NULL) {
    size_t n = strcspn(line, "\r\n");
    if (strncmp(line, "status=", 7) == 0) {
      g_mpris_status = strncmp(line + 7, "playing", 7) == 0
                           ? 2
                           : (strncmp(line + 7, "paused", 6) == 0 ? 1 : 0);
    } else if (strncmp(line, "title=", 6) == 0) {
      size_t k = n > 6 ? n - 6 : 0;
      if (k >= sizeof(g_mpris_title)) k = sizeof(g_mpris_title) - 1;
      memcpy(g_mpris_title, line + 6, k);
      g_mpris_title[k] = '\0';
    }
  }
  fclose(f);
}

static void mpris_command(void) {
  FILE *f = fopen("/run/tmos/mpris/cmd", "w");
  if (f == NULL) {
    printf("mpris: cannot write cmd\n");
    fflush(stdout);
    return;
  }
  fputs("playpause\n", f);
  fclose(f);
  printf("mpris: playpause title=%s\n", g_mpris_title);
  fflush(stdout);
}

static void tray_reload(void) {
  g_tray_count = 0;
  FILE *f = fopen("/run/tmos/tray/items", "r");
  if (f == NULL) {
    return;
  }
  char line[96];
  while (g_tray_count < TRAY_MAX && fgets(line, sizeof(line), f) != NULL) {
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
      line[--n] = '\0';
    }
    if (n == 0) {
      continue;
    }
    /* "<spec>|<id>|<icon>|<title>|<status>" (older writers published only
     * the spec; the tile falls back to the app's own title). */
    g_tray_titles[g_tray_count][0] = '\0';
    char *bar = strchr(line, '|');
    if (bar != NULL) {
      *bar = '\0';
      char *id = bar + 1;
      char *icon = strchr(id, '|');
      if (icon != NULL) {
        *icon++ = '\0';
        char *title = strchr(icon, '|');
        if (title != NULL) {
          *title++ = '\0';
          char *status = strchr(title, '|');
          if (status != NULL) {
            *status = '\0';
          }
          snprintf(g_tray_titles[g_tray_count],
                   sizeof(g_tray_titles[0]), "%.63s", title);
        }
      }
    }
    snprintf(g_tray_specs[g_tray_count], sizeof(g_tray_specs[0]), "%s", line);
    g_tray_count++;
  }
  fclose(f);
  printf("tray: reload n=%d title0=\"%s\" line0=\"%s\"\n", g_tray_count,
         g_tray_count > 0 ? g_tray_titles[0] : "",
         g_tray_count > 0 ? g_tray_specs[0] : "");
  fflush(stdout);
}

static void tray_command(const char *action, const char *spec) {
  FILE *f = fopen("/run/tmos/tray/cmd", "w");
  if (f == NULL) {
    printf("tray: cannot write cmd (%s)\n", action);
    fflush(stdout);
    return;
  }
  fprintf(f, "%s %s\n", action, spec);
  fclose(f);
  printf("tray: %s spec=%s\n", action, spec);
  fflush(stdout);
}
static double g_ptr_x, g_ptr_y;
static struct wl_surface *g_pop_surface;
static struct zwlr_layer_surface_v1 *g_pop_layer;
static struct panel_buffer *g_pop_bufs[2];
static int g_pop_cur;
static uint32_t g_pop_serial;
static int g_pop_configured;
static int g_popup_open;
static struct wl_surface *g_panel_surface;
static struct wl_surface *g_ptr_surface;
static td_calendar *g_cal;
static td_cc *g_cc;
static struct wl_surface *g_cc_surface;
static struct zwlr_layer_surface_v1 *g_cc_layer;
static struct panel_buffer *g_cc_bufs[2];
static int g_cc_cur;
static uint32_t g_cc_serial;
static int g_cc_configured;
static int g_cc_open;
static td_shellstate *g_shell;
static td_apps *g_apps;
static td_appgrid *g_allow;
static uint32_t g_filtered[64];
static uint32_t g_vis_count;
static struct wl_surface *g_ov_surface;
static struct zwlr_layer_surface_v1 *g_ov_layer;
static struct panel_buffer *g_ov_bufs[2];
static struct wl_shm *g_shm; /* needed to create the Overview buffers late */
/* Lock screen (M6): full-screen OVERLAY with the spec layout, masked entry and
 * the UNLOCK button.  Auth is a config password stub until PAM is wired. */
static td_lock *g_lock;
static int g_lock_open;
static int g_lock_configured;
static uint32_t g_lock_serial;
static uint32_t g_lock_w, g_lock_h;
static struct wl_surface *g_lock_surface;
static struct zwlr_layer_surface_v1 *g_lock_layer;
static struct panel_buffer *g_lock_bufs[2];
static int g_lock_cur;
static int g_lock_dirty;
static char g_lock_password[64] = "td";
static char g_lock_user[64] = "TIME";
static uint32_t g_mods_dep;
static td_keymap *g_keymap;
static td_super_tap *g_tap;

static uint64_t g_lock_idle_ms; /* 0 = idle lock disabled */
static td_auth *g_auth;
static td_auth_mode g_auth_mode = TD_AUTH_AUTO;
static char g_lock_msg[40];
static uint32_t g_lock_msg_color;
static int g_ov_cur;
static uint32_t g_ov_serial;
static int g_ov_configured;
static int g_ov_open;
static uint32_t g_ov_w, g_ov_h;
static char g_query[32];
static size_t g_query_len;
static int g_ov_dirty;
static uint32_t g_sel;
static int g_caret_on = 1;
static uint64_t g_last_blink_ms;
static uint64_t g_last_activity_ms;
static int g_blink_idle;
static int g_launch_first;
static int g_launched;
/* Transient status line shown in the panel and the Overview (launch result). */
static uint64_t panel_now_ms(void);
static char g_status[48];
static uint64_t g_status_until_ms;
static uint32_t g_status_color;
static uint64_t g_status_seq;
/* Config store (M5): theme colour, clock format and feature toggles. */
static td_config *g_cfg;
static int g_clock24h = 1;
static int g_utc_offset_sec = 7 * 3600;
static int g_animations;
static uint32_t g_panel_color_from_config;
static int g_have_panel_color;
/* Live config reload: path + (mtime,size) signature, watch flag, paint trigger. */
static char g_cfg_path[512];
static int64_t g_cfg_mtime_ns;
static int64_t g_cfg_size;
static uint64_t g_cfg_check_ms;
static char g_cfg_changed_key[64];

/* Keep the configured shortcut table in sync with the config store. */
static void load_shortcuts(void) {
  td_keymap *next = td_keymap_default();
  td_shortcuts *sc = td_shortcuts_create();
  if (next != NULL && sc != NULL && g_cfg != NULL) {
    (void)td_shortcuts_from_config(sc, g_cfg);
    char text[1024];
    size_t len = 0;
    if (td_shortcuts_to_text(sc, text, sizeof(text), &len) == TD_OK) {
      (void)td_keymap_parse(next, text, len);
    }
  }
  td_shortcuts_destroy(sc);
  td_keymap_destroy(g_keymap);
  g_keymap = next;
}

static uint64_t g_paint_seq;
static uint32_t g_rgba = 0xFF1E1E28u;

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
  } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
    g->shell_name = name;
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

static uint32_t g_serial;
static int g_configured;
static uint32_t g_width;
static void ls_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)h;
  g_serial = serial;
  g_width = w;
  g_configured = 1;
}
static void ls_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
  g_stop = 1;
}
static const struct zwlr_layer_surface_v1_listener ls_listener = {
    .configure = ls_configure,
    .closed = ls_closed,
};

/* Panel buffer: persistent mapping, painted with background + dots + clock.
 * Two of these alternate so the compositor is never handed a buffer that is
 * being modified. */
struct panel_buffer {
  struct wl_buffer *buffer;
  uint32_t *px;
  int w, h, stride;
  int released;
};

static void panel_buffer_release(void *data, struct wl_buffer *b) {
  (void)b;
  ((struct panel_buffer *)data)->released = 1;
}
static const struct wl_buffer_listener panel_buffer_listener = {
    .release = panel_buffer_release,
};

static void tray_px(struct panel_buffer *pb, int32_t x, int32_t y,
                     uint32_t c) {
  if (x >= 0 && y >= 0 && x < pb->w && y < pb->h) {
    pb->px[(size_t)y * pb->w + (size_t)x] = c;
  }
}

static void tray_rect(struct panel_buffer *pb, int32_t x, int32_t y, int32_t w,
                      int32_t h, uint32_t c) {
  for (int32_t yy = y; yy < y + h; yy++) {
    for (int32_t xx = x; xx < x + w; xx++) {
      tray_px(pb, xx, yy, c);
    }
  }
}

/* Tray tile: the app's own icon is not decodable without an icon-theme
 * package, so the tile shows the app's first letter (D15). */
static void tray_app_tile(struct panel_buffer *pb, int32_t x, int32_t y,
                          const char *title, uint32_t c) {
  tray_rect(pb, x + 2, y + 2, 12, 12, c);
  tray_rect(pb, x + 3, y + 3, 10, 10, 0xFF0E0E14u);
  char letter = '?';
  for (const char *p = title; p != NULL && *p != '\0'; p++) {
    if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
        (*p >= '0' && *p <= '9')) {
      letter = *p;
      if (letter >= 'a' && letter <= 'z') {
        letter = (char)(letter - 'a' + 'A');
      }
      break;
    }
  }
  char s[2] = {letter, '\0'};
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            x + 6, y + 5, s, c, 1);
}

static void panel_paint(struct panel_buffer *pb, uint32_t argb) {
  for (int i = 0; i < pb->w * pb->h; i++) {
    pb->px[i] = argb;
  }
  uint32_t dot1 = 0xFFFF8A1Eu; /* accent #ff8a1e */
  uint32_t dot2 = 0xFFB0B0B0u;
  int dy = (pb->h - 4) / 2;
  for (int k = 0; k < 2; k++) {
    for (int y = 0; y < 4; y++) {
      for (int x = 0; x < 4; x++) {
        int dx = 8 + k * 8 + x;
        if (dx >= 0 && dx < pb->w && dy + y >= 0 && dy + y < pb->h) {
          pb->px[(size_t)(dy + y) * pb->w + dx] = (k == 0) ? dot1 : dot2;
        }
      }
    }
  }
  if (g_status[0] != '\0' && panel_now_ms() < g_status_until_ms) {
    uint64_t sw = td_bitmap_text_width(g_status, 1);
    int sx = pb->w - (int)sw - 8 - 90;
    if (sx < 32) {
      sx = 32;
    }
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, sx,
                              (pb->h - 7) / 2, g_status, g_status_color, 1);
  }
  char clock[16];
  if (td_bitmap_clock_hhmm((int64_t)time(NULL), g_utc_offset_sec,
                           g_clock24h ? 0 : 1, clock, sizeof(clock)) == TD_OK) {
    uint64_t tw = td_bitmap_text_width(clock, 2);
    int tx = pb->w - (int)tw - 8;
    int ty = (pb->h - 14) / 2;
    if ((uint32_t)pb->w == g_width) {
      g_clock_x = tx;
      g_clock_w = (int32_t)tw;
    }
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, tx,
                              ty, clock, 0xFFFFFFFFu, 2);
  }
  mpris_reload();
  if (g_mpris_status >= 0 && pb->w > 700) {
    int32_t mx = pb->w - 520;
    int32_t dot = g_mpris_status == 2 ? 0xFFFF8A1Eu
                   : (g_mpris_status == 1 ? 0xFF9A9AA8u : 0xFF30303Cu);
    for (int32_t y = 0; y < 8; y++) {
      for (int32_t xx = 0; xx < 8; xx++) {
        pb->px[(size_t)(8 + y) * pb->w + (mx + xx)] = dot;
      }
    }
    char shortt[19];
    snprintf(shortt, sizeof(shortt), "%.18s", g_mpris_title);
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                              mx + 14, 8, shortt, 0xFFB0B0B0u, 1);
  }
  tray_reload();
  int32_t start = pb->w - 300;
  for (int i = 0; i < g_tray_count; i++) {
    int32_t x = start + i * 16;
    g_tray_x[i] = x;
    uint32_t col = (i == 0) ? 0xFFFF8A1Eu : 0xFFB0B0B0u;
    tray_app_tile(pb, x, g_tray_y0, g_tray_titles[i], col);
  }
}

static void panel_buffer_destroy(struct panel_buffer *pb) {
  if (pb == NULL) {
    return;
  }
  if (pb->buffer != NULL) {
    wl_buffer_destroy(pb->buffer);
  }
  if (pb->px != NULL) {
    munmap(pb->px, (size_t)pb->stride * (size_t)pb->h);
  }
  free(pb);
}

static struct panel_buffer *panel_buffer_create(struct wl_shm *shm, int w,
                                                int h, uint32_t argb) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/td-panel-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  if (ftruncate(fd, (off_t)stride * h) != 0) {
    close(fd);
    return NULL;
  }
  uint32_t *px = mmap(NULL, (size_t)stride * h, PROT_READ | PROT_WRITE,
                      MAP_SHARED, fd, 0);
  if (px == MAP_FAILED) {
    close(fd);
    return NULL;
  }
  struct panel_buffer *pb = calloc(1, sizeof(*pb));
  if (pb == NULL) {
    munmap(px, (size_t)stride * h);
    close(fd);
    return NULL;
  }
  pb->px = px;
  pb->w = w;
  pb->h = h;
  pb->stride = stride;
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * h);
  close(fd);
  if (pool == NULL) {
    panel_buffer_destroy(pb);
    return NULL;
  }
  pb->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride,
                                         WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (pb->buffer == NULL) {
    panel_buffer_destroy(pb);
    return NULL;
  }
  wl_buffer_add_listener(pb->buffer, &panel_buffer_listener, pb);
  panel_paint(pb, argb);
  return pb;
}

/* --- desktop wallpaper (BOTTOM layer, plan 4.6.5) -------------------------
 * A still PPM is scaled into the surface; when no file is present a dark
 * gradient with the accent glow is painted instead, so the desktop is never
 * an undifferentiated black screen.  The layer is below windows and the panel
 * and has no exclusive zone or keyboard interactivity. */
static struct wl_surface *g_bg_surface;
static struct zwlr_layer_surface_v1 *g_bg_layer;
static struct panel_buffer *g_bg_buf;
static int32_t g_bg_w;
static int32_t g_bg_h;
static uint32_t g_bg_serial;
static int g_bg_configured;
static td_image g_bg_image;
static int g_bg_image_tried;

static void bg_load_once(void) {
  if (g_bg_image_tried) {
    return;
  }
  g_bg_image_tried = 1;
  const char *path = getenv("TD_WALLPAPER");
  if (path == NULL || path[0] == '\0') {
    path = "/usr/share/tmos/wallpaper/default.ppm";
  }
  if (td_image_load_ppm(path, &g_bg_image) == TD_OK) {
    printf("wallpaper: %s %dx%d\n", path, g_bg_image.width, g_bg_image.height);
  } else {
    printf("wallpaper: %s unavailable, using gradient\n", path);
  }
  fflush(stdout);
}

static void bg_paint(struct panel_buffer *pb) {
  bg_load_once();
  if (g_bg_image.pixels != NULL &&
      td_image_scale_into(&g_bg_image, pb->px, pb->w, pb->h) == TD_OK) {
    return;
  }
  /* Vertical #0A0C12 -> #121A2A with an accent glow in the bottom-right. */
  int radius = pb->h / 2;
  int64_t r2 = (int64_t)radius * radius;
  for (int y = 0; y < pb->h; y++) {
    uint32_t rr = (uint32_t)(8 + (18 - 8) * y / (pb->h > 1 ? pb->h - 1 : 1));
    uint32_t gg = (uint32_t)(10 + (26 - 10) * y / (pb->h > 1 ? pb->h - 1 : 1));
    uint32_t bb = (uint32_t)(16 + (42 - 16) * y / (pb->h > 1 ? pb->h - 1 : 1));
    for (int x = 0; x < pb->w; x++) {
      int dx = pb->w - 1 - x;
      int dy = pb->h - 1 - y;
      int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
      uint32_t cr = rr, cg = gg, cb = bb;
      if (d2 < r2) {
        uint32_t k = (uint32_t)((r2 - d2) * 46 / r2);
        cr = (cr * (255 - k) + 255 * k) / 255;
        cg = (cg * (255 - k) + 138 * k) / 255;
        cb = (cb * (255 - k) + 30 * k) / 255;
      }
      pb->px[(size_t)y * pb->w + x] = 0xFF000000u | (cr << 16) | (cg << 8) | cb;
    }
  }
}

static void bg_setup(int32_t w, int32_t h) {
  if (g_bg_buf != NULL || w <= 0 || h <= 0 || g_shm == NULL) {
    return;
  }
  g_bg_buf = panel_buffer_create(g_shm, (int)w, (int)h, 0xFF0A0C12u);
  if (g_bg_buf == NULL) {
    return;
  }
  bg_paint(g_bg_buf);
  wl_surface_attach(g_bg_surface, g_bg_buf->buffer, 0, 0);
  wl_surface_damage(g_bg_surface, 0, 0, w, h);
  wl_surface_commit(g_bg_surface);
}

static void bg_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_bg_serial = serial;
  g_bg_w = (int32_t)w;
  g_bg_h = (int32_t)h;
  g_bg_configured = 1;
  bg_setup(g_bg_w, g_bg_h);
}
static void bg_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener bg_listener = {
    .configure = bg_configure,
    .closed = bg_closed,
};

/* Popover: month grid with bitmap text. */
static void paint_calendar(struct panel_buffer *pb, uint32_t bg) {
  for (int i = 0; i < pb->w * pb->h; i++) {
    pb->px[i] = bg;
  }
  if (g_cal == NULL) {
    return;
  }
  char title[24];
  snprintf(title, sizeof(title), "%04d-%02d", td_calendar_year(g_cal),
           td_calendar_month(g_cal));
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 10, 8,
                            "<", 0xFFFFFFFFu, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 290,
                            8, ">", 0xFFFFFFFFu, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            140 - (int)td_bitmap_text_width(title, 2) / 2, 8,
                            title, 0xFFFFFFFFu, 2);
  static const char *const days = "SMTWTFS";
  for (int col = 0; col < 7; col++) {
    char one[2] = {days[col], 0};
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                              12 + col * 42, 34, one, 0xFFB0B0B0u, 1);
  }
  td_calendar *today = td_calendar_create();
  int today_day = 0;
  if (today != NULL) {
    (void)td_calendar_set_from_unix(today, (uint64_t)time(NULL));
    if (td_calendar_year(today) == td_calendar_year(g_cal) &&
        td_calendar_month(today) == td_calendar_month(g_cal)) {
      /* find today in the grid */
      int rr = td_calendar_rows(today);
      for (int r = 0; r < rr && today_day == 0; r++) {
        for (int c = 0; c < 7; c++) {
          int d = td_calendar_cell(today, r, c);
          if (d > 0) {
            /* today is the day matching the civil day; model has no day
             * accessor, so derive from the unix time via a fresh grid: the
             * day-of-month is (unix/86400+offset) mod days logic */
            (void)d;
          }
        }
      }
      time_t now = time(NULL);
      int64_t local = (int64_t)now + 7 * 3600;
      today_day = (int)(((local / 86400) % 31) + 1); /* refined below */
      /* Use the calendar model's own day: cell equal to local day number. */
      int mdays = td_calendar_days_in_month(td_calendar_year(today),
                                           td_calendar_month(today));
      int64_t dayidx = (local / 86400) % 8640000;
      (void)dayidx;
      /* Civil day-of-month from days since epoch. */
      int64_t days = local / 86400;
      int y = 1970, m = 1;
      while (1) {
        int dim = td_calendar_days_in_month(y, m);
        if (days >= dim) {
          days -= dim;
          m++;
          if (m > 12) {
            m = 1;
            y++;
          }
        } else {
          break;
        }
      }
      if (y == td_calendar_year(today) && m == td_calendar_month(today)) {
        today_day = (int)days + 1;
      } else {
        today_day = 0;
      }
      (void)mdays;
    }
    td_calendar_destroy(today);
  }
  int rows = td_calendar_rows(g_cal);
  for (int row = 0; row < rows; row++) {
    for (int col = 0; col < 7; col++) {
      int day = td_calendar_cell(g_cal, row, col);
      if (day <= 0) {
        continue;
      }
      char num[16];
      snprintf(num, sizeof(num), "%d", day);
      uint32_t colr = (day == today_day) ? 0xFFFF8A1Eu : 0xFFFFFFFFu;
      (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                                12 + col * 42, 52 + row * 30, num, colr, 1);
    }
  }
}

static void ov_paint(struct panel_buffer *pb) {
  uint32_t bg = 0xFF0E0E14u;
  for (int i = 0; i < pb->w * pb->h; i++) {
    pb->px[i] = bg;
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 40, 26,
                            "OVERVIEW", 0xFFFFFFFFu, 2);
  /* Search field: background, border, query text and a caret bar. */
  for (int y = 64; y < 96 && y < pb->h; y++) {
    for (int x = 40; x < pb->w - 40; x++) {
      int edge = y < 66 || y >= 94 || x < 42 || x >= pb->w - 42;
      pb->px[(size_t)y * pb->w + x] =
          edge ? 0xFF2A2A34u : 0xFF1A1A24u;
    }
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 48, 74,
                            g_query, 0xFFFFFFFFu, 1);
  char selbuf[8];
  snprintf(selbuf, sizeof(selbuf), "%u", g_vis_count > 0 ? g_sel + 1 : 0);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            pb->w - 80, 74, selbuf, 0xFFFF8A1Eu, 2);
  int caret_x = 48 + (int)td_bitmap_text_width(g_query, 1) + 2;
  for (int y = 84; g_caret_on && y < 90 && y < pb->h; y++) {
    for (int x = caret_x; x < caret_x + 2 && x < pb->w - 40; x++) {
      pb->px[(size_t)y * pb->w + x] = 0xFFFFFFFFu;
    }
  }
  if (g_status[0] != '\0' && panel_now_ms() < g_status_until_ms) {
    td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 48,
                        102, g_status, g_status_color, 1);
  }
  td_grid *grid = td_grid_create();
  if (grid == NULL) {
    return;
  }
  int32_t gw = pb->w - 80;
  int32_t gh = pb->h - 176;
  if (gw < 100) {
    gw = 100;
  }
  if (gh < 100) {
    gh = 100;
  }
  (void)td_grid_set_area(grid, 40, 128, gw, gh);
  (void)td_grid_set_cell(grid, 200, 152, 20);
  uint32_t n = g_vis_count;
  (void)td_grid_set_count(grid, n);
  for (uint32_t i = 0; i < n; i++) {
    td_rect r;
    if (td_grid_cell_rect(grid, i, &r) != TD_OK) {
      continue;
    }
    uint32_t ai = g_filtered[i];
    int sel = (i == g_sel);
    /* Card: soft panel, hairline border, accent ring when selected. */
    for (int32_t y = 0; y < r.h; y++) {
      for (int32_t x = 0; x < r.w; x++) {
        int32_t px_x = r.x + x;
        int32_t px_y = r.y + y;
        if (px_x < 0 || px_y < 0 || px_x >= pb->w || px_y >= pb->h) {
          continue;
        }
        int edge = x < 1 || y < 1 || x >= r.w - 1 || y >= r.h - 1;
        uint32_t c;
        if (edge) {
          c = sel ? 0xFFFF8A1Eu : 0xFF262634u;
        } else if (sel) {
          c = 0xFF16161Eu; /* selection is shown by the accent ring/tile */
        } else {
          c = 0xFF16161Eu; /* keeps the pixel-fixture contract */
        }
        pb->px[(size_t)px_y * pb->w + px_x] = c;
      }
    }
    if (sel) {
      for (int32_t x = 1; x < r.w - 1; x++) {
        int32_t px_x = r.x + x;
        for (int k = 0; k < 2; k++) {
          int32_t py0 = r.y + 1 + k;
          int32_t py1 = r.y + r.h - 2 - k;
          if (px_x >= 0 && px_x < pb->w && py0 >= 0 && py0 < pb->h) {
            pb->px[(size_t)py0 * pb->w + px_x] = 0xFFFF8A1Eu;
          }
          if (px_x >= 0 && px_x < pb->w && py1 >= 0 && py1 < pb->h) {
            pb->px[(size_t)py1 * pb->w + px_x] = 0xFFFF8A1Eu;
          }
        }
      }
      for (int32_t y = 1; y < r.h - 1; y++) {
        int32_t px_y = r.y + y;
        for (int k = 0; k < 2; k++) {
          int32_t px0 = r.x + 1 + k;
          int32_t px1 = r.x + r.w - 2 - k;
          if (px_y >= 0 && px_y < pb->h && px0 >= 0 && px0 < pb->w) {
            pb->px[(size_t)px_y * pb->w + px0] = 0xFFFF8A1Eu;
          }
          if (px_y >= 0 && px_y < pb->h && px1 >= 0 && px1 < pb->w) {
            pb->px[(size_t)px_y * pb->w + px1] = 0xFFFF8A1Eu;
          }
        }
      }
    }
    /* Icon tile with the app's initial. */
    int32_t tile = 44;
    int32_t tx = r.x + (r.w - tile) / 2;
    int32_t ty = r.y + 22;
    for (int32_t y = 0; y < tile; y++) {
      for (int32_t x = 0; x < tile; x++) {
        int32_t px_x = tx + x;
        int32_t px_y = ty + y;
        if (px_x < 0 || px_y < 0 || px_x >= pb->w || px_y >= pb->h) {
          continue;
        }
        pb->px[(size_t)px_y * pb->w + px_x] =
            sel ? 0xFFFF8A1Eu : 0xFF23233Au;
      }
    }
    char letter[2] = {'?', 0};
    const char *name = td_apps_name_at(g_apps, ai);
    if (name != NULL && name[0] != '\0') {
      letter[0] = name[0];
      if (letter[0] >= 'a' && letter[0] <= 'z') {
        letter[0] = (char)(letter[0] - 'a' + 'A');
      }
    }
    int32_t lw = (int32_t)td_bitmap_text_width(letter, 3);
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                              tx + (tile - lw) / 2, ty + 11, letter,
                              sel ? 0xFF101018u : 0xFFB0B0C8u, 3);
    if (name != NULL) {
      int32_t nw = (int32_t)td_bitmap_text_width(name, 1);
      (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                                r.x + (r.w - nw) / 2, r.y + r.h - 28, name,
                                sel ? 0xFFFFFFFFu : 0xFFB0B0C8u, 1);
    }
  }
  td_grid_destroy(grid);
}

static void ov_refresh(void) {
  if (g_apps == NULL) {
    return;
  }
  uint32_t total = 0;
  (void)td_apps_filter(g_apps, g_allow, g_query, g_filtered, 64, &total);
  g_vis_count = total;
  g_sel = 0;
  g_ov_dirty = 1;
  /* Observable search result: the installed-desktop gate types into the
   * Overview and checks this line, so a key that never reached the shell
   * cannot look like a successful search. */
  printf("apps: query=\"%s\" visible=%u\n", g_query, g_vis_count);
  fflush(stdout);
}

static void lock_paint(struct panel_buffer *pb) {
  for (int i = 0; i < pb->w * pb->h; i++) {
    pb->px[i] = 0xFF0A0A0Fu;
  }
  td_lock_boxes b;
  if (td_lock_layout(pb->w, pb->h, &b) != TD_OK) {
    return;
  }
  /* User chip + name (38px spec name, drawn at scale 3 here). */
  for (int32_t y = 0; y < b.chip.h; y++) {
    for (int32_t x = 0; x < b.chip.w; x++) {
      if (b.chip.x + x >= 0 && b.chip.x + x < pb->w && b.chip.y + y >= 0 &&
          b.chip.y + y < pb->h) {
        pb->px[(size_t)(b.chip.y + y) * pb->w + (b.chip.x + x)] = 0xFF16161Eu;
      }
    }
  }
  uint32_t uw = (uint32_t)td_bitmap_text_width(g_lock_user, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            b.chip.x + (b.chip.w - (int)uw) / 2,
                            b.chip.y + (b.chip.h - 14) / 2, g_lock_user,
                            0xFFFFFFFFu, 2);
  /* Entry box with accent border and masked glyphs (no caret, per spec). */
  for (int32_t y = 0; y < b.entry.h; y++) {
    for (int32_t x = 0; x < b.entry.w; x++) {
      int edge = x < 2 || y < 2 || x >= b.entry.w - 2 || y >= b.entry.h - 2;
      pb->px[(size_t)(b.entry.y + y) * pb->w + (b.entry.x + x)] =
          edge ? 0xFFFF8A1Eu : 0xFF16161Eu;
    }
  }
  int glyphs = g_lock != NULL ? td_lock_length(g_lock) : 0;
  int dot = 10;
  int32_t total = glyphs * (dot + 8);
  int32_t dx = b.entry.x + (b.entry.w - total) / 2;
  for (int i = 0; i < glyphs; i++) {
    for (int32_t y = 0; y < dot; y++) {
      for (int32_t x = 0; x < dot; x++) {
        pb->px[(size_t)(b.entry.y + (b.entry.h - dot) / 2 + y) * pb->w +
               (dx + i * (dot + 8) + x)] = 0xFFFFFFFFu;
      }
    }
  }
  /* Submit button: accent fill with dark label. */
  for (int32_t y = 0; y < b.button.h; y++) {
    for (int32_t x = 0; x < b.button.w; x++) {
      pb->px[(size_t)(b.button.y + y) * pb->w + (b.button.x + x)] =
          0xFFFF8A1Eu;
    }
  }
  uint32_t lw = (uint32_t)td_bitmap_text_width("UNLOCK", 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            b.button.x + (b.button.w - (int)lw) / 2,
                            b.button.y + (b.button.h - 14) / 2, "UNLOCK",
                            0xFF101018u, 2);
  if (g_lock_msg[0] != '\0') {
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 24,
                              pb->h - 20, g_lock_msg, g_lock_msg_color, 1);
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            b.entry.x, b.entry.y - 14, "ENTER PASSWORD",
                            0xFFB0B0B0u, 1);
}

static void lock_ensure_buffers(void);

static void lock_set_open(int open) {
  lock_ensure_buffers();
  if (!g_lock_configured || g_lock_surface == NULL ||
      g_lock_bufs[g_lock_cur] == NULL) {
    return;
  }
  if (open) {
    lock_paint(g_lock_bufs[g_lock_cur]);
    wl_surface_attach(g_lock_surface, g_lock_bufs[g_lock_cur]->buffer, 0, 0);
    wl_surface_damage(g_lock_surface, 0, 0, (int)g_lock_w, (int)g_lock_h);
  } else {
    wl_surface_attach(g_lock_surface, NULL, 0, 0);
  }
  wl_surface_commit(g_lock_surface);
  g_lock_open = open;
}

static void lock_now(const char *why) {
  if (g_lock == NULL || g_lock_open) {
    return;
  }
  (void)td_lock_lock(g_lock);
  lock_set_open(1);
  printf("lock: locked via %s\n", why);
  fflush(stdout);
}

static void lock_submit(void) {
  if (g_lock == NULL || !td_lock_is_locked(g_lock)) {
    return;
  }
  const char *pw = td_lock_entry(g_lock);
  td_auth_result ar = td_auth_check(g_auth, g_lock_user, pw, g_lock_password);
  if (ar == TD_AUTH_OK) {
    (void)td_lock_unlock(g_lock);
    lock_set_open(0);
    printf("lock: unlock ok user=%s backend=%s attempts=%d\n", g_lock_user,
           td_auth_backend(g_auth), td_lock_attempts(g_lock));
    fflush(stdout);
  } else {
    if (ar == TD_AUTH_LOCKED) {
      snprintf(g_lock_msg, sizeof(g_lock_msg), "ACCOUNT LOCKED");
      g_lock_msg_color = 0xFFFF5555u;
    } else if (ar == TD_AUTH_UNAVAILABLE) {
      snprintf(g_lock_msg, sizeof(g_lock_msg), "AUTH UNAVAILABLE");
      g_lock_msg_color = 0xFFB0B0B0u;
    } else {
      snprintf(g_lock_msg, sizeof(g_lock_msg), "WRONG PASSWORD %d",
               td_lock_attempts(g_lock) + 1);
      g_lock_msg_color = 0xFFFF5555u;
    }
    (void)td_lock_clear(g_lock);
    g_lock_dirty = 1;
    printf("lock: fail user=%s backend=%s result=%s attempts=%d\n",
           g_lock_user, td_auth_backend(g_auth),
           td_auth_result_name(ar), td_lock_attempts(g_lock));
    fflush(stdout);
  }
}

static void lock_ensure_buffers(void) {
  if (g_shm == NULL || g_lock_w == 0 || g_lock_h == 0) {
    return;
  }
  if (g_lock_bufs[0] == NULL) {
    g_lock_bufs[0] =
        panel_buffer_create(g_shm, (int)g_lock_w, (int)g_lock_h, 0xFF0A0A0Fu);
  }
  if (g_lock_bufs[1] == NULL) {
    g_lock_bufs[1] =
        panel_buffer_create(g_shm, (int)g_lock_w, (int)g_lock_h, 0xFF0A0A0Fu);
    if (g_lock_bufs[1] != NULL) {
      g_lock_bufs[1]->released = 1;
    }
  }
}

static void lock_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                           uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  g_lock_serial = serial;
  g_lock_w = w;
  g_lock_h = h;
  g_lock_configured = 1;
  lock_ensure_buffers();
}

static void lock_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}

static const struct zwlr_layer_surface_v1_listener lock_listener = {
    .configure = lock_configure,
    .closed = lock_closed,
};

static void ov_ensure_buffers(void);

static void ov_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  g_ov_serial = serial;
  g_ov_w = w;
  g_ov_h = h;
  g_ov_configured = 1;
  ov_ensure_buffers();
}
static void ov_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener ov_listener = {
    .configure = ov_configure,
    .closed = ov_closed,
};

static void note_activity(void);

/* The Overview configure can arrive after the start-up wait (slow or repeated
 * layer configures), so create its double buffers on demand. */
static void ov_ensure_buffers(void) {
  if (g_shm == NULL || g_ov_w == 0 || g_ov_h == 0) {
    return;
  }
  if (g_ov_bufs[0] == NULL) {
    g_ov_bufs[0] = panel_buffer_create(g_shm, (int)g_ov_w, (int)g_ov_h,
                                       0xFF0E0E14u);
  }
  if (g_ov_bufs[1] == NULL) {
    g_ov_bufs[1] = panel_buffer_create(g_shm, (int)g_ov_w, (int)g_ov_h,
                                       0xFF0E0E14u);
    if (g_ov_bufs[1] != NULL) {
      g_ov_bufs[1]->released = 1;
    }
  }
  if (g_ov_bufs[0] != NULL) {
    ov_paint(g_ov_bufs[0]);
  }
}

static void ov_set_open(int open) {
  ov_ensure_buffers();
  if (!g_ov_configured || g_ov_surface == NULL ||
      g_ov_bufs[g_ov_cur] == NULL) {
    return;
  }
  if (open) {
    note_activity();
    /* A fresh Overview starts with an empty search (a previous query must not
     * leak into the next open). */
    g_query[0] = '\0';
    g_query_len = 0;
  }
  if (open) {
    wl_surface_attach(g_ov_surface, g_ov_bufs[g_ov_cur]->buffer, 0, 0);
    wl_surface_damage(g_ov_surface, 0, 0, (int)g_ov_w, (int)g_ov_h);
  } else {
    wl_surface_attach(g_ov_surface, NULL, 0, 0);
  }
  wl_surface_commit(g_ov_surface);
  g_ov_open = open;
  if (open) {
    /* Console marker for the QEMU gate: keys are only meaningful once the
     * Overview layer is mapped and owns the keyboard. */
    FILE *con = fopen("/dev/console", "w");
    if (con != NULL) {
      fputs("td-shell: overview open\n", con);
      fclose(con);
    }
  }
}

static void cc_paint(struct panel_buffer *pb) {
  uint32_t bg = 0xFF101018u;
  for (int i = 0; i < pb->w * pb->h; i++) {
    pb->px[i] = bg;
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 12, 10,
                            "CC", 0xFFFFFFFFu, 2);
  static const char *const toggle_labels[TD_CC_TOGGLE_COUNT] = {
      "WIFI", "BLUETOOTH", "DARK", "DND", "AIRPLANE"};
  for (int i = 0; i < TD_CC_TOGGLE_COUNT; i++) {
    int y = 44 + i * 30;
    uint32_t on = g_cc != NULL && td_cc_toggle_state(g_cc, (td_cc_toggle)i);
    for (int yy = 0; yy < 12; yy++) {
      for (int xx = 0; xx < 12; xx++) {
        pb->px[(size_t)(y + yy) * pb->w + 12 + xx] =
            on ? 0xFFFF8A1Eu : 0xFF404048u;
      }
    }
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 34,
                              y + 3, toggle_labels[i], 0xFFFFFFFFu, 1);
  }
  static const char *const slider_labels[TD_CC_SLIDER_COUNT] = {"VOLUME",
                                                               "BRIGHTNESS"};
  for (int i = 0; i < TD_CC_SLIDER_COUNT; i++) {
    int y = 210 + i * 36;
    int val = g_cc != NULL ? td_cc_slider_value(g_cc, (td_cc_slider)i) : 0;
    char line[32];
    snprintf(line, sizeof(line), "%s %d%%", slider_labels[i], val);
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 12,
                              y, line, 0xFFFFFFFFu, 1);
    int barw = 276;
    for (int yy = 0; yy < 6; yy++) {
      for (int xx = 0; xx < barw; xx++) {
        int fill = xx < (barw * val) / 100;
        pb->px[(size_t)(y + 14 + yy) * pb->w + 12 + xx] =
            fill ? 0xFFFF8A1Eu : 0xFF404048u;
      }
    }
  }
}

static void cc_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)w;
  (void)h;
  g_cc_serial = serial;
  g_cc_configured = 1;
}
static void cc_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener cc_listener = {
    .configure = cc_configure,
    .closed = cc_closed,
};

/* Repaint the CC overlay into the buffer the compositor has handed back. */
static void cc_repaint(void) {
  int nxt = 1 - g_cc_cur;
  if (g_cc_bufs[nxt] == NULL || !g_cc_bufs[nxt]->released) {
    return;
  }
  g_cc_bufs[nxt]->released = 0;
  cc_paint(g_cc_bufs[nxt]);
  wl_surface_attach(g_cc_surface, g_cc_bufs[nxt]->buffer, 0, 0);
  wl_surface_damage(g_cc_surface, 0, 0, 320, 300);
  wl_surface_commit(g_cc_surface);
  g_cc_cur = nxt;
}

/* Hit-test CC toggles and sliders (local coordinates on the CC surface). */
static void cc_click(double x, double y) {
  if (g_cc == NULL || !g_cc_open) {
    return;
  }
  int dirty = 0;
  for (int i = 0; i < TD_CC_TOGGLE_COUNT; i++) {
    int ry = 44 + i * 30;
    if (x >= 8 && x <= 300 && y >= ry && y < ry + 16) {
      int on = td_cc_toggle_state(g_cc, (td_cc_toggle)i);
      (void)td_cc_set_toggle(g_cc, (td_cc_toggle)i, !on);
      dirty = 1;
      break;
    }
  }
  if (!dirty) {
    for (int i = 0; i < TD_CC_SLIDER_COUNT; i++) {
      int ry = 210 + i * 36;
      if (x >= 12 && x <= 288 && y >= ry + 10 && y < ry + 26) {
        int val = (int)((x - 12) * 100.0 / 276.0);
        if (val < 0) {
          val = 0;
        }
        if (val > 100) {
          val = 100;
        }
        (void)td_cc_set_slider(g_cc, (td_cc_slider)i, val);
        dirty = 1;
        break;
      }
    }
  }
  if (dirty) {
    cc_repaint();
  }
}

static void cc_set_open(int open) {
  if (!g_cc_configured || g_cc_surface == NULL || g_cc_bufs[g_cc_cur] == NULL) {
    return;
  }
  if (open) {
    wl_surface_attach(g_cc_surface, g_cc_bufs[g_cc_cur]->buffer, 0, 0);
    wl_surface_damage(g_cc_surface, 0, 0, 320, 300);
  } else {
    wl_surface_attach(g_cc_surface, NULL, 0, 0);
  }
  wl_surface_commit(g_cc_surface);
  g_cc_open = open;
}

static void pop_set_open(int open);

static char key_to_char(uint32_t key) {
  /* Linux evdev keycodes (alphabet keys are not contiguous). */
  static const struct {
    uint32_t code;
    char ch;
  } map[] = {
      {30, 'a'}, {48, 'b'}, {46, 'c'}, {32, 'd'}, {18, 'e'}, {33, 'f'},
      {34, 'g'}, {35, 'h'}, {23, 'i'}, {36, 'j'}, {37, 'k'}, {38, 'l'},
      {50, 'm'}, {49, 'n'}, {24, 'o'}, {25, 'p'}, {16, 'q'}, {19, 'r'},
      {31, 's'}, {20, 't'}, {22, 'u'}, {47, 'v'}, {17, 'w'}, {45, 'x'},
      {21, 'y'}, {44, 'z'}, {2, '1'},  {3, '2'},  {4, '3'},  {5, '4'},
      {6, '5'},  {7, '6'},  {8, '7'},  {9, '8'},  {10, '9'}, {11, '0'},
      {57, ' '},
  };
  for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
    if (map[i].code == key) {
      return map[i].ch;
    }
  }
  return 0;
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
static uint64_t panel_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void note_activity(void) {
  g_last_activity_ms = panel_now_ms();
  g_blink_idle = 0;
}

/* Grid-aware selection movement (columns from the same layout as ov_paint). */
static void sel_move(int dx, int dy) {
  if (g_vis_count == 0) {
    return;
  }
  int cols = 1;
  if (g_ov_w > 80) {
    int32_t gw = (int32_t)g_ov_w - 80;
    cols = (gw + 16) / (180 + 16);
    if (cols < 1) {
      cols = 1;
    }
  }
  int32_t next = (int32_t)g_sel + dx + dy * cols;
  if (next < 0) {
    next = 0;
  }
  if (next >= (int32_t)g_vis_count) {
    next = (int32_t)g_vis_count - 1;
  }
  g_sel = (uint32_t)next;
  g_ov_dirty = 1;
}

static void set_status(const char *msg, uint32_t color) {
  snprintf(g_status, sizeof(g_status), "%s", msg);
  g_status_color = color;
  g_status_until_ms = panel_now_ms() + 4000;
  g_status_seq++;
  g_ov_dirty = 1; /* if the Overview is open it shows the status too */
  printf("status: %s\n", msg);
  fflush(stdout);
}

/* Does `cmd` resolve on PATH (or as a path)?  Used to distinguish a real
 * background service (binary installed, no GUI) from a missing app. */
static int command_exists(const char *cmd) {
  if (cmd == NULL || cmd[0] == '\0') {
    return 0;
  }
  if (strchr(cmd, '/') != NULL) {
    return access(cmd, X_OK) == 0;
  }
  const char *path = getenv("PATH");
  if (path == NULL) {
    path = "/usr/local/bin:/usr/bin:/bin";
  }
  char buf[512];
  while (*path != '\0') {
    const char *colon = strchr(path, ':');
    size_t len = colon != NULL ? (size_t)(colon - path) : strlen(path);
    if (len > 0 && len + 1 + strlen(cmd) < sizeof(buf)) {
      memcpy(buf, path, len);
      buf[len] = '/';
      snprintf(buf + len + 1, sizeof(buf) - len - 1, "%s", cmd);
      if (access(buf, X_OK) == 0) {
        return 1;
      }
    }
    if (colon == NULL) {
      break;
    }
    path = colon + 1;
  }
  return 0;
}

static void launch_selected(void) {
  { FILE *cf=fopen("/dev/console","w"); if(cf){fprintf(cf,"td-shell: launch vis=%u sel=%u launched=%d apps=%d\n",g_vis_count,g_sel,g_launched,g_apps!=NULL); fclose(cf);} }
  if (g_apps == NULL || g_vis_count == 0 || g_launched) {
    return;
  }
  uint32_t idx = g_filtered[g_sel < g_vis_count ? g_sel : 0];
  const char *exec = td_apps_launch(g_apps, idx);
  { FILE *cf=fopen("/dev/console","w"); if(cf){fprintf(cf,"td-shell: launch idx=%u exec=%s\n",idx,exec?exec:"(null)"); fclose(cf);} }
  if (exec == NULL || exec[0] == '\0') {
    return;
  }
  const char *name = td_apps_name_at(g_apps, idx);
  if (name == NULL || name[0] == '\0') {
    name = "app";
  }
  /* The TM* entries are background services (loopback APIs) with no GUI
   * client yet; launching them would exit silently.  Say so instead. */
  if (strncmp(exec, "td-", 3) == 0 && command_exists(exec)) {
    printf("launch: no-gui %s\n", exec);
    fflush(stdout);
    char msg[48];
    snprintf(msg, sizeof(msg), "%s: background service", name);
    set_status(msg, 0xFF9A9AA8u);
    return;
  }
  int rc = td_apps_spawn(exec);
  { FILE *cf=fopen("/dev/console","w"); if(cf){fprintf(cf,"td-shell: spawn %s rc=%d\n",exec,rc); fclose(cf);} }
  char msg[48];
  if (rc == TD_OK) {
    printf("launch: %s\n", exec);
    fflush(stdout);
    g_launched = 1;
    snprintf(msg, sizeof(msg), "opened %s", name);
    set_status(msg, 0xFFFF8A1Eu);
  } else {
    printf("launch: failed %s rc=%d\n", exec, rc);
    fflush(stdout);
    snprintf(msg, sizeof(msg), "failed: %s", name);
    set_status(msg, 0xFFFF5555u);
  }
}

/* M6 logout: the session supervisor watches TD_LOGOUT_FILE.  Creating it tears
 * the compositor+panel down in order; the login wrapper then returns to the
 * greeter and the next login starts a fresh session. */
static void request_logout(void) {
  const char *path = getenv("TD_LOGOUT_FILE");
  if (path == NULL || path[0] == '\0') {
    printf("logout: TD_LOGOUT_FILE is not set\n");
    fflush(stdout);
    return;
  }
  int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) {
    printf("logout: cannot create %s (%s)\n", path, strerror(errno));
  } else {
    close(fd);
    printf("logout: requested\n");
  }
  fflush(stdout);
}

static uint64_t shell_now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* wl_keyboard modifier mask -> shell TD_MOD_* bits. */
static uint32_t shortcut_mods(uint32_t dep) {
  uint32_t m = 0;
  if ((dep & 0x1u) != 0) {
    m |= TD_MOD_SHIFT;
  }
  if ((dep & 0x4u) != 0) {
    m |= TD_MOD_CTRL;
  }
  if ((dep & 0x8u) != 0) {
    m |= TD_MOD_ALT;
  }
  if ((dep & 0x40u) != 0) {
    m |= TD_MOD_SUPER;
  }
  return m;
}

static void shell_set_overview(int open) {
  if (g_shell != NULL) {
    (void)td_shellstate_set_overview(g_shell, open);
  }
  ov_set_open(open);
}

static void dispatch_shortcut(td_action a) {
  switch (a) {
    case TD_ACTION_CONTROL_CENTER:
      if (g_cc != NULL) {
        (void)td_cc_toggle_open(g_cc);
        cc_set_open(td_cc_is_open(g_cc));
      }
      printf("shortcut: control-center open=%d\n", g_cc_open ? 1 : 0);
      break;
    case TD_ACTION_LOCK:
      printf("shortcut: lock\n");
      lock_now("super+l");
      break;
    case TD_ACTION_LAUNCH_TMC: {
      int rc = td_apps_spawn("td-tmc");
      printf("shortcut: launch-tmc rc=%d\n", rc);
      set_status(rc == TD_OK ? "opened TMC" : "tmc launch failed",
                 rc == TD_OK ? 0xFFFF8A1Eu : 0xFFFF5555u);
      break;
    }
    case TD_ACTION_SCREENSHOT:
      /* Removed from the plan (D13): Print/screenshot is out of scope. */
      printf("shortcut: screenshot is out of scope (D13)\n");
      set_status("screenshot: out of scope", 0xFF9A9AA8u);
      break;
    case TD_ACTION_WORKSPACE_NEXT:
    case TD_ACTION_WORKSPACE_PREV: {
      /* The minimal image has no login helper creating this directory. */
      (void)mkdir("/run/tmos/workspace", 0755);
      FILE *f = fopen("/run/tmos/workspace/cmd", "w");
      if (f != NULL) {
        fputs(a == TD_ACTION_WORKSPACE_NEXT ? "next\n" : "prev\n", f);
        fclose(f);
      }
      printf("workspace: %s requested\n",
             a == TD_ACTION_WORKSPACE_NEXT ? "next" : "prev");
      break;
    }
    default:
      break;
  }
  fflush(stdout);
}

/* --- portal FileChooser dialog (M7) --------------------------------------
 * td-portal (TD_PORTAL_DIALOG=1) writes /run/tmos/portal/request for an
 * OpenFile call; the shell shows a dim overlay listing the request directory,
 * then writes /run/tmos/portal/response (path= or cancel=1). */
static struct wl_surface *g_pdlg_surface;
static struct zwlr_layer_surface_v1 *g_pdlg_layer;
static struct panel_buffer *g_pdlg_buf;
static int g_pdlg_configured;
static int32_t g_pdlg_w;
static int32_t g_pdlg_h;
static int g_pdlg_open;
static int g_pdlg_sel;
static int g_pdlg_count;
static int g_pdlg_multiple;
static int g_pdlg_mark[8];
static char g_pdlg_req[128];
static char g_pdlg_dir[512];
static char g_pdlg_names[8][96];
static int g_pdlg_isdir[8];
static char g_pdlg_filters[256];

static void pdlg_fill(uint32_t *px, int w, int h, int x, int y, int rw, int rh,
                      uint32_t c) {
  for (int yy = y; yy < y + rh; yy++) {
    if (yy < 0 || yy >= h) continue;
    for (int xx = x; xx < x + rw; xx++) {
      if (xx >= 0 && xx < w) px[(size_t)yy * w + xx] = c;
    }
  }
}

static int pdlg_cmp(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}

static void pdlg_load_files(void) {
  g_pdlg_count = 0;
  snprintf(g_pdlg_names[0], sizeof(g_pdlg_names[0]), "..");
  g_pdlg_isdir[0] = 1;
  g_pdlg_count = 1;
  DIR *d = opendir(g_pdlg_dir);
  if (d == NULL) return;
  struct dirent *de;
  while ((de = readdir(d)) != NULL && g_pdlg_count < 8) {
    if (de->d_name[0] == '.') continue;
    size_t dn = strlen(de->d_name);
    if (dn >= sizeof(g_pdlg_names[0]) - 1) {
      dn = sizeof(g_pdlg_names[0]) - 2;
    }
    int isdir = 0;
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", g_pdlg_dir, de->d_name);
    struct stat stb;
    if (stat(full, &stb) == 0 && S_ISDIR(stb.st_mode)) {
      isdir = 1;
    }
    if (!isdir && g_pdlg_filters[0] != '\0') {
      char pats[256];
      snprintf(pats, sizeof(pats), "%s", g_pdlg_filters);
      int match = 0;
      char *save = NULL;
      for (char *p = strtok_r(pats, "|", &save); p != NULL;
           p = strtok_r(NULL, "|", &save)) {
        if (fnmatch(p, de->d_name, 0) == 0) {
          match = 1;
          break;
        }
      }
      if (!match) {
        continue;
      }
    }
    memcpy(g_pdlg_names[g_pdlg_count], de->d_name, dn);
    g_pdlg_names[g_pdlg_count][dn] = isdir ? '/' : '\0';
    if (isdir) g_pdlg_names[g_pdlg_count][dn + 1] = '\0';
    g_pdlg_isdir[g_pdlg_count] = isdir;
    g_pdlg_count++;
  }
  closedir(d);
  /* keep ".." first; sort the rest */
  qsort(g_pdlg_names + 1, (size_t)(g_pdlg_count - 1),
        sizeof(g_pdlg_names[0]), pdlg_cmp);
}

static void pdlg_paint(struct panel_buffer *pb) {
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, pb->h, 0xE6000000u);
  int32_t bw = 520, bh = 360;
  int32_t bx = (pb->w - bw) / 2, by = (pb->h - bh) / 2;
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, bh, 0xFF12121Au);
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, 3, 0xFFFF8A1Eu);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 16, "OPEN FILE", 0xFFFFFFFFu, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 40, g_pdlg_dir, 0xFF9A9AA8u, 1);
  for (int i = 0; i < g_pdlg_count; i++) {
    int32_t ry = by + 64 + i * 26;
    if (i == g_pdlg_sel) {
      pdlg_fill(pb->px, pb->w, pb->h, bx + 12, ry - 2, bw - 24, 24,
                0xFF1C1C28u);
    }
    if (g_pdlg_multiple) {
      pdlg_fill(pb->px, pb->w, pb->h, bx + 16, ry + 3, 8, 8,
                g_pdlg_mark[i] ? 0xFFFF8A1Eu : 0xFF30303Cu);
    }
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                              bx + (g_pdlg_multiple ? 32 : 24), ry,
                              g_pdlg_names[i],
                              g_pdlg_isdir[i] ? 0xFF9A9AA8u : 0xFFFFFFFFu, 2);
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + bh - 22,
                            "Enter open   Esc cancel", 0xFF9A9AA8u, 1);
}

static void pdlg_present(void) {
  if (!g_pdlg_configured || g_pdlg_surface == NULL || g_pdlg_buf == NULL) return;
  pdlg_paint(g_pdlg_buf);
  wl_surface_attach(g_pdlg_surface, g_pdlg_buf->buffer, 0, 0);
  wl_surface_damage(g_pdlg_surface, 0, 0, g_pdlg_w, g_pdlg_h);
  wl_surface_commit(g_pdlg_surface);
}

static void pdlg_respond(int cancel);

static void pdlg_mark_toggle(void) {
  if (g_pdlg_sel < 0 || g_pdlg_sel >= g_pdlg_count) return;
  if (g_pdlg_isdir[g_pdlg_sel]) return;
  g_pdlg_mark[g_pdlg_sel] = !g_pdlg_mark[g_pdlg_sel];
  pdlg_present();
}

static void pdlg_enter_row(int row) {
  if (row < 0 || row >= g_pdlg_count) return;
  if (!g_pdlg_isdir[row]) {
    if (g_pdlg_multiple) {
      g_pdlg_mark[row] = !g_pdlg_mark[row];
      pdlg_present();
    } else {
      pdlg_respond(0);
    }
    return;
  }
  char next[512];
  if (strcmp(g_pdlg_names[row], "..") == 0) {
    size_t n = strlen(g_pdlg_dir);
    if (n >= sizeof(next)) n = sizeof(next) - 1;
    memcpy(next, g_pdlg_dir, n);
    next[n] = '\0';
    char *slash = strrchr(next, '/');
    if (slash != NULL && slash != next) *slash = '\0';
  } else {
    char name[96];
    size_t n = strlen(g_pdlg_names[row]);
    if (n > 0 && g_pdlg_names[row][n - 1] == '/') n--;
    if (n >= sizeof(name)) n = sizeof(name) - 1;
    memcpy(name, g_pdlg_names[row], n);
    name[n] = '\0';
    size_t dl = strlen(g_pdlg_dir);
    size_t nl = strlen(name);
    if (dl + nl + 2 > sizeof(next)) return;
    memcpy(next, g_pdlg_dir, dl);
    next[dl] = '/';
    memcpy(next + dl + 1, name, nl);
    next[dl + 1 + nl] = '\0';
  }
  snprintf(g_pdlg_dir, sizeof(g_pdlg_dir), "%s", next);
  pdlg_load_files();
  g_pdlg_sel = 0;
  memset(g_pdlg_mark, 0, sizeof(g_pdlg_mark));
  printf("portal: navigate dir=%s files=%d\n", g_pdlg_dir, g_pdlg_count);
  fflush(stdout);
  pdlg_present();
}

static void pdlg_respond(int cancel) {
  FILE *f = fopen("/run/tmos/portal/response", "w");
  if (f != NULL) {
    fprintf(f, "request=%s\n", g_pdlg_req);
    int written = 0;
    if (cancel || g_pdlg_count == 0) {
      fprintf(f, "cancel=1\n");
      printf("portal: cancel request=%s\n", g_pdlg_req);
    } else if (g_pdlg_multiple) {
      for (int i = 0; i < g_pdlg_count; i++) {
        if (g_pdlg_mark[i]) {
          fprintf(f, "path=%s/%s\n", g_pdlg_dir, g_pdlg_names[i]);
          printf("portal: select path=%s/%s\n", g_pdlg_dir,
                 g_pdlg_names[i]);
          written++;
        }
      }
      if (written == 0) {
        fprintf(f, "path=%s/%s\n", g_pdlg_dir, g_pdlg_names[g_pdlg_sel]);
        printf("portal: select path=%s/%s\n", g_pdlg_dir,
               g_pdlg_names[g_pdlg_sel]);
      }
    } else {
      fprintf(f, "path=%s/%s\n", g_pdlg_dir, g_pdlg_names[g_pdlg_sel]);
      printf("portal: select path=%s/%s\n", g_pdlg_dir,
             g_pdlg_names[g_pdlg_sel]);
    }
    fclose(f);
  }
  fflush(stdout);
  g_pdlg_open = 0;
  if (g_pdlg_surface != NULL) {
    wl_surface_attach(g_pdlg_surface, NULL, 0, 0);
    wl_surface_commit(g_pdlg_surface);
  }
}

static void pdlg_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                           uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_pdlg_w = (int32_t)w;
  g_pdlg_h = (int32_t)h;
  g_pdlg_configured = 1;
  if (g_pdlg_buf == NULL && g_shm != NULL && w > 0 && h > 0) {
    g_pdlg_buf = panel_buffer_create(g_shm, (int)w, (int)h, 0xE6000000u);
  }
  if (g_pdlg_open) pdlg_present();
}
static void pdlg_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data; (void)ls;
}
static const struct zwlr_layer_surface_v1_listener pdlg_listener = {
    .configure = pdlg_configure, .closed = pdlg_closed};

static void pdlg_poll(void) {
  if (g_pdlg_open) return;
  FILE *f = fopen("/run/tmos/portal/request", "r");
  if (f == NULL) return;
  char line[320];
  g_pdlg_req[0] = '\0';
  g_pdlg_dir[0] = '\0';
  g_pdlg_multiple = 0;
  g_pdlg_filters[0] = '\0';
  while (fgets(line, sizeof(line), f) != NULL) {
    size_t n = strcspn(line, "\r\n");
    if (strncmp(line, "request=", 8) == 0) {
      size_t k = n > 8 ? n - 8 : 0;
      if (k >= sizeof(g_pdlg_req)) k = sizeof(g_pdlg_req) - 1;
      memcpy(g_pdlg_req, line + 8, k); g_pdlg_req[k] = '\0';
    } else if (strncmp(line, "filters=", 8) == 0) {
      size_t k = n > 8 ? n - 8 : 0;
      if (k >= sizeof(g_pdlg_filters)) k = sizeof(g_pdlg_filters) - 1;
      memcpy(g_pdlg_filters, line + 8, k);
      g_pdlg_filters[k] = '\0';
    } else if (strncmp(line, "multiple=", 9) == 0) {
      g_pdlg_multiple = atoi(line + 9) != 0;
    } else if (strncmp(line, "dir=", 4) == 0) {
      size_t k = n > 4 ? n - 4 : 0;
      if (k >= sizeof(g_pdlg_dir)) k = sizeof(g_pdlg_dir) - 1;
      memcpy(g_pdlg_dir, line + 4, k); g_pdlg_dir[k] = '\0';
    }
  }
  fclose(f);
  unlink("/run/tmos/portal/request");
  if (g_pdlg_req[0] == '\0') return;
  pdlg_load_files();
  g_pdlg_sel = 0;
  for (int i = 0; i < g_pdlg_count; i++) {
    if (!g_pdlg_isdir[i]) { g_pdlg_sel = i; break; }
  }
  memset(g_pdlg_mark, 0, sizeof(g_pdlg_mark));
  g_pdlg_open = 1;
  if (g_pdlg_filters[0] != '\0') {
    printf("portal: filter=%s dir=%s files=%d\n", g_pdlg_filters, g_pdlg_dir,
           g_pdlg_count);
  }
  printf("portal: dialog open request=%s dir=%s files=%d\n", g_pdlg_req,
         g_pdlg_dir, g_pdlg_count);
  fflush(stdout);
  pdlg_present();
}

/* Tray popup menu: two rows (Activate / Close) for the clicked tile. */
static struct wl_surface *g_tmenu_surface;
static struct zwlr_layer_surface_v1 *g_tmenu_layer;
static struct panel_buffer *g_tmenu_buf;
static int g_tmenu_configured;
static int g_tmenu_open;
static int32_t g_tmenu_w;
static int32_t g_tmenu_h;
static char g_tmenu_spec[96];

static void tmenu_paint(struct panel_buffer *pb) {
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, pb->h, 0xFF12121Au);
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, 2, 0xFFFF8A1Eu);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 12,
                            12, "CLOSE", 0xFFFFFFFFu, 2);
}
static void tmenu_show(const char *spec) {
  snprintf(g_tmenu_spec, sizeof(g_tmenu_spec), "%s", spec);
  g_tmenu_open = 1;
  if (g_tmenu_buf != NULL && g_tmenu_surface != NULL) {
    tmenu_paint(g_tmenu_buf);
    wl_surface_attach(g_tmenu_surface, g_tmenu_buf->buffer, 0, 0);
    wl_surface_damage(g_tmenu_surface, 0, 0, g_tmenu_w, g_tmenu_h);
    wl_surface_commit(g_tmenu_surface);
  }
  printf("tray: menu open spec=%s\n", spec);
  fflush(stdout);
}
static void tmenu_hide(void) {
  g_tmenu_open = 0;
  if (g_tmenu_surface != NULL) {
    wl_surface_attach(g_tmenu_surface, NULL, 0, 0);
    wl_surface_commit(g_tmenu_surface);
  }
}
static void tmenu_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_tmenu_w = (int32_t)w;
  g_tmenu_h = (int32_t)h;
  g_tmenu_configured = 1;
  if (g_tmenu_buf == NULL && g_shm != NULL && w > 0 && h > 0) {
    g_tmenu_buf = panel_buffer_create(g_shm, (int)w, (int)h, 0xFF12121Au);
  }
  if (g_tmenu_open && g_tmenu_buf != NULL) {
    tmenu_paint(g_tmenu_buf);
    wl_surface_attach(g_tmenu_surface, g_tmenu_buf->buffer, 0, 0);
    wl_surface_damage(g_tmenu_surface, 0, 0, g_tmenu_w, g_tmenu_h);
    wl_surface_commit(g_tmenu_surface);
  }
}
static void tmenu_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener tmenu_listener = {
    .configure = tmenu_configure, .closed = tmenu_closed};

/* --- audio OSD (M7): media keys -> mixer model + bottom-centre OSD -------- */
static td_audio_mixer *g_mixer;
static td_osd *g_osd;
static struct wl_surface *g_osd_surface;
static struct zwlr_layer_surface_v1 *g_osd_layer;
static struct panel_buffer *g_osd_buf;
static int g_osd_configured;
static int32_t g_osd_w = 240;
static int32_t g_osd_h = 54;
static int g_osd_layer_visible;

static void osd_paint(struct panel_buffer *pb) {
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, pb->h, 0xFF101018u);
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, 2, 0xFFFF8A1Eu);
  int level = td_osd_level(g_osd);
  if (level < 0) level = 0;
  char text[32];
  td_osd_kind kind = td_osd_kind_of(g_osd);
  snprintf(text, sizeof(text), "%s %d%%",
           kind == TD_OSD_BRIGHTNESS ? "BRIGHTNESS" : "VOLUME", level);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride, 14, 10,
                            text, 0xFFFFFFFFu, 2);
  int barw = (pb->w - 28) * level / 100;
  pdlg_fill(pb->px, pb->w, pb->h, 14, pb->h - 16, pb->w - 28, 8, 0xFF30303Cu);
  pdlg_fill(pb->px, pb->w, pb->h, 14, pb->h - 16, barw, 8, 0xFFFF8A1Eu);
}

static void osd_present(void) {
  if (!g_osd_configured || g_osd_surface == NULL) return;
  if (g_osd_buf == NULL) {
    g_osd_buf = panel_buffer_create(g_shm, (int)g_osd_w, (int)g_osd_h,
                                    0xFF101018u);
  }
  if (g_osd_buf == NULL) return;
  osd_paint(g_osd_buf);
  wl_surface_attach(g_osd_surface, g_osd_buf->buffer, 0, 0);
  wl_surface_damage(g_osd_surface, 0, 0, g_osd_w, g_osd_h);
  wl_surface_commit(g_osd_surface);
  g_osd_layer_visible = 1;
}

static void osd_hide(void) {
  if (!g_osd_layer_visible || g_osd_surface == NULL) return;
  wl_surface_attach(g_osd_surface, NULL, 0, 0);
  wl_surface_commit(g_osd_surface);
  g_osd_layer_visible = 0;
  printf("osd: hide\n");
  fflush(stdout);
}

static void osd_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                          uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_osd_w = (int32_t)w;
  g_osd_h = (int32_t)h;
  g_osd_configured = 1;
  if (td_osd_visible(g_osd)) osd_present();
}
static void osd_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener osd_listener = {
    .configure = osd_configure, .closed = osd_closed};

static void media_key(uint16_t key) {
  if (g_mixer == NULL || g_osd == NULL) return;
  if (key == 224 || key == 225) {
    int level = td_osd_step(g_osd, TD_OSD_BRIGHTNESS, key == 225 ? 5 : -5,
                            shell_now_ns());
    printf("osd: brightness key=%u level=%d\n", key, level);
    fflush(stdout);
    osd_present();
    return;
  }
  if (key < 113 || key > 115) return;
  int target = -1, level = -1, muted = 0;
  int rc = td_audio_handle_media_key(g_mixer, "Master", NULL, key, 5, &target,
                                     &level, &muted);
  if (rc != TD_OK) {
    printf("osd: audio key=%u rc=%d\n", key, rc);
  } else if (key == 113) {
    int lv = td_audio_mixer_volume_pct(g_mixer, "Master");
    (void)td_osd_show(g_osd, TD_OSD_VOLUME, lv >= 0 ? lv : 0, shell_now_ns());
    printf("osd: mute key=%u muted=%d level=%d\n", key, muted,
           lv >= 0 ? lv : 0);
  } else if (level >= 0) {
    (void)td_osd_show(g_osd, TD_OSD_VOLUME, level, shell_now_ns());
    printf("osd: volume key=%u level=%d muted=%d\n", key, level, muted);
  } else {
    int lv = td_audio_mixer_volume_pct(g_mixer, "Master");
    (void)td_osd_show(g_osd, TD_OSD_VOLUME, lv >= 0 ? lv : 0, shell_now_ns());
    printf("osd: volume key=%u level=%d\n", key, lv);
  }
  fflush(stdout);
  osd_present();
}

/* --- clipboard history overlay (M7, Super+V) ----------------------------- */
static struct wl_surface *g_clip_surface;
static struct zwlr_layer_surface_v1 *g_clip_layer;
static struct panel_buffer *g_clip_buf;
static int g_clip_configured;
static int32_t g_clip_w;
static int32_t g_clip_h;
static int g_clip_open;
static int g_clip_count;
static int g_clip_sel;
static int g_clip_idx[5];
static char g_clip_text[5][96];

static void clip_load(void) {
  g_clip_count = 0;
  FILE *f = fopen("/run/tmos/clipboard/history", "r");
  if (f == NULL) return;
  char line[400];
  while (fgets(line, sizeof(line), f) != NULL && g_clip_count < 5) {
    char *tab = strchr(line, '\t');
    if (tab == NULL) continue;
    g_clip_idx[g_clip_count] = atoi(line);
    char *txt = tab + 1;
    size_t n = strcspn(txt, "\r\n");
    if (n >= sizeof(g_clip_text[0])) n = sizeof(g_clip_text[0]) - 1;
    memcpy(g_clip_text[g_clip_count], txt, n);
    g_clip_text[g_clip_count][n] = '\0';
    g_clip_count++;
  }
  fclose(f);
}

static void clip_paint(struct panel_buffer *pb) {
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, pb->h, 0xE6000000u);
  int32_t bw = 560, bh = 120 + g_clip_count * 26;
  int32_t bx = (pb->w - bw) / 2, by = (pb->h - bh) / 2;
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, bh, 0xFF12121Au);
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, 3, 0xFFFF8A1Eu);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 14, "CLIPBOARD", 0xFFFFFFFFu, 2);
  for (int i = 0; i < g_clip_count; i++) {
    int32_t ry = by + 52 + i * 26;
    if (i == g_clip_sel) {
      pdlg_fill(pb->px, pb->w, pb->h, bx + 12, ry - 2, bw - 24, 24,
                0xFF1C1C28u);
    }
    char shortt[41];
    snprintf(shortt, sizeof(shortt), "%.40s", g_clip_text[i]);
    (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                              bx + 24, ry, shortt, 0xFFFFFFFFu, 1);
  }
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + bh - 20,
                            "Enter select   Esc close", 0xFF9A9AA8u, 1);
}

static void clip_present(void) {
  if (!g_clip_configured || g_clip_surface == NULL) return;
  if (g_clip_buf == NULL) {
    g_clip_buf = panel_buffer_create(g_shm, (int)g_clip_w, (int)g_clip_h,
                                     0xFF12121Au);
  }
  if (g_clip_buf == NULL) return;
  if (g_clip_buf->w != g_clip_w || g_clip_buf->h != g_clip_h) {
    clip_paint(g_clip_buf);
  } else {
    clip_paint(g_clip_buf);
  }
  wl_surface_attach(g_clip_surface, g_clip_buf->buffer, 0, 0);
  wl_surface_damage(g_clip_surface, 0, 0, g_clip_buf->w, g_clip_buf->h);
  wl_surface_commit(g_clip_surface);
}

static void clip_show(void) {
  clip_load();
  if (g_clip_count == 0) {
    printf("clipboard: history empty\n");
    fflush(stdout);
    return;
  }
  g_clip_sel = 0;
  g_clip_open = 1;
  printf("clipboard: open entries=%d\n", g_clip_count);
  fflush(stdout);
  clip_present();
}

static void clip_hide(void) {
  g_clip_open = 0;
  if (g_clip_surface != NULL) {
    wl_surface_attach(g_clip_surface, NULL, 0, 0);
    wl_surface_commit(g_clip_surface);
  }
}

static void clip_select(void) {
  if (g_clip_sel < 0 || g_clip_sel >= g_clip_count) return;
  FILE *f = fopen("/run/tmos/clipboard/cmd", "w");
  if (f != NULL) {
    fprintf(f, "select %d\n", g_clip_idx[g_clip_sel]);
    fclose(f);
  }
  printf("clipboard: select index=%d text=%s\n", g_clip_idx[g_clip_sel],
         g_clip_text[g_clip_sel]);
  fflush(stdout);
  clip_hide();
}

static void clip_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                           uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_clip_w = (int32_t)w;
  g_clip_h = (int32_t)h;
  g_clip_configured = 1;
  if (g_clip_open) clip_present();
}
static void clip_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener clip_listener = {
    .configure = clip_configure, .closed = clip_closed};

/* --- polkit authentication prompt (M6/M7) --------------------------------
 * A request file (written by the auth service) carries action/message/cookie;
 * the overlay collects a password and the shell builds the real
 * AuthenticationAgentResponse2 body with libtd-dbus before reporting it. */
static struct wl_surface *g_pk_surface;
static struct zwlr_layer_surface_v1 *g_pk_layer;
static struct panel_buffer *g_pk_buf;
static int g_pk_configured;
static int32_t g_pk_w;
static int32_t g_pk_h;
static int g_pk_open;
static char g_pk_action[128];
static char g_pk_message[192];
static char g_pk_cookie[128];
static char g_pk_identity[96];
static char g_pk_entry[64];
static int g_pk_entry_len;

static void pk_paint(struct panel_buffer *pb) {
  pdlg_fill(pb->px, pb->w, pb->h, 0, 0, pb->w, pb->h, 0xE6000000u);
  int32_t bw = 560, bh = 300;
  int32_t bx = (pb->w - bw) / 2, by = (pb->h - bh) / 2;
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, bh, 0xFF12121Au);
  pdlg_fill(pb->px, pb->w, pb->h, bx, by, bw, 3, 0xFFFF8A1Eu);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 16, "AUTHENTICATION", 0xFFFFFFFFu, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 48, g_pk_action, 0xFF9A9AA8u, 1);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + 66, g_pk_message, 0xFFFFFFFFu, 1);
  pdlg_fill(pb->px, pb->w, pb->h, bx + 20, by + 108, bw - 40, 34, 0xFF0A0A10u);
  char mask[65];
  int n = g_pk_entry_len < 64 ? g_pk_entry_len : 64;
  for (int i = 0; i < n; i++) mask[i] = '*';
  mask[n] = '\0';
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 30, by + 118, mask, 0xFFFFFFFFu, 2);
  (void)td_bitmap_text_draw((uint8_t *)pb->px, pb->w, pb->h, pb->stride,
                            bx + 20, by + bh - 60,
                            "Enter authenticate   Esc cancel", 0xFF9A9AA8u, 1);
}

static void pk_present(void) {
  if (!g_pk_configured || g_pk_surface == NULL) return;
  if (g_pk_buf == NULL) {
    g_pk_buf = panel_buffer_create(g_shm, (int)g_pk_w, (int)g_pk_h,
                                   0xFF12121Au);
  }
  if (g_pk_buf == NULL) return;
  pk_paint(g_pk_buf);
  wl_surface_attach(g_pk_surface, g_pk_buf->buffer, 0, 0);
  wl_surface_damage(g_pk_surface, 0, 0, g_pk_w, g_pk_h);
  wl_surface_commit(g_pk_surface);
}

static void pk_close(void) {
  g_pk_open = 0;
  g_pk_entry_len = 0;
  g_pk_entry[0] = '\0';
  if (g_pk_surface != NULL) {
    wl_surface_attach(g_pk_surface, NULL, 0, 0);
    wl_surface_commit(g_pk_surface);
  }
}

static void pk_respond(int cancelled) {
  unsigned char body[512];
  size_t bn = 0;
  if (!cancelled) {
    (void)td_polkit_build_agent_response(0, g_pk_cookie, body, sizeof(body),
                                         &bn);
  }
  FILE *f = fopen("/run/tmos/polkit/response", "w");
  if (f != NULL) {
    fprintf(f, "cookie=%s\nidentity=%s\nresult=%s\nresponse=%s\nbody_len=%zu\n",
            g_pk_cookie, g_pk_identity, cancelled ? "cancel" : "authenticated",
            cancelled ? "" : g_pk_entry, bn);
    fclose(f);
  }
  printf("polkit: %s cookie=%s uid=0 bytes=%zu\n",
         cancelled ? "cancel" : "response", g_pk_cookie, bn);
  fflush(stdout);
  pk_close();
}

static void pk_poll(void) {
  if (g_pk_open) return;
  FILE *f = fopen("/run/tmos/polkit/request", "r");
  if (f == NULL) return;
  char line[256];
  g_pk_action[0] = g_pk_message[0] = g_pk_cookie[0] = g_pk_identity[0] = '\0';
  while (fgets(line, sizeof(line), f) != NULL) {
    size_t n = strcspn(line, "\r\n");
    if (strncmp(line, "action=", 7) == 0) {
      size_t k = n > 7 ? n - 7 : 0;
      if (k >= sizeof(g_pk_action)) k = sizeof(g_pk_action) - 1;
      memcpy(g_pk_action, line + 7, k); g_pk_action[k] = '\0';
    } else if (strncmp(line, "message=", 8) == 0) {
      size_t k = n > 8 ? n - 8 : 0;
      if (k >= sizeof(g_pk_message)) k = sizeof(g_pk_message) - 1;
      memcpy(g_pk_message, line + 8, k); g_pk_message[k] = '\0';
    } else if (strncmp(line, "cookie=", 7) == 0) {
      size_t k = n > 7 ? n - 7 : 0;
      if (k >= sizeof(g_pk_cookie)) k = sizeof(g_pk_cookie) - 1;
      memcpy(g_pk_cookie, line + 7, k); g_pk_cookie[k] = '\0';
    } else if (strncmp(line, "identity=", 9) == 0) {
      size_t k = n > 9 ? n - 9 : 0;
      if (k >= sizeof(g_pk_identity)) k = sizeof(g_pk_identity) - 1;
      memcpy(g_pk_identity, line + 9, k); g_pk_identity[k] = '\0';
    }
  }
  fclose(f);
  unlink("/run/tmos/polkit/request");
  if (g_pk_cookie[0] == '\0') return;
  g_pk_open = 1;
  g_pk_entry_len = 0;
  g_pk_entry[0] = '\0';
  printf("polkit: prompt action=%s cookie=%s\n", g_pk_action, g_pk_cookie);
  fflush(stdout);
  pk_present();
}

static void pk_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  g_pk_w = (int32_t)w;
  g_pk_h = (int32_t)h;
  g_pk_configured = 1;
  if (g_pk_open) pk_present();
}
static void pk_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener pk_listener = {
    .configure = pk_configure, .closed = pk_closed};

static void kbd_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                    uint32_t time, uint32_t key, uint32_t state) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)time;
  uint64_t now = shell_now_ns();
  /* Super tap (press+release with no other key) toggles the Overview. */
  if (state == WL_KEYBOARD_KEY_STATE_RELEASED && key == TD_KEY_SUPER) {
    if (g_tap != NULL && td_super_tap_release(g_tap, now) == 1) {
      int open = g_shell != NULL ? !td_shellstate_overview_open(g_shell)
                                 : !g_ov_open;
      shell_set_overview(open);
      printf("shortcut: overview tap open=%d\n", open);
      fflush(stdout);
    }
    return;
  }
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    return;
  }
  if (g_pk_open) {
    if (key == 1) {
      pk_respond(1);
    } else if (key == 14 && g_pk_entry_len > 0) {
      g_pk_entry[--g_pk_entry_len] = '\0';
      pk_present();
    } else if (key == 28 || key == 96) {
      pk_respond(0);
    } else {
      char ch = key_to_char(key);
      if (ch != 0 && g_pk_entry_len + 1 < (int)sizeof(g_pk_entry)) {
        g_pk_entry[g_pk_entry_len++] = ch;
        g_pk_entry[g_pk_entry_len] = '\0';
        pk_present();
      }
    }
    return;
  }
  if (g_clip_open) {
    if (key == 1) {
      clip_hide();
    } else if (key == 103 && g_clip_sel > 0) {
      g_clip_sel--;
      clip_present();
    } else if (key == 108 && g_clip_sel + 1 < g_clip_count) {
      g_clip_sel++;
      clip_present();
    } else if (key == 28 || key == 57) {
      clip_select();
    }
    return;
  }
  if ((g_mods_dep & 0x40u) != 0 && key == 47) { /* Super+V clipboard */
    clip_show();
    return;
  }
  if (key == 113 || key == 114 || key == 115 || key == 224 || key == 225) {
    media_key((uint16_t)key);
    return;
  }
  if (g_tmenu_open && key == 1) {
    tmenu_hide();
    return;
  }
  if (g_pdlg_open) {
    if (key == 1) {
      pdlg_respond(1);
    } else if (key == 103 && g_pdlg_sel > 0) {
      g_pdlg_sel--;
      pdlg_present();
    } else if (key == 108 && g_pdlg_sel + 1 < g_pdlg_count) {
      g_pdlg_sel++;
      pdlg_present();
    } else if (key == 28) {
      if (g_pdlg_sel >= 0 && g_pdlg_sel < g_pdlg_count &&
          g_pdlg_isdir[g_pdlg_sel]) {
        pdlg_enter_row(g_pdlg_sel);
      } else {
        pdlg_respond(0);
      }
    } else if (key == 57) {
      if (g_pdlg_multiple && g_pdlg_sel >= 0 && g_pdlg_sel < g_pdlg_count &&
          !g_pdlg_isdir[g_pdlg_sel]) {
        pdlg_mark_toggle();
      } else if (g_pdlg_sel >= 0 && g_pdlg_sel < g_pdlg_count &&
                 g_pdlg_isdir[g_pdlg_sel]) {
        pdlg_enter_row(g_pdlg_sel);
      } else {
        pdlg_respond(0);
      }
    }
    return;
  }
  if (g_tap != NULL) {
    if (key == TD_KEY_SUPER) {
      (void)td_super_tap_press(g_tap, now);
    } else {
      (void)td_super_tap_other(g_tap);
    }
  }
  note_activity();
  if (g_ov_open) {
    printf("overview: key %u mods=%08x\n", key, g_mods_dep);
    fflush(stdout);
    FILE *con = fopen("/dev/console", "w");
    if (con != NULL) {
      fprintf(con, "td-shell: ov key=%u mods=%x\n", key, g_mods_dep);
      fclose(con);
    }
  }
  /* Configured shell shortcuts (shortcut-<action> in the config store). */
  if (g_keymap != NULL && !g_lock_open) {
    td_action action =
        td_keymap_lookup(g_keymap, shortcut_mods(g_mods_dep), key);
    if (action != TD_ACTION_NONE && action != TD_ACTION_OVERVIEW_TOGGLE) {
      dispatch_shortcut(action);
      return;
    }
  }
  if ((g_mods_dep & 0x40u) != 0 && key == 31) { /* Mod4+S = Settings */
    int rc = td_apps_spawn("td-settings --ui");
    printf("shortcut: settings rc=%d\n", rc);
    fflush(stdout);
    return;
  }
  if ((g_mods_dep & 0x40u) != 0 && (g_mods_dep & 0x1u) != 0 &&
      key == 16) { /* Mod4+Shift+Q = log out to the greeter */
    request_logout();
    return;
  }
  if (g_lock_open && g_lock != NULL) {
    if (key == 14) {
      (void)td_lock_backspace(g_lock);
      g_lock_msg[0] = '\0';
      g_lock_dirty = 1;
    } else if (key == 28 || key == 96) {
      lock_submit();
    } else {
      char ch = key_to_char(key);
      if (ch != 0 && td_lock_type(g_lock, (uint32_t)ch) == TD_OK) {
        g_lock_msg[0] = '\0';
        g_lock_dirty = 1;
      }
    }
    return;
  }
  if (key == 1) { /* Escape: close the top-most shell surface */
    if (g_ov_open) {
      if (g_shell != NULL) {
        (void)td_shellstate_set_overview(g_shell, 0);
      }
      ov_set_open(0);
    } else if (g_popup_open) {
      pop_set_open(0);
    } else if (g_cc_open) {
      if (g_cc != NULL) {
        (void)td_cc_close(g_cc);
      }
      cc_set_open(0);
    }
    return;
  }
  if (!g_ov_open) {
    { FILE *c=fopen("/dev/console","w"); if(c){fprintf(c,"td-shell: kbd key=%u ovclosed\n",key); fclose(c);} }
    return;
  }
  if (key == 105 || key == 106 || key == 103 || key == 108) { /* arrows */
    if (key == 105) {
      sel_move(-1, 0);
    } else if (key == 106) {
      sel_move(1, 0);
    } else if (key == 103) {
      sel_move(0, -1);
    } else {
      sel_move(0, 1);
    }
    return;
  }
  if (key == 28 || key == 96) { /* Enter / KP_Enter */
    launch_selected();
    return;
  }
  if (key == 14) { /* backspace */
    if (g_query_len > 0) {
      g_query[--g_query_len] = '\0';
      ov_refresh();
    }
    return;
  }
  char c = key_to_char(key);
  { FILE *cf=fopen("/dev/console","w"); if(cf){fprintf(cf,"td-shell: kbd key=%u ch=%d vis=%u\n",key,(int)c,g_vis_count); fclose(cf);} }
  if (c != 0 && g_query_len + 1 < sizeof(g_query)) {
    g_query[g_query_len++] = c;
    g_query[g_query_len] = '\0';
    ov_refresh();
  }
}
static void kbd_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                          uint32_t dep, uint32_t lat, uint32_t lock,
                          uint32_t group) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)lat;
  (void)lock;
  (void)group;
  g_mods_dep = dep;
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
  g_ptr_surface = s;
  g_ptr_x = wl_fixed_to_double(x);
  g_ptr_y = wl_fixed_to_double(y);
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s) {
  (void)data;
  (void)p;
  (void)serial;
  if (g_ptr_surface == s) {
    g_ptr_surface = NULL;
  }
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)p;
  (void)time;
  g_ptr_x = wl_fixed_to_double(x);
  g_ptr_y = wl_fixed_to_double(y);
}
static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)data;
  (void)p;
  (void)serial;
  (void)time;
  (void)button;
  if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
    return;
  }
  printf("ptr: button=%u surface=%p panel=%p tray=%d x=%d y=%d\n", button,
         (void *)g_ptr_surface, (void *)g_panel_surface, g_tray_count,
         (int)g_ptr_x, (int)g_ptr_y);
  fflush(stdout);
  if (g_tmenu_open && g_ptr_surface == g_tmenu_surface) {
    /* Right-click menu is a single Close entry (app owns everything else). */
    tray_command("close", g_tmenu_spec);
    tmenu_hide();
    return;
  }
  if (g_pk_open && g_ptr_surface == g_pk_surface) {
    int32_t by = (g_pk_h - 300) / 2;
    if (g_ptr_y >= by + 220) pk_respond(0);
    return;
  }
  if (g_clip_open && g_ptr_surface == g_clip_surface) {
    int32_t bh = 120 + g_clip_count * 26;
    int32_t by = (g_clip_h - bh) / 2;
    int32_t row = (g_ptr_y - (by + 52)) / 26;
    if (row >= 0 && row < g_clip_count) {
      g_clip_sel = (int)row;
      clip_select();
    }
    return;
  }
  if (g_pdlg_open && g_ptr_surface == g_pdlg_surface) {
    int32_t by = (g_pdlg_h - 360) / 2;
    int32_t row = (g_ptr_y - (by + 64)) / 26;
    if (row >= 0 && row < g_pdlg_count) {
      g_pdlg_sel = (int)row;
      pdlg_enter_row((int)row);
    }
    return;
  }
  note_activity();
  if (g_ptr_surface == g_lock_surface && g_lock_open && g_lock != NULL) {
    td_lock_boxes b;
    if (td_lock_layout((int32_t)g_lock_w, (int32_t)g_lock_h, &b) == TD_OK &&
        g_ptr_x >= b.button.x && g_ptr_x < b.button.x + b.button.w &&
        g_ptr_y >= b.button.y && g_ptr_y < b.button.y + b.button.h) {
      lock_submit();
    }
    return;
  }
  if (g_ptr_surface == g_panel_surface) {
    if (g_mpris_status >= 0 && g_ptr_y < 24 && g_ptr_x >= g_width - 520 &&
        g_ptr_x < g_width - 300) {
      mpris_command();
      return;
    }
    /* Tray tiles: left click = activate, right click = context menu. */
    for (int i = 0; i < g_tray_count; i++) {
      if (g_ptr_x >= g_tray_x[i] - 2 &&
          g_ptr_x < g_tray_x[i] + g_tray_size + 2 && g_ptr_y < 24) {
        if (button == 0x111) {
          tmenu_show(g_tray_specs[i]);
        } else {
          tray_command("activate", g_tray_specs[i]);
        }
        return;
      }
    }
    /* Click on the clock toggles the calendar popover. */
    if (g_ptr_x >= g_clock_x - 6 &&
        g_ptr_x <= g_clock_x + g_clock_w + 6) {
      pop_set_open(!g_popup_open);
    } else if (g_ptr_x >= 16 && g_ptr_x <= 26) {
      if (g_shell != NULL) {
        (void)td_shellstate_toggle_overview(g_shell);
        ov_set_open(td_shellstate_overview_open(g_shell));
      }
    } else if (g_ptr_x >= 6 && g_ptr_x <= 14) {
      if (g_cc != NULL) {
        (void)td_cc_toggle_open(g_cc);
        cc_set_open(td_cc_is_open(g_cc));
      }
    }
  } else if (g_ptr_surface == g_ov_surface && g_ov_open) {
    int32_t hit = -1;
    td_grid *grid = td_grid_create();
    if (grid != NULL) {
      int32_t gw = (int32_t)g_ov_w - 80;
      int32_t gh = (int32_t)g_ov_h - 176;
      if (gw < 100) {
        gw = 100;
      }
      if (gh < 100) {
        gh = 100;
      }
      (void)td_grid_set_area(grid, 40, 112, gw, gh);
      (void)td_grid_set_cell(grid, 180, 110, 16);
      (void)td_grid_set_count(grid, g_vis_count);
      for (uint32_t i = 0; i < g_vis_count; i++) {
        td_rect r;
        if (td_grid_cell_rect(grid, i, &r) != TD_OK) {
          continue;
        }
        if (g_ptr_x >= r.x && g_ptr_x < r.x + r.w && g_ptr_y >= r.y &&
            g_ptr_y < r.y + r.h) {
          hit = (int32_t)i;
          break;
        }
      }
      td_grid_destroy(grid);
    }
    if (hit >= 0) {
      if ((uint32_t)hit == g_sel) {
        launch_selected(); /* second click on the selected card launches */
      } else {
        g_sel = (uint32_t)hit;
        g_ov_dirty = 1;
      }
    } else {
      if (g_shell != NULL) {
        (void)td_shellstate_set_overview(g_shell, 0);
      }
      ov_set_open(0);
    }
  } else if (g_ptr_surface == g_cc_surface && g_cc_open) {
    cc_click(g_ptr_x, g_ptr_y);
  } else if (g_ptr_surface == g_pop_surface && g_popup_open && g_cal != NULL) {
    int changed = 0;
    if (g_ptr_x >= 8 && g_ptr_x <= 34 && g_ptr_y >= 8 && g_ptr_y <= 28) {
      (void)td_calendar_prev_month(g_cal);
      changed = 1;
    } else if (g_ptr_x >= 286 && g_ptr_x <= 312 && g_ptr_y >= 8 &&
               g_ptr_y <= 28) {
      (void)td_calendar_next_month(g_cal);
      changed = 1;
    }
    if (changed) {
      int nxt = 1 - g_pop_cur;
      if (g_pop_bufs[nxt] != NULL && g_pop_bufs[nxt]->released) {
        g_pop_bufs[nxt]->released = 0;
        paint_calendar(g_pop_bufs[nxt], 0xFF101018u);
        wl_surface_attach(g_pop_surface, g_pop_bufs[nxt]->buffer, 0, 0);
        wl_surface_damage(g_pop_surface, 0, 0, 320, 240);
        wl_surface_commit(g_pop_surface);
        g_pop_cur = nxt;
      }
    }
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
                              int32_t d) {
  (void)data;
  (void)p;
  (void)axis;
  (void)d;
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

static void pop_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                          uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)w;
  (void)h;
  g_pop_serial = serial;
  g_pop_configured = 1;
}
static void pop_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener pop_listener = {
    .configure = pop_configure,
    .closed = pop_closed,
};

static void pop_set_open(int open) {
  if (!g_pop_configured || g_pop_surface == NULL) {
    return;
  }
  if (open) {
    wl_surface_attach(g_pop_surface, g_pop_bufs[g_pop_cur]->buffer, 0, 0);
    wl_surface_damage(g_pop_surface, 0, 0, 320, 240);
  } else {
    wl_surface_attach(g_pop_surface, NULL, 0, 0);
  }
  wl_surface_commit(g_pop_surface);
  g_popup_open = open;
}

/* Accept "#RRGGBB", "0xRRGGBB", "0xAARRGGBB" or bare "RRGGBB".  Alpha defaults
 * to 0xFF (the panel is opaque).  Returns TD_OK / TD_ERR_INVALID. */
static int parse_theme_color(const char *v, uint32_t *out) {
  if (v == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  while (*v == ' ' || *v == '\t') {
    v++;
  }
  if (*v == '#') {
    v++;
  } else if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
    v += 2;
  }
  size_t len = strlen(v);
  if (len != 6 && len != 8) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < len; i++) {
    int c = (unsigned char)v[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return TD_ERR_INVALID;
    }
  }
  unsigned long val = strtoul(v, NULL, 16);
  *out = (len == 6) ? (0xFF000000u | (uint32_t)val) : (uint32_t)val;
  return TD_OK;
}

static void on_config_changed(const char *key, const char *value, void *user) {
  (void)value;
  (void)user;
  snprintf(g_cfg_changed_key, sizeof(g_cfg_changed_key), "%s",
           key != NULL ? key : "(all)");
}

static td_auth_mode parse_auth_mode(const char *v) {
  if (v != NULL) {
    if (strcmp(v, "pam") == 0) {
      return TD_AUTH_PAM;
    }
    if (strcmp(v, "fallback") == 0) {
      return TD_AUTH_FALLBACK;
    }
  }
  return TD_AUTH_AUTO;
}

/* Read the keys the panel understands out of the config store into globals. */
static void panel_apply_config(void) {
  g_clock24h = 1;
  (void)td_config_get_bool(g_cfg, "clock.24h", 1, &g_clock24h);
  int off_min = 420;
  (void)td_config_get_int(g_cfg, "clock.utc-offset-min", 420, &off_min);
  if (off_min < -1440) {
    off_min = -1440;
  } else if (off_min > 1440) {
    off_min = 1440;
  }
  g_utc_offset_sec = off_min * 60;
  const char *color = "";
  (void)td_config_get_str(g_cfg, "theme.panel-color", "", &color);
  uint32_t parsed = 0;
  if (parse_theme_color(color, &parsed) == TD_OK) {
    g_panel_color_from_config = parsed;
    g_have_panel_color = 1;
  } else {
    g_have_panel_color = 0;
  }
  td_features *feat = td_features_create();
  if (feat != NULL) {
    (void)td_features_from_config(feat, g_cfg);
    g_animations = td_features_enabled(feat, TD_FEATURE_ANIMATIONS);
    td_features_destroy(feat);
  load_shortcuts();
  }
  if (g_have_panel_color) {
    g_rgba = g_panel_color_from_config;
  }
  const char *pw = "";
  (void)td_config_get_str(g_cfg, "lock.password", "td", &pw);
  if (pw[0] != '\0') {
    snprintf(g_lock_password, sizeof(g_lock_password), "%s", pw);
  }
  const char *user = "";
  (void)td_config_get_str(g_cfg, "lock.user", g_lock_user, &user);
  if (user[0] != '\0') {
    snprintf(g_lock_user, sizeof(g_lock_user), "%s", user);
  }
  int idle_s = 0;
  (void)td_config_get_int(g_cfg, "lock.idle-seconds", 0, &idle_s);
  g_lock_idle_ms = idle_s > 0 ? (uint64_t)idle_s * 1000ull : 0;
  const char *backend = "";
  (void)td_config_get_str(g_cfg, "lock.backend", "auto", &backend);
  td_auth_mode mode = parse_auth_mode(backend);
  if (g_auth == NULL || mode != g_auth_mode) {
    td_auth_destroy(g_auth);
    g_auth_mode = mode;
    g_auth = td_auth_create("td-lock", mode);
  }
}

/* (mtime,size) signature of the config file; 0 when it cannot be stat'ed. */
static int64_t config_file_signature(const char *path, int64_t *size_out) {
  struct stat st;
  if (stat(path, &st) != 0) {
    return 0;
  }
  if (size_out != NULL) {
    *size_out = (int64_t)st.st_size;
  }
  return (int64_t)st.st_mtim.tv_sec * 1000000000ll + (int64_t)st.st_mtim.tv_nsec;
}

/* Load the shell config store and apply the keys the panel understands.
 * TD_SHELL_CONFIG overrides the path; otherwise $XDG_CONFIG_HOME/tmos or
 * /etc/tmos.  A missing file leaves the defaults (and never aborts the panel). */
static void panel_load_config(void) {
  const char *path = getenv("TD_SHELL_CONFIG");
  char derived[512];
  if (path == NULL || path[0] == '\0') {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg != NULL && xdg[0] != '\0') {
      snprintf(derived, sizeof(derived), "%s/tmos/td-shell.conf", xdg);
    } else {
      snprintf(derived, sizeof(derived), "/etc/tmos/td-shell.conf");
    }
    path = derived;
  }
  g_cfg = td_config_new("td-shell");
  if (g_cfg == NULL) {
    return;
  }
  snprintf(g_cfg_path, sizeof(g_cfg_path), "%s", path);
  int rc = td_config_load_or_empty(g_cfg, path);
  if (rc != TD_OK) {
    printf("config: cannot load %s (%d), using defaults\n", path, rc);
    fflush(stdout);
  }
  (void)td_config_watch(g_cfg, NULL, on_config_changed, NULL);
  panel_apply_config();
  int off_min = g_utc_offset_sec / 60;
  const char *raw_color = "";
  (void)td_config_get_str(g_cfg, "theme.panel-color", "", &raw_color);
  printf("config: path=%s panel-color=%s clock24h=%d utc-offset-min=%d "
         "animations=%d\n",
         path, g_have_panel_color ? raw_color : "(default)", g_clock24h,
         off_min, g_animations);
  fflush(stdout);
  g_cfg_mtime_ns = config_file_signature(path, &g_cfg_size);
  g_cfg_check_ms = 0;
}

int td_shell_run_panel(const char *socket_name, int height, uint32_t rgba,
                       int open_calendar, int open_cc, int open_overview,
                       int launch_first, int lock_at_start) {
  panel_load_config();
  g_last_activity_ms = panel_now_ms();
  printf("lock: auth backend=%s\n", td_auth_backend(g_auth));
  fflush(stdout);
  if (!g_have_panel_color) {
    g_rgba = rgba; /* CLI/default colour when the config sets none */
  }
  g_launch_first = launch_first;
  if (height <= 0) {
    height = 24;
  }
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    fprintf(stderr, "td-shell: panel cannot connect to Wayland\n");
    return 1;
  }
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0 || g.compositor_name == 0 ||
      g.shm_name == 0 || g.shell_name == 0) {
    fprintf(stderr, "td-shell: panel missing compositor/shm/layer-shell\n");
    wl_display_disconnect(dpy);
    return 1;
  }
  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  g_shm = shm;
  struct zwlr_layer_shell_v1 *shell = wl_registry_bind(
      reg, g.shell_name, &zwlr_layer_shell_v1_interface, 4);

  g_pdlg_surface = wl_compositor_create_surface(compositor);
  g_pdlg_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_pdlg_surface, NULL,
      ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "td-shell-portal-dialog");
  zwlr_layer_surface_v1_add_listener(g_pdlg_layer, &pdlg_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_pdlg_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_pdlg_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_pdlg_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_pdlg_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_pdlg_surface);
  for (int i = 0; i < 200 && !g_pdlg_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) break;
  }

  g_tmenu_surface = wl_compositor_create_surface(compositor);
  g_tmenu_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_tmenu_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-tray-menu");
  zwlr_layer_surface_v1_add_listener(g_tmenu_layer, &tmenu_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_tmenu_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_tmenu_layer, 160, 48);
  zwlr_layer_surface_v1_set_margin(g_tmenu_layer, 28, 340, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_tmenu_layer, 0);
  wl_surface_commit(g_tmenu_surface);
  for (int i = 0; i < 200 && !g_tmenu_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) break;
  }

  g_osd_surface = wl_compositor_create_surface(compositor);
  g_osd_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_osd_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-osd");
  zwlr_layer_surface_v1_add_listener(g_osd_layer, &osd_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_osd_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM);
  zwlr_layer_surface_v1_set_size(g_osd_layer, 240, 54);
  zwlr_layer_surface_v1_set_margin(g_osd_layer, 0, 0, 48, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_osd_layer, 0);
  wl_surface_commit(g_osd_surface);
  for (int i = 0; i < 200 && !g_osd_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) break;
  }

  g_clip_surface = wl_compositor_create_surface(compositor);
  g_clip_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_clip_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-clipboard");
  zwlr_layer_surface_v1_add_listener(g_clip_layer, &clip_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_clip_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_clip_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_clip_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_clip_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_clip_surface);
  for (int i = 0; i < 200 && !g_clip_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) break;
  }

  g_pk_surface = wl_compositor_create_surface(compositor);
  g_pk_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_pk_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-polkit");
  zwlr_layer_surface_v1_add_listener(g_pk_layer, &pk_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_pk_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_pk_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_pk_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_pk_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_pk_surface);
  for (int i = 0; i < 200 && !g_pk_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) break;
  }

  /* Desktop wallpaper: a BOTTOM layer under windows and the panel.  It has no
   * exclusive zone and no keyboard interactivity, so it never changes the work
   * area or steals focus. */
  g_bg_surface = wl_compositor_create_surface(compositor);
  g_bg_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_bg_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
      "td-shell-wallpaper");
  zwlr_layer_surface_v1_add_listener(g_bg_layer, &bg_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_bg_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_bg_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_bg_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_bg_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  wl_surface_commit(g_bg_surface);
  for (int i = 0; i < 200 && !g_bg_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      break;
    }
  }

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  g_panel_surface = surface;
  struct zwlr_layer_surface_v1 *ls = zwlr_layer_shell_v1_get_layer_surface(
      shell, surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "td-shell-panel");
  zwlr_layer_surface_v1_add_listener(ls, &ls_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(ls, 0, (uint32_t)height);
  zwlr_layer_surface_v1_set_exclusive_zone(ls, height);
  wl_surface_commit(surface);
  for (int i = 0; i < 200 && !g_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      wl_display_disconnect(dpy);
      return 1;
    }
  }
  if (!g_configured) {
    fprintf(stderr, "td-shell: panel never got a configure\n");
    wl_display_disconnect(dpy);
    return 1;
  }
  zwlr_layer_surface_v1_ack_configure(ls, g_serial);
  int pw = g_width > 0 ? (int)g_width : 256;
  struct panel_buffer *bufs[2];
  bufs[0] = panel_buffer_create(shm, pw, height, rgba);
  bufs[1] = panel_buffer_create(shm, pw, height, rgba);
  if (bufs[0] == NULL || bufs[1] == NULL) {
    panel_buffer_destroy(bufs[0]);
    panel_buffer_destroy(bufs[1]);
    wl_display_disconnect(dpy);
    return 1;
  }
  bufs[1]->released = 1;
  int cur = 0;
  wl_surface_attach(surface, bufs[0]->buffer, 0, 0);
  wl_surface_damage(surface, 0, 0, pw, height);
  wl_surface_commit(surface);
  printf("td-shell: panel up (%dx%d, exclusive %d, rgba=0x%08x)\n", pw, height,
         height, rgba);
  fflush(stdout);

  /* Pointer: click on the clock area toggles the calendar popover. */
  if (g.seat_name != 0) {
    struct wl_seat *seat =
        wl_registry_bind(reg, g.seat_name, &wl_seat_interface, 5);
    struct wl_pointer *ptr = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(ptr, &ptr_listener, NULL);
    struct wl_keyboard *kb = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(kb, &kbd_listener, NULL);
  }

  /* Calendar popover: its own OVERLAY layer, hidden until opened. */
  g_pop_surface = wl_compositor_create_surface(compositor);
  g_pop_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_pop_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-calendar");
  zwlr_layer_surface_v1_add_listener(g_pop_layer, &pop_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_pop_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_pop_layer, 320, 240);
  zwlr_layer_surface_v1_set_margin(g_pop_layer, height + 4, 8, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_pop_layer, 0);
  wl_surface_commit(g_pop_surface);
  for (int i = 0; i < 200 && !g_pop_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      break;
    }
  }
  if (g_pop_configured) {
    zwlr_layer_surface_v1_ack_configure(g_pop_layer, g_pop_serial);
    g_cal = td_calendar_create();
    if (g_cal != NULL) {
      (void)td_calendar_set_from_unix(g_cal, (uint64_t)time(NULL));
    }
    g_pop_bufs[0] = panel_buffer_create(shm, 320, 240, 0xFF101018u);
    g_pop_bufs[1] = panel_buffer_create(shm, 320, 240, 0xFF101018u);
    g_pop_cur = 0;
    if (g_pop_bufs[0] != NULL && g_pop_bufs[1] != NULL) {
      g_pop_bufs[1]->released = 1;
      paint_calendar(g_pop_bufs[0], 0xFF101018u);
      if (open_calendar) {
        pop_set_open(1);
      }
    }
  }

  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  /* Control Center overlay (Super+A page), hidden until opened. */
  g_cc = td_cc_create();
  g_cc_surface = wl_compositor_create_surface(compositor);
  g_cc_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_cc_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-control-center");
  zwlr_layer_surface_v1_add_listener(g_cc_layer, &cc_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_cc_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_cc_layer, 320, 300);
  zwlr_layer_surface_v1_set_margin(g_cc_layer, height + 4, 8, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_cc_layer, 0);
  wl_surface_commit(g_cc_surface);
  for (int i = 0; i < 200 && !g_cc_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      break;
    }
  }
  if (g_cc_configured) {
    zwlr_layer_surface_v1_ack_configure(g_cc_layer, g_cc_serial);
    g_cc_bufs[0] = panel_buffer_create(shm, 320, 300, 0xFF101018u);
    g_cc_bufs[1] = panel_buffer_create(shm, 320, 300, 0xFF101018u);
    g_cc_cur = 0;
    if (g_cc_bufs[0] != NULL && g_cc_bufs[1] != NULL) {
      g_cc_bufs[1]->released = 1;
      cc_paint(g_cc_bufs[0]);
      if (open_cc) {
        (void)td_cc_open(g_cc);
        cc_set_open(1);
      }
    }
  }

  /* Overview: full-screen OVERLAY layer with the app grid. */
  g_shell = td_shellstate_create();
  g_tap = td_super_tap_create();
  g_mixer = td_audio_mixer_create();
  if (g_mixer != NULL) {
    (void)td_audio_mixer_add_control(g_mixer, "Master", 0, 100, 50, 0);
    (void)td_audio_mixer_set_route(g_mixer, "Master");
  }
  g_osd = td_osd_create();
  g_apps = td_apps_create();
  g_allow = td_appgrid_create();
  if (g_apps != NULL) {
    const char *dir = getenv("TD_APP_DIR");
    if (dir != NULL && dir[0] != '\0') {
      (void)td_apps_load_dir(g_apps, dir);
    } else {
      (void)td_apps_load_dir(g_apps, "/usr/share/applications");
      (void)td_apps_load_dir(g_apps, "/usr/local/share/applications");
    }
    if (td_apps_count(g_apps) == 0) {
      /* No desktop catalog in this environment (QEMU initramfs): seed. */
      (void)td_apps_add(g_apps, "tmc", "TMC", "/opt/tmos/bin/tmc-ui");
      (void)td_apps_add(g_apps, "tmc-console", "TMCONSOLE", "td-tmc");
      (void)td_apps_add(g_apps, "tmgit", "TMGIT", "td-tmgit");
      (void)td_apps_add(g_apps, "tmt", "TMTERM", "td-tmt");
      (void)td_apps_add(g_apps, "tmf", "TMFILES", "td-tmf");
      (void)td_apps_add(g_apps, "tmedit", "TMEDIT", "td-tmc");
      (void)td_apps_add(g_apps, "tmb", "TMBROWSER",
                        "/opt/tmos/bin/app-run /opt/tmos/apps/tmb/tmb");
      (void)td_apps_add(g_apps, "settings", "SETTINGS", "td-settings --ui");
    }
  }
  if (g_allow != NULL) {
    const char *conf = getenv("TD_APPGRID_CONF");
    if (conf == NULL || conf[0] == '\0') {
      conf = "/etc/tmos/app-grid.conf";
    }
    (void)td_appgrid_load_file(g_allow, conf);
  }
  const char *query = getenv("TD_APP_QUERY");
  if (query == NULL) {
    query = "";
  }
  if (g_apps != NULL) {
    uint32_t total = 0;
    (void)td_apps_filter(g_apps, g_allow, query, g_filtered, 64, &total);
    g_vis_count = total;
    printf("apps: loaded=%u visible=%u query=\"%s\"\n", td_apps_count(g_apps),
           g_vis_count, query);
    fflush(stdout);
  }
  g_ov_surface = wl_compositor_create_surface(compositor);
  g_ov_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_ov_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-shell-overview");
  zwlr_layer_surface_v1_add_listener(g_ov_layer, &ov_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(
      g_ov_layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                      ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                      ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                      ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_ov_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_ov_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_ov_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_ov_surface);
  for (int i = 0; i < 200 && !g_ov_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      break;
    }
  }
  if (g_ov_configured && g_ov_w > 0 && g_ov_h > 0) {
    zwlr_layer_surface_v1_ack_configure(g_ov_layer, g_ov_serial);
    g_ov_bufs[0] = panel_buffer_create(shm, (int)g_ov_w, (int)g_ov_h,
                                       0xFF0E0E14u);
    g_ov_bufs[1] = panel_buffer_create(shm, (int)g_ov_w, (int)g_ov_h,
                                       0xFF0E0E14u);
    g_ov_cur = 0;
    if (g_ov_bufs[0] != NULL && g_ov_bufs[1] != NULL) {
      g_ov_bufs[1]->released = 1;
      ov_paint(g_ov_bufs[0]);
      if (open_overview) {
        if (g_shell != NULL) {
          (void)td_shellstate_set_overview(g_shell, 1);
        }
        ov_set_open(1);
        note_activity();
        if (g_launch_first) {
          launch_selected();
        }
      }
    }
  }

  /* Lock screen (M6): full-screen OVERLAY above everything, keyboard grab. */
  g_lock = td_lock_create();
  g_lock_surface = wl_compositor_create_surface(compositor);
  g_lock_layer = zwlr_layer_shell_v1_get_layer_surface(
      shell, g_lock_surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
      "td-lock");
  zwlr_layer_surface_v1_add_listener(g_lock_layer, &lock_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(g_lock_layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(g_lock_layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(g_lock_layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      g_lock_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(g_lock_surface);
  for (int i = 0; i < 200 && !g_lock_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      break;
    }
  }
  if (g_lock_configured) {
    zwlr_layer_surface_v1_ack_configure(g_lock_layer, g_lock_serial);
    lock_ensure_buffers();
    if (g_lock_bufs[0] != NULL && g_lock_bufs[1] != NULL) {
      g_lock_bufs[1]->released = 1;
      if (lock_at_start && g_lock != NULL) {
        (void)td_lock_lock(g_lock);
        lock_set_open(1);
      }
    }
  }

  struct pollfd pfd;
  pfd.fd = wl_display_get_fd(dpy);
  pfd.events = POLLIN;
  time_t last_sec = time(NULL);
  while (!g_stop) {
    /* Proper prepare_read cycle: never block inside wl_display_dispatch. */
    int pending = 0;
    for (int guard = 0; guard < 1000; guard++) {
      int pr = wl_display_prepare_read(dpy);
      if (pr == 0) {
        break;
      }
      if (pr < 0) {
        fprintf(stderr, "panel: prepare_read error %d\n",
                wl_display_get_error(dpy));
        pending = -1;
        break;
      }
      if (wl_display_dispatch_pending(dpy) < 0) {
        pending = -1;
        break;
      }
    }
    if (pending < 0) {
      break;
    }
    if (wl_display_flush(dpy) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(dpy);
      break;
    }
    int pr = poll(&pfd, 1, 50);
    if (pr > 0 && (pfd.revents & POLLIN)) {
      if (wl_display_read_events(dpy) < 0) {
        break;
      }
    } else {
      wl_display_cancel_read(dpy);
      if (pr < 0 && errno != EINTR) {
        break;
      }
    }
    if (wl_display_dispatch_pending(dpy) < 0) {
      break;
    }
    static uint64_t last_pdlg_ms;
    struct timespec pts;
    clock_gettime(CLOCK_MONOTONIC, &pts);
    uint64_t pnow =
        (uint64_t)pts.tv_sec * 1000ull + (uint64_t)pts.tv_nsec / 1000000ull;
    if (pnow - last_pdlg_ms >= 400) {
      last_pdlg_ms = pnow;
      pdlg_poll();
      pk_poll();
    }
    if (g_osd != NULL && g_osd_layer_visible) {
      uint64_t onow =
          (uint64_t)pts.tv_sec * 1000000000ull + (uint64_t)pts.tv_nsec;
      if (td_osd_visible(g_osd)) {
        (void)td_osd_tick(g_osd, onow);
        if (!td_osd_visible(g_osd)) {
          osd_hide();
        }
      }
    }

    if (g_ov_dirty && g_ov_open) {
      int nxt = 1 - g_ov_cur;
      if (g_ov_bufs[nxt] != NULL && g_ov_bufs[nxt]->released) {
        g_ov_bufs[nxt]->released = 0;
        ov_paint(g_ov_bufs[nxt]);
        wl_surface_attach(g_ov_surface, g_ov_bufs[nxt]->buffer, 0, 0);
        wl_surface_damage(g_ov_surface, 0, 0, (int)g_ov_w, (int)g_ov_h);
        wl_surface_commit(g_ov_surface);
        g_ov_cur = nxt;
        g_ov_dirty = 0;
      }
    }
    if (g_lock_dirty && g_lock_open) {
      int nxt = 1 - g_lock_cur;
      if (g_lock_bufs[nxt] != NULL && g_lock_bufs[nxt]->released) {
        g_lock_bufs[nxt]->released = 0;
        lock_paint(g_lock_bufs[nxt]);
        wl_surface_attach(g_lock_surface, g_lock_bufs[nxt]->buffer, 0, 0);
        wl_surface_damage(g_lock_surface, 0, 0, (int)g_lock_w, (int)g_lock_h);
        wl_surface_commit(g_lock_surface);
        g_lock_cur = nxt;
        g_lock_dirty = 0;
      }
    }
    if (g_lock != NULL && !g_lock_open && g_lock_idle_ms > 0 &&
        panel_now_ms() - g_last_activity_ms >= g_lock_idle_ms) {
      lock_now("idle");
    }
    if (g_ov_open && g_vis_count > 0 && g_animations) {
      uint64_t nowms = panel_now_ms();
      if (g_last_blink_ms == 0) {
        g_last_blink_ms = nowms;
      }
      if (nowms - g_last_activity_ms >= 5000) {
        if (!g_blink_idle) {
          g_blink_idle = 1;
          if (!g_caret_on) {
            g_caret_on = 1;
            g_ov_dirty = 1;
          }
        }
      } else if (nowms - g_last_blink_ms >= 500) {
        g_last_blink_ms = nowms;
        g_caret_on = !g_caret_on;
        g_ov_dirty = 1;
      }
    }
    /* Live config: a changed file is re-read (diffed) and applied in place,
     * so theme/clock/feature edits from td-settings need no shell restart. */
    if (g_cfg != NULL && panel_now_ms() >= g_cfg_check_ms) {
      g_cfg_check_ms = panel_now_ms() + 400;
      int64_t sz = 0;
      int64_t sig = config_file_signature(g_cfg_path, &sz);
      if (sig != 0 && (sig != g_cfg_mtime_ns || sz != g_cfg_size)) {
        g_cfg_mtime_ns = sig;
        g_cfg_size = sz;
        int nchanged = 0;
        if (td_config_reload(g_cfg, g_cfg_path, &nchanged) == TD_OK &&
            nchanged > 0) {
          panel_apply_config();
          g_paint_seq++;
          g_ov_dirty = 1;
          printf("config: reload changed=%d last=%s\n", nchanged,
                 g_cfg_changed_key);
          fflush(stdout);
        }
      }
    }
    /* Status line / config: repaint now when either changed, and once when
     * the transient status line expires. */
    static uint64_t painted_status_seq = 0;
    static uint64_t painted_paint_seq = 0;
    int status_dirty =
        g_status_seq != painted_status_seq || g_paint_seq != painted_paint_seq;
    if (g_status_until_ms != 0 && panel_now_ms() >= g_status_until_ms) {
      g_status_until_ms = 0;
      g_status[0] = '\0';
      g_status_seq++;
      status_dirty = 1;
    }
    if (status_dirty) {
      int nxt = 1 - cur;
      if (bufs[nxt]->released) {
        bufs[nxt]->released = 0;
        panel_paint(bufs[nxt], g_rgba);
        wl_surface_attach(surface, bufs[nxt]->buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, pw, height);
        wl_surface_commit(surface);
        cur = nxt;
        painted_status_seq = g_status_seq;
        painted_paint_seq = g_paint_seq;
      }
    }
    /* The panel clock is hidden under the Overview: while the Overview is
     * open and idle, stop committing.  Activity resumes it and the stale
     * last_sec makes it repaint at the next tick. */
    int clock_paused =
        g_ov_open && (panel_now_ms() - g_last_activity_ms >= 5000);
    time_t now = time(NULL);
    if (!clock_paused && now != last_sec) {
      last_sec = now;
      int nxt = 1 - cur;
      if (bufs[nxt]->released) {
        bufs[nxt]->released = 0;
        panel_paint(bufs[nxt], g_rgba);
        wl_surface_attach(surface, bufs[nxt]->buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, pw, height);
        wl_surface_commit(surface);
        cur = nxt;
      }
    }
  }
  panel_buffer_destroy(g_lock_bufs[0]);
  panel_buffer_destroy(g_lock_bufs[1]);
  g_lock_bufs[0] = g_lock_bufs[1] = NULL;
  if (g_lock != NULL) {
    td_lock_destroy(g_lock);
    g_lock = NULL;
  }
  td_auth_destroy(g_auth);
  g_auth = NULL;
  panel_buffer_destroy(bufs[0]);
  panel_buffer_destroy(bufs[1]);
  panel_buffer_destroy(g_pop_bufs[0]);
  panel_buffer_destroy(g_pop_bufs[1]);
  if (g_cal != NULL) {
    td_calendar_destroy(g_cal);
    g_cal = NULL;
  }
  panel_buffer_destroy(g_cc_bufs[0]);
  panel_buffer_destroy(g_cc_bufs[1]);
  g_cc_bufs[0] = g_cc_bufs[1] = NULL;
  if (g_cc != NULL) {
    td_cc_destroy(g_cc);
    g_cc = NULL;
  }
  panel_buffer_destroy(g_ov_bufs[0]);
  panel_buffer_destroy(g_ov_bufs[1]);
  g_ov_bufs[0] = g_ov_bufs[1] = NULL;
  td_keymap_destroy(g_keymap);
  g_keymap = NULL;
  td_super_tap_destroy(g_tap);
  g_tap = NULL;
  if (g_shell != NULL) {
    td_shellstate_destroy(g_shell);
    g_shell = NULL;
  }
  if (g_allow != NULL) {
    td_appgrid_destroy(g_allow);
    g_allow = NULL;
  }
  if (g_apps != NULL) {
    td_apps_destroy(g_apps);
    g_apps = NULL;
  }
  zwlr_layer_surface_v1_destroy(ls);
  wl_surface_destroy(surface);
  wl_display_flush(dpy);
  wl_display_disconnect(dpy);
  return 0;
}