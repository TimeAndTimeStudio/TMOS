/* test-wayland-presentation-scanout.c — wp_presentation bound to the real
 * page-flip clock.
 *
 * The server is switched to scanout mode, so a feedback from a buffer commit
 * must NOT be answered at commit time.  Only after the compositor reports a
 * completed page flip does the client receive `presented`, carrying the exact
 * CLOCK_MONOTONIC vblank timestamp, refresh period and sequence the compositor
 * supplied.  A commit without a buffer still gets `discarded` immediately.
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

#include "presentation-time-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define VB_NS 1234567890123ull /* 1234 s + 567890123 ns */
#define VB_SEC 1234ull
#define VB_NSEC 567890123u
#define VB_REFRESH 16666667u
#define VB_SEQ 7ull

struct globals {
  uint32_t compositor_name, shm_name, pres_name;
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

static struct wl_buffer *make_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/presSc-XXXXXX", rd);
  int fd = mkstemp(path);
  if (fd < 0) {
    return NULL;
  }
  unlink(path);
  int stride = w * 4;
  if (ftruncate(fd, stride * h) != 0) {
    close(fd);
    return NULL;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, stride * h);
  close(fd);
  if (pool == NULL) {
    return NULL;
  }
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  return buf;
}

/* Child: commit a buffer + feedback, wait for the compositor's flip to answer,
 * then commit without a buffer and expect discarded. */
static int run_client(const char *socket_name, int ready_fd) {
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
  struct wl_compositor *compositor = wl_registry_bind(
      reg, g.compositor_name, &wl_compositor_interface, 4);
  struct wl_shm *shm = wl_registry_bind(reg, g.shm_name, &wl_shm_interface, 1);
  struct wp_presentation *pres =
      wl_registry_bind(reg, g.pres_name, &wp_presentation_interface, 1);

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct wl_buffer *buf = make_buffer(shm, 16, 16);
  if (surface == NULL || buf == NULL) {
    return 5;
  }

  struct fb_state st;
  memset(&st, 0, sizeof(st));
  struct wp_presentation_feedback *fb = wp_presentation_feedback(pres, surface);
  wp_presentation_feedback_add_listener(fb, &fb_listener, &st);
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, 16, 16);
  wl_surface_commit(surface);
  if (write(ready_fd, "C", 1) != 1) {
    return 6;
  }
  /* The presented event can only arrive after the parent reports a flip. */
  for (int i = 0; i < 500 && !st.presented; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 7;
    }
  }
  if (!st.presented) {
    return 8;
  }
  if (st.sec != VB_SEC || st.nsec != VB_NSEC || st.refresh != VB_REFRESH ||
      st.seq != VB_SEQ || st.flags != 1) {
    return 9;
  }

  struct fb_state st2;
  memset(&st2, 0, sizeof(st2));
  struct wp_presentation_feedback *fb2 = wp_presentation_feedback(pres, surface);
  wp_presentation_feedback_add_listener(fb2, &fb_listener, &st2);
  wl_surface_attach(surface, NULL, 0, 0);
  wl_surface_commit(surface);
  for (int i = 0; i < 500 && !st2.discarded; i++) {
    if (wl_display_roundtrip(dpy) < 0) {
      return 10;
    }
  }
  if (!st2.discarded || st2.presented) {
    return 11;
  }
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlpresSc-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_presentation(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-pres-sc"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  /* Bind the real page-flip clock before any commit. */
  td_wl_server_presentation_use_scanout(srv);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(pfd[0]);
    _exit(run_client("wayland-td-pres-sc", pfd[1]));
  }
  close(pfd[1]);

  /* Wait for the client's buffer commit to be processed. */
  int committed = 0;
  for (int i = 0; i < 1000; i++) {
    if (td_wl_server_commit_count(srv) >= 1) {
      committed = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(committed && "client commit not seen");

  /* Nothing was presented yet: the compositor has not flipped a frame. */
  CHECK_EQ_INT(td_wl_server_presentation_presented_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_presentation_vblank_count(srv), 0);

  /* Report the (mockable) physical flip; the deferred feedback fires now. */
  CHECK_EQ_INT(td_wl_server_presentation_page_flipped(
                   srv, VB_NS, VB_REFRESH, VB_SEQ),
               1);
  CHECK_EQ_INT(td_wl_server_presentation_presented_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_presentation_vblank_count(srv), 1);

  td_wl_presentation_info info;
  CHECK_EQ_INT(td_wl_server_last_presentation(srv, &info), TD_OK);
  CHECK_EQ_INT((long)info.tv_sec, (long)VB_SEC);
  CHECK_EQ_INT(info.tv_nsec, VB_NSEC);
  CHECK_EQ_INT(info.refresh_ns, VB_REFRESH);
  CHECK_EQ_INT((long)info.seq, (long)VB_SEQ);
  CHECK_EQ_INT(info.flags, 1);

  /* Drive the client's second (no-buffer) commit and its discard. */
  int exited = 0;
  int status = 0;
  for (int i = 0; i < 1000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!exited) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(exited && "client did not finish");
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);
  CHECK(td_wl_server_presentation_discarded_count(srv) >= 1);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-presentation-scanout: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-presentation-scanout: ok\n");
  return 0;
}