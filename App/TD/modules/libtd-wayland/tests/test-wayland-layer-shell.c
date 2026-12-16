/* test-wayland-layer-shell.c — wlr-layer-shell (zwlr_layer_shell_v1).
 *
 * A real libwayland-client child creates a layer surface (a top panel), sets its
 * anchor/size/exclusive-zone/namespace, does the initial commit, receives the
 * compositor's configure, acks it, then maps with an shm buffer.  The parent
 * pumps the server loop and asserts the observable state + the layer_at() hit
 * test.  The child reports the configure it saw over a pipe.
 */
#include <errno.h>
#include <fcntl.h>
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
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#define OUT_W 1920
#define OUT_H 1080
#define PANEL_H 32

struct g_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t ls_name, ls_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct g_globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
    g->shm_version = version;
  } else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
    g->ls_name = name;
    g->ls_version = version;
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

struct report {
  uint32_t configures;
  uint32_t closed;
  uint32_t serial;
  uint32_t width;
  uint32_t height;
};

struct ls_state {
  struct report r;
};

static void ls_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                         uint32_t serial, uint32_t width, uint32_t height) {
  (void)ls;
  struct ls_state *st = data;
  st->r.configures++;
  st->r.serial = serial;
  st->r.width = width;
  st->r.height = height;
}
static void ls_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
  (void)ls;
  ((struct ls_state *)data)->r.closed++;
}
static const struct zwlr_layer_surface_v1_listener ls_listener = {
    .configure = ls_configure,
    .closed = ls_closed,
};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/lsshm-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  int size = stride * h;
  if (ftruncate(fd, size) != 0) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
  close(fd);
  if (pool == NULL) {
    return NULL;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  return buf;
}

static int read_byte(int fd) {
  char c;
  ssize_t n;
  do {
    n = read(fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  return n == 1 ? (unsigned char)c : -1;
}

static int run_client(const char *socket_name, int cmd_fd, int resp_fd) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct g_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.shm_name == 0 || g.ls_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm =
      wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  struct zwlr_layer_shell_v1 *shell = wl_registry_bind(
      reg, g.ls_name, &zwlr_layer_shell_v1_interface, g.ls_version);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct zwlr_layer_surface_v1 *ls = zwlr_layer_shell_v1_get_layer_surface(
      shell, surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "td-panel");
  struct ls_state st;
  memset(&st, 0, sizeof(st));
  zwlr_layer_surface_v1_add_listener(ls, &ls_listener, &st);

  zwlr_layer_surface_v1_set_size(ls, 0, PANEL_H);
  zwlr_layer_surface_v1_set_anchor(
      ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
              ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
              ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_exclusive_zone(ls, PANEL_H);
  zwlr_layer_surface_v1_set_margin(ls, 0, 0, 0, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);

  /* Initial commit without a buffer; wait for the configure. */
  wl_surface_commit(surface);
  for (int i = 0; i < 200 && st.r.configures == 0; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 5;
    }
  }
  if (st.r.configures == 0) {
    return 6;
  }
  zwlr_layer_surface_v1_ack_configure(ls, st.r.serial);
  struct wl_buffer *buf = make_buffer(shm, OUT_W, PANEL_H);
  if (buf == NULL) {
    return 7;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, OUT_W, PANEL_H);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 8;
  }

  /* Report what we saw, then wait for the parent's quit. */
  if (write(resp_fd, &st.r, sizeof(st.r)) != (ssize_t)sizeof(st.r)) {
    return 9;
  }
  if (read_byte(cmd_fd) < 0) {
    return 10;
  }

  zwlr_layer_surface_v1_destroy(ls);
  wl_surface_destroy(surface);
  wl_buffer_destroy(buf);
  zwlr_layer_shell_v1_destroy(shell);
  wl_shm_destroy(shm);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

struct pctx {
  td_loop *loop;
  int cmd_fd;
  int resp_fd;
};

static int p_wait_report(struct pctx *c, struct report *out) {
  size_t got = 0;
  while (got < sizeof(*out)) {
    ssize_t n = read(c->resp_fd, (char *)out + got, sizeof(*out) - got);
    if (n > 0) {
      got += (size_t)n;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
      if (td_loop_run_once(c->loop, 20) < 0) {
        return -1;
      }
      continue;
    }
    return -1;
  }
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlls-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-ls"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  /* No layer surface yet. */
  CHECK_EQ_INT(td_wl_server_layer_surface_count(srv), 0);
  td_wl_layer_info li;
  CHECK_EQ_INT(td_wl_server_last_layer(srv, &li), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_layer_at(srv, 5, 5, &li), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_last_layer(srv, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_layer_at(srv, 0, 0, NULL), TD_ERR_INVALID);

  int cmd[2];
  int resp[2];
  CHECK_EQ_INT(pipe(cmd), 0);
  CHECK_EQ_INT(pipe(resp), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(cmd[1]);
    close(resp[0]);
    _exit(run_client("wayland-td-ls", cmd[0], resp[1]));
  }
  close(cmd[0]);
  close(resp[1]);
  CHECK_EQ_INT(fcntl(resp[0], F_SETFL, O_NONBLOCK), 0);

  struct pctx ctx = {.loop = loop, .cmd_fd = cmd[1], .resp_fd = resp[0]};

  struct report r;
  CHECK_EQ_INT(p_wait_report(&ctx, &r), 0);

  /* The client saw exactly one configure resolved from anchor + margins. */
  CHECK_EQ_INT(r.configures, 1);
  CHECK_EQ_INT(r.width, OUT_W);
  CHECK_EQ_INT(r.height, PANEL_H);
  CHECK(r.serial != 0);
  CHECK_EQ_INT(r.closed, 0);

  /* Server-side observable state. */
  CHECK_EQ_INT(td_wl_server_layer_surface_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_layer_surface_created_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_layer_configure_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_layer_ack_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_layer_mapped_count(srv), 1);

  CHECK_EQ_INT(td_wl_server_last_layer(srv, &li), TD_OK);
  CHECK_EQ_INT(li.layer, ZWLR_LAYER_SHELL_V1_LAYER_TOP);
  CHECK_EQ_INT(li.anchor, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                              ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                              ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  CHECK_EQ_INT(li.exclusive_zone, PANEL_H);
  CHECK_EQ_INT(li.width, 0);
  CHECK_EQ_INT(li.height, PANEL_H);
  CHECK_EQ_INT(li.configured, 1);
  CHECK_EQ_INT(li.acked, 1);
  CHECK_EQ_INT(li.mapped, 1);
  CHECK_EQ_INT(li.x, 0);
  CHECK_EQ_INT(li.y, 0);
  CHECK_EQ_INT(li.w, OUT_W);
  CHECK_EQ_INT(li.h, PANEL_H);
  CHECK(strcmp(li.namespace, "td-panel") == 0);

  /* Hit test: inside the panel vs. below it. */
  CHECK_EQ_INT(td_wl_server_layer_at(srv, 10, 10, &li), TD_OK);
  CHECK_EQ_INT(li.layer, ZWLR_LAYER_SHELL_V1_LAYER_TOP);
  CHECK_EQ_INT(td_wl_server_layer_at(srv, 10, PANEL_H + 5, &li),
               TD_ERR_NOTFOUND);

  /* Quit; the child tears its layer surface down cleanly. */
  CHECK_EQ_INT(write(ctx.cmd_fd, "q", 1), 1);
  close(cmd[1]);
  close(resp[0]);

  int status = 0;
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_layer_surface_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-layer-shell: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-layer-shell: ok\n");
  return 0;
}
