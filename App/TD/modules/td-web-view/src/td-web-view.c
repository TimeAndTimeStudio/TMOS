/* td-web-view.c — minimal Wayland viewer for the self-hosted libtd-web engine.
 *
 * Opens one xdg-toplevel, loads an HTML page and paints it with the engine's
 * painter: rectangles go straight into the wl_shm buffer and text uses the
 * libtd-widget 5x7 bitmap font.  This is the "engine app window" used while
 * TMA is being replaced; TMB stays the Chromium runtime for DRM content.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>

#include "td-web.h"
#include "td-web-js.h"
#include "td-widget.h"
#include "xdg-shell-client-protocol.h"

#define BG 0xFF1E1E28u

struct view {
  struct wl_display *dpy;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct wl_keyboard *keyboard;
  struct xdg_wm_base *wm;
  struct wl_surface *surface;
  struct xdg_surface *xs;
  struct xdg_toplevel *top;
  struct wl_buffer *buffer;
  uint8_t *px;
  int stride;
  int w;
  int h;
  int configured;
  int released;
  int running;
  td_web_document *doc;
  const char *title;
  struct {
    int x;
    int baseline;
    int font_px;
    uint32_t argb;
    char text[96];
  } pending_text[256];
  size_t pending_count;
};

static void fill(struct view *v, int x, int y, int w, int h, uint32_t argb) {
  if (v->px == NULL) {
    return;
  }
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + w > v->w ? v->w : x + w;
  int y1 = y + h > v->h ? v->h : y + h;
  uint8_t a = (uint8_t)(argb >> 24);
  uint8_t r = (uint8_t)(argb >> 16);
  uint8_t g = (uint8_t)(argb >> 8);
  uint8_t b = (uint8_t)argb;
  for (int yy = y0; yy < y1; yy++) {
    uint8_t *row = v->px + (size_t)yy * (size_t)v->stride;
    for (int xx = x0; xx < x1; xx++) {
      uint8_t *p = row + (size_t)xx * 4;
      if (a == 0xFF || a == 0) {
        p[0] = b;
        p[1] = g;
        p[2] = r;
        p[3] = a;
      } else {
        p[0] = (uint8_t)((b * a + p[0] * (255 - a)) / 255);
        p[1] = (uint8_t)((g * a + p[1] * (255 - a)) / 255);
        p[2] = (uint8_t)((r * a + p[2] * (255 - a)) / 255);
        p[3] = 0xFF;
      }
    }
  }
}

static void on_fill(void *user, td_web_rect r, uint32_t argb) {
  struct view *v = user;
  fill(v, r.x, r.y, r.w, r.h, argb);
}

static void on_text(void *user, int x, int baseline, const char *text,
                    size_t len, int font_px, uint32_t argb) {
  struct view *v = user;
  if (v->pending_count >= sizeof(v->pending_text) / sizeof(v->pending_text[0])) {
    return;
  }
  size_t n = len < sizeof(v->pending_text[0].text) - 1
                 ? len
                 : sizeof(v->pending_text[0].text) - 1;
  size_t slot = v->pending_count++;
  v->pending_text[slot].x = x;
  v->pending_text[slot].baseline = baseline;
  v->pending_text[slot].font_px = font_px;
  v->pending_text[slot].argb = argb;
  memcpy(v->pending_text[slot].text, text, n);
  v->pending_text[slot].text[n] = '\0';
}

static void flush_text(struct view *v) {
  for (size_t i = 0; i < v->pending_count; i++) {
    int scale = v->pending_text[i].font_px >= 24
                    ? 3
                    : v->pending_text[i].font_px >= 17 ? 2 : 1;
    uint32_t argb = v->pending_text[i].argb;
    if (argb == 0xFF000000u || (argb & 0xFF000000u) == 0) {
      argb = 0xFFFFFFFFu;
    }
    (void)td_bitmap_text_draw(v->px, v->w, v->h, v->stride,
                              v->pending_text[i].x,
                              v->pending_text[i].baseline -
                                  v->pending_text[i].font_px,
                              v->pending_text[i].text, argb, scale);
  }
  v->pending_count = 0;
}

static void draw(struct view *v) {
  if (v->px == NULL) {
    return;
  }
  fill(v, 0, 0, v->w, v->h, BG);
  if (v->doc != NULL) {
    td_web_painter painter = {on_fill, on_text};
    (void)td_web_paint(v->doc->root, v->doc->sheet, v->w, &painter, v, NULL);
    flush_text(v);
  }
  /* Overlay the app identity after the page paint.  Most TD pages build their
   * body in JavaScript; when the libtd-web JS subset cannot run them the page
   * is only a background, so the window must still identify itself. */
  fill(v, 0, 0, v->w, 36, 0xFF1E1E28u);
  (void)td_bitmap_text_draw(v->px, v->w, v->h, v->stride, 20, 12,
                            v->title != NULL ? v->title : "TMOS",
                            0xFFFFFFFFu, 2);
}

