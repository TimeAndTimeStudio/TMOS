/* test-wayland-presentation.c — real libwayland-client exercises
 * presentation-time: request feedback, commit a frame and receive `presented`,
 * then check `discarded` for a no-buffer commit and for a destroyed surface.
 *
 * Timestamps are the server's synthetic CLOCK_MONOTONIC pacing (60 Hz), so the
 * client only checks the shape (non-zero seconds, valid nsec, refresh period,
 * increasing sequence, VSYNC flag) rather than a real vblank.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "presentation-time-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, shm_version;
  uint32_t pres_name, pres_version;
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
  } else if (strcmp(interface, "wp_presentation") == 0) {
    g->pres_name = name;
    g->pres_version = version;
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

struct fb_state {
  int presented;
  int discarded;
  uint64_t sec;
  uint32_t nsec;
  uint32_t refresh;
  uint64_t seq;
  uint32_t flags;
};

static void fb_sync_output(void *data, struct wp_presentation_feedback *fb,
                           struct wl_output *output) {
  (void)data;
  (void)fb;
  (void)output;
}
static void fb_presented(void *data, struct wp_presentation_feedback *fb,
                         uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec,
                         uint32_t refresh, uint32_t seq_hi, uint32_t seq_lo,
                         uint32_t flags) {
  (void)fb;
  struct fb_state *st = data;
  st->presented = 1;
  st->sec = ((uint64_t)sec_hi << 32) | sec_lo;
  st->nsec = nsec;
  st->refresh = refresh;
  st->seq = ((uint64_t)seq_hi << 32) | seq_lo;
  st->flags = flags;
}
static void fb_discarded(void *data, struct wp_presentation_feedback *fb) {
  (void)fb;
  ((struct fb_state *)data)->discarded = 1;
}
static const struct wp_presentation_feedback_listener fb_listener = {
    .sync_output = fb_sync_output,
    .presented = fb_presented,
    .discarded = fb_discarded,
};

struct buffer_state {
  int released;
};
static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((struct buffer_state *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/presshm-XXXXXX", rd);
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

/* Runs in the forked child.  Returns 0 on success. */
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
  if (g.compositor_name == 0 || g.shm_name == 0 || g.pres_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t sver = g.shm_version < 1 ? g.shm_version : 1;
  uint32_t pver = g.pres_version < 1 ? g.pres_version : 1;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct wl_shm *shm =
      wl_registry_bind(reg, g.shm_name, &wl_shm_interface, sver);
  struct wp_presentation *pres =
      wl_registry_bind(reg, g.pres_name, &wp_presentation_interface, pver);

  /* --- presented: feedback + shm commit --- */
  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct wl_buffer *buf = make_buffer(shm, 64, 64);
  if (buf == NULL) {
    return 5;
  }
  struct buffer_state bufst = {0};
  wl_buffer_add_listener(buf, &buffer_listener, &bufst);

  struct fb_state pst = {0};
  struct wp_presentation_feedback *fb = wp_presentation_feedback(pres, surface);
  wp_presentation_feedback_add_listener(fb, &fb_listener, &pst);
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 64, 64);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 6;
  }
  if (!pst.presented || pst.discarded) {
    return 7;
  }
  if (pst.sec == 0 || pst.nsec >= 1000000000u || pst.refresh == 0 ||
      pst.seq == 0 || pst.flags == 0) {
    return 8;
  }
  wp_presentation_feedback_destroy(fb);

  /* --- discarded: commit with no buffer --- */
  struct wl_surface *surface2 = wl_compositor_create_surface(compositor);
  struct fb_state dst = {0};
  struct wp_presentation_feedback *fb2 = wp_presentation_feedback(pres, surface2);
  wp_presentation_feedback_add_listener(fb2, &fb_listener, &dst);
  wl_surface_commit(surface2); /* no buffer */
  if (wl_display_roundtrip(dpy) < 0) {
    return 9;
  }
  if (!dst.discarded || dst.presented) {
    return 10;
  }
  wp_presentation_feedback_destroy(fb2);

  /* --- discarded: surface destroyed before presenting --- */
  struct wl_surface *surface3 = wl_compositor_create_surface(compositor);
  struct fb_state xst = {0};
  struct wp_presentation_feedback *fb3 = wp_presentation_feedback(pres, surface3);
  wp_presentation_feedback_add_listener(fb3, &fb_listener, &xst);
  wl_surface_destroy(surface3);
  if (wl_display_roundtrip(dpy) < 0) {
    return 11;
  }
  if (!xst.discarded || xst.presented) {
    return 12;
  }
  wp_presentation_feedback_destroy(fb3);

  wl_surface_destroy(surface2);
  wl_surface_destroy(surface);
  wl_buffer_destroy(buf);
  wp_presentation_destroy(pres);
  wl_shm_destroy(shm);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlpres-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_presentation(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_presentation(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_presentation(NULL), TD_ERR_INVALID);

  td_wl_presentation_info info;
  CHECK_EQ_INT(td_wl_server_last_presentation(srv, &info), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_last_presentation(srv, NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-pres"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-pres"));
  }

  int status = 0;
  int saw_child = 0;
  for (int i = 0; i < 800; i++) {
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

  CHECK(td_wl_server_presentation_feedback_count(srv) >= 3);
  CHECK(td_wl_server_presentation_presented_count(srv) >= 1);
  CHECK(td_wl_server_presentation_discarded_count(srv) >= 2);
  CHECK_EQ_INT(td_wl_server_last_presentation(srv, &info), TD_OK);
  CHECK(info.tv_sec > 0);
  CHECK(info.tv_nsec < 1000000000u);
  CHECK_EQ_INT(info.refresh_ns, TD_WL_PRESENTATION_REFRESH_NS);
  CHECK(info.seq >= 1);
  CHECK_EQ_INT(info.flags, 1 /* WP_PRESENTATION_FEEDBACK_KIND_VSYNC */);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-presentation: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-presentation: ok\n");
  return 0;
}