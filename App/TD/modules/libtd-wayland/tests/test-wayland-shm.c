/* test-wayland-shm.c — real libwayland-client exercises the core protocol:
 * bind wl_compositor + wl_shm, create a surface + region, make a shm pool and
 * buffer, attach + commit, and observe wl_buffer.release.
 *
 * The server runs in the parent; the client is a forked child so its blocking
 * wl_display_roundtrip() is serviced by the parent's td_loop_run_once().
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

struct globals {
  uint32_t compositor_name;
  uint32_t shm_name;
  uint32_t compositor_version;
  uint32_t shm_version;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "wl_shm") == 0) {
    g->shm_name = name;
    g->shm_version = version;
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

static int g_released = 0;

static void buf_release(void *data, struct wl_buffer *buffer) {
  (void)data;
  (void)buffer;
  g_released = 1;
}

static const struct wl_buffer_listener buf_listener = {
    .release = buf_release,
};

/* Runs in the forked child.  Returns a small exit code; 0 = success. */
static int run_client(const char *socket_name) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  if (reg == NULL) {
    return 3;
  }
  wl_registry_add_listener(reg, &reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 4;
  }
  if (g.compositor_name == 0 || g.shm_name == 0) {
    return 5;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  g.compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  g.shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  if (g.compositor == NULL || g.shm == NULL) {
    return 6;
  }

  struct wl_surface *surf = wl_compositor_create_surface(g.compositor);
  if (surf == NULL) {
    return 7;
  }

  /* Exercise wl_region too. */
  struct wl_region *region = wl_compositor_create_region(g.compositor);
  if (region == NULL) {
    return 8;
  }
  wl_region_add(region, 0, 0, 64, 64);
  wl_region_destroy(region);

  const char *rundir = getenv("XDG_RUNTIME_DIR");
  if (rundir == NULL) {
    return 9;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/shm-XXXXXX", rundir);
  int fd = mkstemp(path);
  if (fd < 0) {
    return 10;
  }
  unlink(path);
  const int W = 64, H = 64, STRIDE = W * 4, SIZE = STRIDE * H;
  if (ftruncate(fd, SIZE) != 0) {
    close(fd);
    return 11;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(g.shm, fd, SIZE);
  close(fd);
  if (pool == NULL) {
    return 12;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, W, H, STRIDE, WL_SHM_FORMAT_ARGB8888);
  if (buf == NULL) {
    return 13;
  }
  wl_buffer_add_listener(buf, &buf_listener, NULL);
  wl_shm_pool_destroy(pool); /* buffer keeps the mapping alive */

  wl_surface_attach(surf, buf, 0, 0);
  wl_surface_damage(surf, 0, 0, W, H);
  wl_surface_commit(surf);
  if (wl_display_roundtrip(dpy) < 0) { /* flush commit, receive release */
    return 14;
  }

  wl_buffer_destroy(buf);
  wl_surface_destroy(surf);
  wl_display_disconnect(dpy);
  return g_released ? 0 : 15;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlshm-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  /* install once, reject a second install */
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_core(NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-shm"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-shm"));
  }

  int status = 0;
  int saw_child = 0;
  for (int i = 0; i < 600; i++) { /* up to ~30 s */
    if (waitpid(pid, &status, WNOHANG) == pid) {
      saw_child = 1;
      break;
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

  /* The server recorded the committed shm buffer. */
  CHECK(td_wl_server_commit_count(srv) >= 1);
  CHECK(td_wl_server_buffer_count(srv) >= 1);
  td_wl_commit_info info;
  CHECK_EQ_INT(td_wl_server_last_commit(srv, &info), TD_OK);
  CHECK_EQ_INT(info.width, 64);
  CHECK_EQ_INT(info.height, 64);
  CHECK_EQ_INT(info.stride, 256);
  CHECK_EQ_INT((long)info.format, (long)WL_SHM_FORMAT_ARGB8888);

  /* queries guard against bad args / missing commit on a fresh server */
  CHECK_EQ_INT(td_wl_server_last_commit(NULL, &info), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_last_commit(srv, NULL), TD_ERR_INVALID);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-shm: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-shm: ok\n");
  return 0;
}