/* ------------------------------------------------------------- wayland */

static void buffer_release(void *data, struct wl_buffer *b) {
  (void)b;
  ((struct view *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {buffer_release};

static int make_buffer(struct view *v) {
  if (v->buffer != NULL) {
    wl_buffer_destroy(v->buffer);
    v->buffer = NULL;
  }
  if (v->px != NULL) {
    munmap(v->px, (size_t)v->stride * (size_t)v->h);
    v->px = NULL;
  }
  const char *rd = getenv("XDG_RUNTIME_DIR");
  char path[300];
  snprintf(path, sizeof(path), "%s/td-web-view-XXXXXX",
           rd != NULL ? rd : "/tmp");
  int fd = mkstemp(path);
  if (fd < 0) {
    return -1;
  }
  unlink(path);
  v->stride = v->w * 4;
  if (ftruncate(fd, (off_t)v->stride * v->h) != 0) {
    close(fd);
    return -1;
  }
  v->px = mmap(NULL, (size_t)v->stride * (size_t)v->h, PROT_READ | PROT_WRITE,
               MAP_SHARED, fd, 0);
  if (v->px == MAP_FAILED) {
    v->px = NULL;
    close(fd);
    return -1;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(v->shm, fd, v->stride * v->h);
  close(fd);
  if (pool == NULL) {
    return -1;
  }
  v->buffer = wl_shm_pool_create_buffer(pool, 0, v->w, v->h, v->stride,
                                        WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (v->buffer == NULL) {
    return -1;
  }
  wl_buffer_add_listener(v->buffer, &buffer_listener, v);
  v->released = 1;
  return 0;
}

static void present(struct view *v) {
  if (!v->configured || v->buffer == NULL || !v->released) {
    return;
  }
  v->released = 0;
  draw(v);
  wl_surface_attach(v->surface, v->buffer, 0, 0);
  wl_surface_damage(v->surface, 0, 0, v->w, v->h);
  wl_surface_commit(v->surface);
}

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial) {
  (void)d;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {wm_ping};

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) {
  struct view *v = d;
  xdg_surface_ack_configure(xs, serial);
  v->configured = 1;
  present(v);
}
static const struct xdg_surface_listener xs_listener = {xs_configure};

static void top_configure(void *d, struct xdg_toplevel *t, int32_t w,
                          int32_t h, struct wl_array *states) {
  (void)t;
  (void)states;
  struct view *v = d;
  if (w > 0 && h > 0 && (w != v->w || h != v->h)) {
    v->w = w < 320 ? 320 : w;
    v->h = h < 240 ? 240 : h;
    if (make_buffer(v) == 0) {
      present(v);
    }
  }
}
static void top_close(void *d, struct xdg_toplevel *t) {
  (void)t;
  ((struct view *)d)->running = 0;
}
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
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
  struct view *v = d;
  if (state == WL_KEYBOARD_KEY_STATE_PRESSED && key == 1) { /* Escape */
    v->running = 0;
  }
}
static void kb_modifiers(void *d, struct wl_keyboard *k, uint32_t serial,
                         uint32_t dep, uint32_t lat, uint32_t lock,
                         uint32_t group) {
  (void)d;
  (void)k;
  (void)serial;
  (void)dep;
  (void)lat;
  (void)lock;
  (void)group;
}
static void kb_repeat_info(void *d, struct wl_keyboard *k, int32_t rate,
                           int32_t delay) {
  (void)d;
  (void)k;
  (void)rate;
  (void)delay;
}
static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .repeat_info = kb_repeat_info,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
};

static void seat_caps(void *d, struct wl_seat *seat, uint32_t caps) {
  struct view *v = d;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && v->keyboard == NULL) {
    v->keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(v->keyboard, &kb_listener, v);
  }
}
static void seat_name(void *d, struct wl_seat *s, const char *name) {
  (void)d;
  (void)s;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {seat_caps, seat_name};

static void reg_global(void *d, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  struct view *v = d;
  if (strcmp(iface, wl_compositor_interface.name) == 0) {
    v->compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                     version < 4 ? version : 4);
  } else if (strcmp(iface, wl_shm_interface.name) == 0) {
    v->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, wl_seat_interface.name) == 0) {
    v->seat = wl_registry_bind(reg, name, &wl_seat_interface,
                               version < 5 ? version : 5);
    wl_seat_add_listener(v->seat, &seat_listener, v);
  } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
    v->wm = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    xdg_wm_base_add_listener(v->wm, &wm_listener, v);
  }
}
static void reg_remove(void *d, struct wl_registry *reg, uint32_t name) {
  (void)d;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener reg_listener = {reg_global,
                                                         reg_remove};

static int load_page(struct view *v, const char *page, int run_scripts) {
  char err[192] = "";
  v->doc = td_web_load(page, err, sizeof(err));
  if (v->doc == NULL) {
    fprintf(stderr, "td-web-view: %s\n", err);
    return -1;
  }
  if (run_scripts && v->doc->script_count > 0) {
    char log[512] = "";
    char jerr[192] = "";
    int rc = td_web_js_run_document(v->doc, log, sizeof(log), jerr,
                                    sizeof(jerr));
    if (rc != 0) {
      fprintf(stderr, "td-web-view: script error: %s\n", jerr);
    }
  }
  return 0;
}

static int dump_page(struct view *v, const char *path) {
  v->stride = v->w * 4;
  v->px = malloc((size_t)v->stride * (size_t)v->h);
  if (v->px == NULL) {
    return -1;
  }
  draw(v);
  FILE *f = fopen(path, "wb");
  if (f == NULL) {
    free(v->px);
    v->px = NULL;
    return -1;
  }
  (void)fprintf(f, "P6\n%d %d\n255\n", v->w, v->h);
  for (int y = 0; y < v->h; y++) {
    const uint8_t *row = v->px + (size_t)y * (size_t)v->stride;
    for (int x = 0; x < v->w; x++) {
      const uint8_t *p = row + (size_t)x * 4;
      (void)fputc(p[2], f);
      (void)fputc(p[1], f);
      (void)fputc(p[0], f);
    }
  }
  fclose(f);
  free(v->px);
  v->px = NULL;
  return 0;
}

int main(int argc, char **argv) {
  const char *page = NULL;
  const char *title = "TMOS";
  const char *dump_path = NULL;
  int run_scripts = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("td-web-view %s\n", "0.1.0");
      return 0;
    }
    if (strcmp(argv[i], "--run") == 0) {
      run_scripts = 1;
    } else if (strcmp(argv[i], "--title") == 0 && i + 1 < argc) {
      title = argv[++i];
    } else if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc) {
      dump_path = argv[++i];
    } else if (page == NULL) {
      page = argv[i];
    }
  }
  if (page == NULL) {
    fprintf(stderr, "usage: td-web-view [--run] [--title T] PAGE.html\n");
    return 2;
  }
  struct view v;
  memset(&v, 0, sizeof(v));
  v.w = 1000;
  v.h = 700;
  v.title = title;
  if (load_page(&v, page, run_scripts) != 0) {
    return 1;
  }
  if (dump_path != NULL) {
    int rc = dump_page(&v, dump_path);
    td_web_document_free(v.doc);
    return rc == 0 ? 0 : 1;
  }
  v.dpy = wl_display_connect(NULL);
  if (v.dpy == NULL) {
    fprintf(stderr, "td-web-view: cannot connect to Wayland\n");
    return 1;
  }
  struct wl_registry *reg = wl_display_get_registry(v.dpy);
  wl_registry_add_listener(reg, &reg_listener, &v);
  if (wl_display_roundtrip(v.dpy) < 0 || v.compositor == NULL ||
      v.shm == NULL || v.wm == NULL) {
    fprintf(stderr, "td-web-view: missing compositor/shm/xdg-shell\n");
    wl_display_disconnect(v.dpy);
    return 1;
  }
  v.surface = wl_compositor_create_surface(v.compositor);
  v.xs = xdg_wm_base_get_xdg_surface(v.wm, v.surface);
  xdg_surface_add_listener(v.xs, &xs_listener, &v);
  v.top = xdg_surface_get_toplevel(v.xs);
  xdg_toplevel_add_listener(v.top, &top_listener, &v);
  xdg_toplevel_set_title(v.top, title);
  xdg_toplevel_set_app_id(v.top, "th.tmos.TD.WebView");
  if (make_buffer(&v) != 0) {
    fprintf(stderr, "td-web-view: cannot allocate the shm buffer\n");
    return 1;
  }
  wl_surface_commit(v.surface);
  v.running = 1;
  int fd = wl_display_get_fd(v.dpy);
  while (v.running) {
    wl_display_flush(v.dpy);
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int pr = poll(&pfd, 1, 50);
    if (pr > 0 && (pfd.revents & POLLIN)) {
      if (wl_display_dispatch(v.dpy) < 0) {
        break;
      }
    } else if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR))) {
      break;
    } else if (wl_display_dispatch_pending(v.dpy) < 0) {
      break;
    }
  }
  td_web_document_free(v.doc);
  wl_display_disconnect(v.dpy);
  return 0;
}