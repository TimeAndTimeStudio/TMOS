/* qemu-egl-client.c — a minimal weston-simple-egl-style client for the M2
 * "real EGL/Wayland client on screen" gate.
 *
 * Connects to a running td-compositor, maps one xdg_toplevel, creates an EGL
 * window surface on it (Mesa, Wayland platform), and renders `--frames N`
 * animated GLES2 clears with eglSwapBuffers (one wl_surface commit per frame).
 * Prints the EGL/GL renderer and frame count; exits 0 only when N swaps
 * completed and the Wayland connection saw no protocol error.
 *
 * Built by tools/qemu-m1-guest.sh only for the QEMU gate; it is not part of
 * any TD module and is never linked by the compositor.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include "presentation-time-client-protocol.h"
#include "xdg-shell-client-protocol.h"

struct globals {
  uint32_t compositor_name, xdg_name, pres_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  (void)version;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
  } else if (strcmp(interface, "wp_presentation") == 0) {
    g->pres_name = name;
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

static int g_presented;
static void fb_sync_output(void *data, struct wp_presentation_feedback *fb,
                           struct wl_output *o) {
  (void)data;
  (void)fb;
  (void)o;
}
static void fb_presented(void *data, struct wp_presentation_feedback *fb,
                         uint32_t sh, uint32_t sl, uint32_t nsec, uint32_t r,
                         uint32_t qh, uint32_t ql, uint32_t f) {
  (void)data;
  (void)fb;
  (void)sh;
  (void)sl;
  (void)nsec;
  (void)r;
  (void)qh;
  (void)ql;
  (void)f;
  g_presented = 1;
}
static void fb_discarded(void *data, struct wp_presentation_feedback *fb) {
  (void)data;
  (void)fb;
}
static const struct wp_presentation_feedback_listener fb_listener = {
    .sync_output = fb_sync_output,
    .presented = fb_presented,
    .discarded = fb_discarded,
};

int main(int argc, char **argv) {
  const char *socket_name = getenv("WAYLAND_DISPLAY");
  int frames = 30;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
      socket_name = argv[++i];
    } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      frames = atoi(argv[++i]);
    } else {
      fprintf(stderr, "usage: %s [--socket NAME] [--frames N]\n", argv[0]);
      return 2;
    }
  }
  if (frames <= 0) {
    frames = 1;
  }
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    printf("egl-client: connect failed\n");
    return 1;
  }
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0 || g.compositor_name == 0 ||
      g.xdg_name == 0) {
    printf("egl-client: missing compositor/xdg_wm_base\n");
    return 3;
  }
  struct wl_compositor *compositor = wl_registry_bind(
      reg, g.compositor_name, &wl_compositor_interface, 4);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, 1);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);

  PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
      (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress(
          "eglGetPlatformDisplayEXT");
  EGLDisplay edpy = EGL_NO_DISPLAY;
  if (get_platform_display != NULL) {
    edpy = get_platform_display(EGL_PLATFORM_WAYLAND_EXT, dpy, NULL);
  }
  if (edpy == EGL_NO_DISPLAY) {
    edpy = eglGetDisplay((EGLNativeDisplayType)dpy);
  }
  if (edpy == EGL_NO_DISPLAY || !eglInitialize(edpy, NULL, NULL)) {
    printf("egl-client: eglInitialize failed (0x%x)\n", eglGetError());
    return 4;
  }
  if (!eglBindAPI(EGL_OPENGL_ES_API)) {
    printf("egl-client: eglBindAPI failed\n");
    return 4;
  }
  const EGLint cfg_attr[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                             EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                             EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                             EGL_NONE};
  EGLConfig cfg;
  EGLint ncfg = 0;
  if (!eglChooseConfig(edpy, cfg_attr, &cfg, 1, &ncfg) || ncfg < 1) {
    printf("egl-client: no EGL config\n");
    return 5;
  }
  EGLint n = 0;
  eglGetConfigAttrib(edpy, cfg, EGL_NATIVE_VISUAL_ID, &n);
  printf("egl-client: EGL %d.%d, visual=0x%x\n", eglQueryString(edpy,
         EGL_VERSION) ? 1 : 0, 0, n);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  xdg_surface_add_listener(xs, &xs_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, "td.eglprobe");
  xdg_toplevel_set_title(top, "TD EGL probe");
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0 || !xdg_configured) {
    printf("egl-client: no xdg configure\n");
    return 6;
  }
  xdg_surface_ack_configure(xs, xdg_serial);

  struct wp_presentation *pres = NULL;
  if (g.pres_name != 0) {
    pres = wl_registry_bind(reg, g.pres_name, &wp_presentation_interface, 1);
    struct wp_presentation_feedback *fb = wp_presentation_feedback(pres, surface);
    wp_presentation_feedback_add_listener(fb, &fb_listener, NULL);
  }

  struct wl_egl_window *eglwin = wl_egl_window_create(surface, 320, 240);
  if (eglwin == NULL) {
    printf("egl-client: wl_egl_window_create failed\n");
    return 7;
  }
  EGLSurface esurf = EGL_NO_SURFACE;
  PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC create_platform_window =
      (PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC)eglGetProcAddress(
          "eglCreatePlatformWindowSurfaceEXT");
  if (create_platform_window != NULL) {
    esurf = create_platform_window(edpy, cfg, (void *)eglwin, NULL);
  }
  if (esurf == EGL_NO_SURFACE) {
    esurf = eglCreateWindowSurface(edpy, cfg, (EGLNativeWindowType)eglwin, NULL);
  }
  if (esurf == EGL_NO_SURFACE) {
    printf("egl-client: eglCreateWindowSurface failed (0x%x)\n", eglGetError());
    return 8;
  }
  const EGLint ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  EGLContext ectx = eglCreateContext(edpy, cfg, EGL_NO_CONTEXT, ctx_attr);
  if (ectx == EGL_NO_CONTEXT || !eglMakeCurrent(edpy, esurf, esurf, ectx)) {
    printf("egl-client: context/current failed\n");
    return 9;
  }
  printf("egl-client: GL_RENDERER=%s GL_VERSION=%s\n",
         (const char *)glGetString(GL_RENDERER),
         (const char *)glGetString(GL_VERSION));
  fflush(stdout);
  eglSwapInterval(edpy, 1);
  int rendered = 0;
  for (int i = 0; i < frames; i++) {
    float t = (float)i / (float)frames;
    glViewport(0, 0, 320, 240);
    glClearColor(0.1f + 0.8f * t, 0.2f, 0.9f - 0.8f * t, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!eglSwapBuffers(edpy, esurf)) {
      printf("egl-client: eglSwapBuffers failed at %d (0x%x)\n", i,
             eglGetError());
      break;
    }
    wl_display_flush(dpy);
    while (wl_display_prepare_read(dpy) != 0) {
      wl_display_dispatch_pending(dpy);
    }
    wl_display_read_events(dpy);
    wl_display_dispatch_pending(dpy);
    rendered++;
  }
  /* The feedback was queued before the first swap; a real page flip must
   * have presented one of these frames. */
  int have_pres = pres != NULL;
  for (int i = 0; i < 150 && have_pres && !g_presented; i++) {
    wl_display_roundtrip(dpy);
    usleep(20000);
  }
  printf("egl-client: presentation bound=%d\n", have_pres);
  int err = wl_display_get_error(dpy);
  printf("egl-client: frames=%d/%d presented=%d protocol_error=%d\n", rendered,
         frames, g_presented, err);
  eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroySurface(edpy, esurf);
  eglDestroyContext(edpy, ectx);
  eglTerminate(edpy);
  wl_egl_window_destroy(eglwin);
  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  wl_display_flush(dpy);
  wl_display_disconnect(dpy);
  return (rendered == frames && g_presented && err == 0) ? 0 : 10;
}