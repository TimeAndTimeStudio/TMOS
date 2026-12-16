/* test-wayland-output-geometry.c — output geometry comes from the real mode.
 *
 * The compositor calls td_wl_server_set_output_geometry() after opening a KMS
 * mode; this fixture checks that a real client then sees the same size/refresh
 * through both wl_output.mode and zxdg_output_v1.logical_size, instead of the
 * old hard-coded 1920x1080.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "xdg-output-unstable-v1-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define GW 1280
#define GH 800
#define GREF 75000u

struct globals {
  uint32_t output_name, xdg_name;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  (void)version;
  struct globals *g = data;
  if (strcmp(interface, "wl_output") == 0) {
    g->output_name = name;
  } else if (strcmp(interface, "zxdg_output_manager_v1") == 0) {
    g->xdg_name = name;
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

struct out_state {
  int mode_seen;
  int32_t w, h, refresh;
  char name[64];
};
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
                     int32_t w, int32_t h, int32_t refresh) {
  (void)o;
  (void)flags;
  struct out_state *st = data;
  st->mode_seen = 1;
  st->w = w;
  st->h = h;
  st->refresh = refresh;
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
  (void)o;
  snprintf(((struct out_state *)data)->name,
           sizeof(((struct out_state *)data)->name), "%s", name);
}
static void out_desc(void *data, struct wl_output *o, const char *desc) {
  (void)data;
  (void)o;
  (void)desc;
}
static const struct wl_output_listener out_listener = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_desc,
};

struct xo_state {
  int32_t lw, lh;
  int size_seen;
  char name[64];
};
static void xo_pos(void *data, struct zxdg_output_v1 *xo, int32_t x, int32_t y) {
  (void)data;
  (void)xo;
  (void)x;
  (void)y;
}
static void xo_size(void *data, struct zxdg_output_v1 *xo, int32_t w,
                    int32_t h) {
  (void)xo;
  struct xo_state *st = data;
  st->size_seen = 1;
  st->lw = w;
  st->lh = h;
}
static void xo_done(void *data, struct zxdg_output_v1 *xo) {
  (void)data;
  (void)xo;
}
static void xo_name(void *data, struct zxdg_output_v1 *xo, const char *name) {
  (void)xo;
  snprintf(((struct xo_state *)data)->name,
           sizeof(((struct xo_state *)data)->name), "%s", name);
}
static void xo_desc(void *data, struct zxdg_output_v1 *xo, const char *desc) {
  (void)data;
  (void)xo;
  (void)desc;
}
static const struct zxdg_output_v1_listener xo_listener = {
    .logical_position = xo_pos,
    .logical_size = xo_size,
    .done = xo_done,
    .name = xo_name,
    .description = xo_desc,
};

static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.output_name == 0 || g.xdg_name == 0) {
    return 4;
  }
  struct wl_output *out =
      wl_registry_bind(reg, g.output_name, &wl_output_interface, 4);
  struct out_state ost;
  memset(&ost, 0, sizeof(ost));
  wl_output_add_listener(out, &out_listener, &ost);
  struct zxdg_output_manager_v1 *mgr = wl_registry_bind(
      reg, g.xdg_name, &zxdg_output_manager_v1_interface, 3);
  struct zxdg_output_v1 *xo = zxdg_output_manager_v1_get_xdg_output(mgr, out);
  struct xo_state xst;
  memset(&xst, 0, sizeof(xst));
  zxdg_output_v1_add_listener(xo, &xo_listener, &xst);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (wl_display_get_error(dpy) != 0) {
    return 6;
  }
  int ok = ost.mode_seen && ost.w == GW && ost.h == GH &&
           ost.refresh == (int32_t)GREF && strcmp(ost.name, "TD-1") == 0 &&
           xst.size_seen && xst.lw == GW && xst.lh == GH &&
           strcmp(xst.name, "TD-1") == 0;
  return ok ? 0 : 7;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlgeo-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-geo"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  /* Invalid geometry is rejected and leaves the defaults untouched. */
  CHECK_EQ_INT(td_wl_server_set_output_geometry(NULL, GW, GH, GREF),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 0, GH, GREF),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, GW, -1, GREF),
               TD_ERR_INVALID);

  /* Real mode from the compositor's scanout path. */
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, GW, GH, GREF), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-geo"));
  }
  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 2000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(reaped);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  td_wl_output_info info;
  CHECK_EQ_INT(td_wl_server_last_xdg_output(srv, &info), TD_OK);
  CHECK_EQ_INT(info.width, GW);
  CHECK_EQ_INT(info.height, GH);
  CHECK(strcmp(info.name, "TD-1") == 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-output-geometry: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-output-geometry: ok\n");
  return 0;
}