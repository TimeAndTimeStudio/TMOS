/* test-wayland-multi-output.c — several wl_outputs + xdg-output + hotplug.
 *
 * The parent adds a second virtual output (TD-2 at 1920,0) before the client
 * connects.  A real client binds both wl_output globals and an xdg-output per
 * output, checks names/positions/sizes, then signals readiness.  The parent
 * removes TD-2 and the client must see the global go away.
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

#define OW 1920
#define OH 1080
#define O2W 1280
#define O2H 800

struct out_state {
  int geometry_seen;
  int32_t gx, gy, gw, gh;
  int mode_seen;
  int32_t mw, mh, refresh;
  char name[64];
  int logical_seen;
  int32_t lx, ly, lw, lh;
  char xname[64];
};

struct reg_state {
  uint32_t names[8];
  int count;
  uint32_t xdg_name;
  int removed[8];
  int removed_count;
  uint32_t removed_names[8];
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  (void)version;
  struct reg_state *st = data;
  if (strcmp(interface, "wl_output") == 0 && st->count < 8) {
    st->names[st->count++] = name;
  } else if (strcmp(interface, "zxdg_output_manager_v1") == 0) {
    st->xdg_name = name;
  }
}
static void reg_global_remove(void *data, struct wl_registry *reg,
                              uint32_t name) {
  (void)reg;
  struct reg_state *st = data;
  if (st->removed_count < 8) {
    st->removed_names[st->removed_count++] = name;
  }
}
static const struct wl_registry_listener reg_listener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static void o_geometry(void *data, struct wl_output *o, int32_t x, int32_t y,
                       int32_t pw, int32_t ph, int32_t subpixel,
                       const char *make, const char *model, int32_t transform) {
  (void)o;
  (void)pw;
  (void)ph;
  (void)subpixel;
  (void)make;
  (void)model;
  (void)transform;
  struct out_state *st = data;
  st->geometry_seen = 1;
  st->gx = x;
  st->gy = y;
}
static void o_mode(void *data, struct wl_output *o, uint32_t flags, int32_t w,
                   int32_t h, int32_t refresh) {
  (void)o;
  (void)flags;
  struct out_state *st = data;
  st->mode_seen = 1;
  st->mw = w;
  st->mh = h;
  st->refresh = refresh;
}
static void o_done(void *data, struct wl_output *o) {
  (void)data;
  (void)o;
}
static void o_scale(void *data, struct wl_output *o, int32_t f) {
  (void)data;
  (void)o;
  (void)f;
}
static void o_name(void *data, struct wl_output *o, const char *name) {
  (void)o;
  snprintf(((struct out_state *)data)->name,
           sizeof(((struct out_state *)data)->name), "%s", name);
}
static void o_desc(void *data, struct wl_output *o, const char *d) {
  (void)data;
  (void)o;
  (void)d;
}
static const struct wl_output_listener o_listener = {
    .geometry = o_geometry,
    .mode = o_mode,
    .done = o_done,
    .scale = o_scale,
    .name = o_name,
    .description = o_desc,
};

static void x_pos(void *data, struct zxdg_output_v1 *xo, int32_t x, int32_t y) {
  (void)xo;
  struct out_state *st = data;
  st->logical_seen = 1;
  st->lx = x;
  st->ly = y;
}
static void x_size(void *data, struct zxdg_output_v1 *xo, int32_t w, int32_t h) {
  (void)xo;
  struct out_state *st = data;
  st->logical_seen = 1;
  st->lw = w;
  st->lh = h;
}
static void x_done(void *data, struct zxdg_output_v1 *xo) {
  (void)data;
  (void)xo;
}
static void x_name(void *data, struct zxdg_output_v1 *xo, const char *name) {
  (void)xo;
  snprintf(((struct out_state *)data)->xname,
           sizeof(((struct out_state *)data)->xname), "%s", name);
}
static void x_desc(void *data, struct zxdg_output_v1 *xo, const char *d) {
  (void)data;
  (void)xo;
  (void)d;
}
static const struct zxdg_output_v1_listener x_listener = {
    .logical_position = x_pos,
    .logical_size = x_size,
    .done = x_done,
    .name = x_name,
    .description = x_desc,
};

static int run_client_real(const char *socket_name, int ready_fd) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct reg_state rs;
  memset(&rs, 0, sizeof(rs));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &rs);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (rs.count != 2 || rs.xdg_name == 0) {
    return 4;
  }
  struct zxdg_output_manager_v1 *mgr = wl_registry_bind(
      reg, rs.xdg_name, &zxdg_output_manager_v1_interface, 3);
  struct out_state st[2];
  memset(st, 0, sizeof(st));
  struct wl_output *outs[2];
  for (int i = 0; i < 2; i++) {
    outs[i] = wl_registry_bind(reg, rs.names[i], &wl_output_interface, 4);
    wl_output_add_listener(outs[i], &o_listener, &st[i]);
    struct zxdg_output_v1 *xo =
        zxdg_output_manager_v1_get_xdg_output(mgr, outs[i]);
    zxdg_output_v1_add_listener(xo, &x_listener, &st[i]);
  }
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  int idx1 = -1, idx2 = -1;
  for (int i = 0; i < 2; i++) {
    if (strcmp(st[i].name, "TD-1") == 0) {
      idx1 = i;
    } else if (strcmp(st[i].name, "TD-2") == 0) {
      idx2 = i;
    }
  }
  if (idx1 < 0 || idx2 < 0) {
    return 6;
  }
  struct out_state *a = &st[idx1];
  struct out_state *b = &st[idx2];
  int ok = a->geometry_seen && a->gx == 0 && a->mode_seen && a->mw == OW &&
           a->mh == OH && a->logical_seen && a->lx == 0 && a->ly == 0 &&
           a->lw == OW && a->lh == OH && strcmp(a->xname, "TD-1") == 0 &&
           b->geometry_seen && b->gx == OW && b->mode_seen && b->mw == O2W &&
           b->mh == O2H && b->logical_seen && b->lx == OW && b->ly == 0 &&
           b->lw == O2W && b->lh == O2H && strcmp(b->xname, "TD-2") == 0 &&
           b->refresh == 60000;
  if (!ok) {
    return 7;
  }
  if (write(ready_fd, "R", 1) != 1) {
    return 8;
  }
  uint32_t removed_name = rs.names[idx2];
  int saw_remove = 0;
  for (int i = 0; i < 500; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 9;
    }
    for (int j = 0; j < rs.removed_count; j++) {
      if (rs.removed_names[j] == removed_name) {
        saw_remove = 1;
      }
    }
    if (saw_remove) {
      break;
    }
  }
  return (saw_remove && wl_display_get_error(dpy) == 0) ? 0 : 10;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlmulti-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_output(srv, "TD-2", OW, 0, O2W, O2H, 60000,
                                       NULL),
               TD_OK);
  CHECK_EQ_INT(td_wl_server_add_output(srv, "bad", 0, 0, 0, 10, 60000, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_output_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_output_at(srv, 10, 10), 1);
  CHECK_EQ_INT(td_wl_server_output_at(srv, OW + 10, 10), 2);
  CHECK_EQ_INT(td_wl_server_output_at(srv, 5000, 5000), 0);

  td_wl_output_desc d;
  CHECK_EQ_INT(td_wl_server_output_info(srv, 1, &d), TD_OK);
  CHECK(strcmp(d.name, "TD-2") == 0);
  CHECK_EQ_INT(d.x, OW);
  CHECK_EQ_INT(d.width, O2W);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-multi"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(pfd[0]);
    _exit(run_client_real("wayland-td-multi", pfd[1]));
  }
  close(pfd[1]);
  int flags = fcntl(pfd[0], F_GETFL, 0);
  if (flags >= 0) {
    (void)fcntl(pfd[0], F_SETFL, flags | O_NONBLOCK);
  }

  int ready = 0;
  int child_status = 0;
  int child_exited = 0;
  for (int i = 0; i < 2000; i++) {
    char c = 0;
    ssize_t n = read(pfd[0], &c, 1);
    if (n == 1) {
      ready = 1;
      break;
    }
    if (waitpid(pid, &child_status, WNOHANG) == pid) {
      child_exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!ready) {
    if (child_exited) {
      fprintf(stderr, "multi-output client exited early: %d\n", child_status);
    }
    CHECK(ready && "client did not finish its output checks");
    if (!child_exited) {
      kill(pid, SIGKILL);
      waitpid(pid, NULL, 0);
    }
    return 1;
  }

  CHECK_EQ_INT(td_wl_server_remove_output(srv, 2), TD_OK);
  CHECK_EQ_INT(td_wl_server_output_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_remove_output(srv, 99), TD_ERR_NOTFOUND);

  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 3000; i++) {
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

  close(pfd[0]);
  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-multi-output: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-multi-output: ok\n");
  return 0;
}