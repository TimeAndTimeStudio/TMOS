/* td-wayland-probe.c — a real Wayland client for the end-to-end gate.
 *
 *   td-wayland-probe [--socket NAME]
 *
 * Connects to a running `td-compositor --serve`, maps one xdg_toplevel with a
 * wl_shm buffer, requests presentation feedback for the commit and waits for
 * `presented` (which the compositor can only send after a real page flip).
 * Exits 0 only when the surface committed, the feedback was presented and the
 * connection saw no protocol error.  Prints the fd count of its own connection
 * (for leak comparison) and the presented timestamp/refresh.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <wayland-client.h>

#include "presentation-time-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

struct globals {
  uint32_t compositor_name, shm_name, xdg_name, pres_name, layer_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  (void)version;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
  } else if (strcmp(interface, "wp_presentation") == 0) {
    g->pres_name = name;
  } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
    g->layer_name = name;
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

struct pres_state {
  int presented;
  uint32_t nsec;
  uint32_t refresh;
};
static void fb_sync_output(void *data, struct wp_presentation_feedback *fb,
                           struct wl_output *o) {
  (void)data;
  (void)fb;
  (void)o;
}
static void fb_presented(void *data, struct wp_presentation_feedback *fb,
                         uint32_t sh, uint32_t sl, uint32_t nsec, uint32_t r,
                         uint32_t qh, uint32_t ql, uint32_t f) {
  (void)fb;
  (void)sh;
  (void)sl;
  (void)qh;
  (void)ql;
  (void)f;
  struct pres_state *st = data;
  st->presented = 1;
  st->nsec = nsec;
  st->refresh = r;
}
static void fb_discarded(void *data, struct wp_presentation_feedback *fb) {
  (void)fb;
  (void)data;
}
static const struct wp_presentation_feedback_listener fb_listener = {
    .sync_output = fb_sync_output,
    .presented = fb_presented,
    .discarded = fb_discarded,
};

static uint32_t layer_serial;
static int layer_configured;
static void lsurf_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t w, uint32_t h) {
  (void)data;
  (void)ls;
  (void)w;
  (void)h;
  layer_serial = serial;
  layer_configured = 1;
}
static void lsurf_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)data;
  (void)ls;
}
static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = lsurf_configure,
    .closed = lsurf_closed,
};

/* --panel: one TOP layer surface with an exclusive zone, then exit. */
static int run_panel(struct wl_display *dpy, struct wl_registry *reg,
                     struct globals *g, struct wl_compositor *compositor,
                     struct wl_shm *shm) {
  if (g->layer_name == 0) {
    printf("wayland-probe: no zwlr_layer_shell_v1\n");
    return 10;
  }
  struct zwlr_layer_shell_v1 *shell = wl_registry_bind(
      reg, g->layer_name, &zwlr_layer_shell_v1_interface, 4);
  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct zwlr_layer_surface_v1 *ls = zwlr_layer_shell_v1_get_layer_surface(
      shell, surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "td.probe.panel");
  zwlr_layer_surface_v1_add_listener(ls, &layer_listener, NULL);
  zwlr_layer_surface_v1_set_anchor(ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                          ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(ls, 0, 24);
  zwlr_layer_surface_v1_set_exclusive_zone(ls, 24);
  wl_surface_commit(surface);
  for (int i = 0; i < 200 && !layer_configured; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 11;
    }
  }
  if (!layer_configured) {
    printf("wayland-probe: panel not configured\n");
    return 12;
  }
  zwlr_layer_surface_v1_ack_configure(ls, layer_serial);
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return 13;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/panelshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return 13;
  }
  unlink(path);
  int stride = 32 * 4;
  if (ftruncate(fd, stride * 24) != 0) {
    close(fd);
    return 13;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * 24);
  close(fd);
  if (pool == NULL) {
    return 13;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, 32, 24, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (buf == NULL) {
    return 13;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 32, 24);
  wl_surface_commit(surface);
  for (int i = 0; i < 100; i++) {
    wl_display_roundtrip(dpy);
  }
  printf("wayland-probe: panel ok (top layer, exclusive 24)\n");
  return 0;
}

static int count_fds(void) {
  int n = 0;
  for (int fd = 0; fd < 4096; fd++) {
    if (fcntl(fd, F_GETFD) != -1) {
      n++;
    }
  }
  return n;
}

int main(int argc, char **argv) {
  const char *socket_name = getenv("WAYLAND_DISPLAY");
  int want_panel = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
      socket_name = argv[++i];
    } else if (strcmp(argv[i], "--panel") == 0) {
      want_panel = 1;
    } else {
      fprintf(stderr, "usage: %s [--socket NAME]\n", argv[0]);
      return 2;
    }
  }
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    printf("wayland-probe: connect failed (%s)\n",
           socket_name != NULL ? socket_name : "(null)");
    return 1;
  }
  int fds_open = count_fds();
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.xdg_name == 0 ||
      g.pres_name == 0) {
    printf("wayland-probe: missing globals compositor=%u shm=%u xdg=%u pres=%u\n",
           g.compositor_name, g.shm_name, g.xdg_name, g.pres_name);
    return 4;
  }
  struct wl_compositor *compositor = wl_registry_bind(
      reg, g.compositor_name, &wl_compositor_interface, 4);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  if (want_panel) {
    int prc = run_panel(dpy, reg, &g, compositor, shm);
    wl_display_disconnect(dpy);
    return prc;
  }
  struct wp_presentation *pres =
      wl_registry_bind(reg, g.pres_name, &wp_presentation_interface, 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  int w = 64, h = 64, stride = w * 4, size = stride * h;
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return 5;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/probeshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return 5;
  }
  unlink(path);
  if (ftruncate(fd, size) != 0) {
    close(fd);
    return 5;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
  close(fd);
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (pool == NULL || buf == NULL) {
    return 5;
  }

  if (want_panel) {
    int prc = run_panel(dpy, reg, &g, compositor, shm);
    wl_display_disconnect(dpy);
    return prc == 0 ? 0 : prc;
  }
  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.probe");
  xdg_toplevel_set_title(top, "td probe");
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0 || !xdg_configured) {
    return 6;
  }
  xdg_surface_ack_configure(xs, xdg_serial);

  struct pres_state ps;
  memset(&ps, 0, sizeof(ps));
  struct wp_presentation_feedback *fb = wp_presentation_feedback(pres, surface);
  wp_presentation_feedback_add_listener(fb, &fb_listener, &ps);
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, w, h);
  wl_surface_commit(surface);

  for (int i = 0; i < 500 && !ps.presented; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 7;
    }
    usleep(10000);
  }
  if (wl_display_get_error(dpy) != 0) {
    printf("wayland-probe: protocol error %u\n", wl_display_get_error(dpy));
    return 8;
  }
  if (!ps.presented) {
    printf("wayland-probe: no presented event\n");
    return 9;
  }
  printf("wayland-probe: ok presented nsec=%u refresh=%u fds=%d\n", ps.nsec,
         ps.refresh, fds_open);
  /* Tear the client objects down in protocol order. */
  wp_presentation_feedback_destroy(fb);
  wl_buffer_destroy(buf);
  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  wl_display_roundtrip(dpy);
  wl_display_disconnect(dpy);
  return 0;
}