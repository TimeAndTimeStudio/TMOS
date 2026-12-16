/* test-wayland-integration-leak.c — multi-client integration + FD-leak gate.
 *
 * Three real libwayland clients run against one server that advertises the
 * full M2 global set:
 *
 *   A  target app: shm toplevel, presentation feedback, DnD drop receiver
 *   B  source app: shm toplevel, wl_data_source, start_drag
 *   C  GPU app:    shm toplevel plus (when /dev/udmabuf exists) a dma-buf
 *                  buffer through zwp_linux_dmabuf_v1, presentation feedback
 *
 * The parent (compositor) drives the scene, moves the pointer over A, runs a
 * real DnD drop, and reports a page flip so the deferred presentation
 * feedback fires.  Each client checks wl_display_get_error() and exits 0 only
 * when its protocol flow completed.  Finally the server must release every
 * window/data object and return to its pre-client /proc/self/fd count.
 */
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>

#include "linux-dmabuf-v1-client-protocol.h"
#include "presentation-time-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define IT_PAYLOAD "integration-payload"
#define DRM_FORMAT_ARGB8888 0x34325241u
#define UDMABUF_CREATE _IOW('u', 0x42, struct udmabuf_create_req)

struct udmabuf_create_req {
  uint32_t memfd;
  uint32_t flags;
  uint64_t offset;
  uint64_t size;
};

static int g_cmd_fd = -1;
static struct wl_display *g_dpy;

/* ------------------------------------------------------------ registry */

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t shm_name, xdg_name, seat_name, mgr_name, pres_name, dmabuf_name;
  int have_pres, have_dmabuf;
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
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
  } else if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
  } else if (strcmp(interface, "wl_data_device_manager") == 0) {
    g->mgr_name = name;
  } else if (strcmp(interface, "wp_presentation") == 0) {
    g->pres_name = name;
    g->have_pres = 1;
  } else if (strcmp(interface, "zwp_linux_dmabuf_v1") == 0) {
    g->dmabuf_name = name;
    g->have_dmabuf = 1;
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

/* --------------------------------------------------------------- common */

struct conn {
  struct wl_display *dpy;
  struct wl_registry *reg;
  struct globals g;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct xdg_wm_base *wm;
  struct wl_seat *seat;
  struct wl_data_device_manager *mgr;
  struct wl_data_device *dev;
  struct wp_presentation *pres;
  struct zwp_linux_dmabuf_v1 *dmabuf;
};

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  (void)data;
  (void)seat;
  (void)caps;
}
static void seat_name_ev(void *data, struct wl_seat *seat, const char *name) {
  (void)data;
  (void)seat;
  (void)name;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name_ev,
};

static uint32_t xdg_serial;
static int xdg_configured;
static void xdg_surf_configure(void *data, struct xdg_surface *s, uint32_t serial) {
  (void)data;
  (void)s;
  xdg_serial = serial;
  xdg_configured = 1;
}
static const struct xdg_surface_listener xdg_surf_listener = {
    .configure = xdg_surf_configure,
};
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

static int conn_open(struct conn *c, const char *socket_name, int want_dnd) {
  memset(c, 0, sizeof(*c));
  c->dpy = wl_display_connect(socket_name);
  if (c->dpy == NULL) {
    return 1;
  }
  g_dpy = c->dpy;
  c->reg = wl_display_get_registry(c->dpy);
  wl_registry_add_listener(c->reg, &reg_listener, &c->g);
  if (wl_display_roundtrip(c->dpy) < 0) {
    return 2;
  }
  if (c->g.compositor_name == 0 || c->g.shm_name == 0 || c->g.xdg_name == 0) {
    return 3;
  }
  uint32_t cver = c->g.compositor_version < 4 ? c->g.compositor_version : 4;
  c->compositor = wl_registry_bind(c->reg, c->g.compositor_name,
                                   &wl_compositor_interface, cver);
  c->shm = wl_registry_bind(c->reg, c->g.shm_name, &wl_shm_interface, 1);
  c->wm = wl_registry_bind(c->reg, c->g.xdg_name, &xdg_wm_base_interface, 1);
  xdg_wm_base_add_listener(c->wm, &wm_listener, NULL);
  if (want_dnd) {
    if (c->g.seat_name == 0 || c->g.mgr_name == 0) {
      return 4;
    }
    c->seat = wl_registry_bind(c->reg, c->g.seat_name, &wl_seat_interface, 3);
    wl_seat_add_listener(c->seat, &seat_listener, NULL);
    c->mgr = wl_registry_bind(c->reg, c->g.mgr_name,
                              &wl_data_device_manager_interface, 3);
    c->dev = wl_data_device_manager_get_data_device(c->mgr, c->seat);
  }
  if (c->g.have_pres) {
    c->pres = wl_registry_bind(c->reg, c->g.pres_name,
                               &wp_presentation_interface, 1);
  }
  if (c->g.have_dmabuf) {
    c->dmabuf = wl_registry_bind(c->reg, c->g.dmabuf_name,
                                 &zwp_linux_dmabuf_v1_interface, 3);
  }
  return 0;
}

static struct wl_buffer *shm_buffer(struct wl_shm *shm, int w, int h) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  if (rd == NULL) {
    return NULL;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/itshm-XXXXXX", rd);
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

/* dma-buf through /dev/udmabuf, or NULL when unavailable. */
static struct wl_buffer *dmabuf_buffer(struct conn *c, int w, int h) {
  if (c->dmabuf == NULL) {
    return NULL;
  }
  int udm = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
  if (udm < 0) {
    return NULL;
  }
  int mfd = memfd_create("it-dmabuf", MFD_CLOEXEC);
  if (mfd < 0) {
    close(udm);
    return NULL;
  }
  int stride = w * 4;
  if (ftruncate(mfd, stride * h) != 0) {
    close(mfd);
    close(udm);
    return NULL;
  }
  struct udmabuf_create_req req = {
      .memfd = (uint32_t)mfd, .flags = 0, .offset = 0, .size = (uint64_t)stride * h};
  int dfd = ioctl(udm, UDMABUF_CREATE, &req);
  close(udm);
  close(mfd);
  if (dfd < 0) {
    return NULL;
  }
  struct zwp_linux_buffer_params_v1 *params =
      zwp_linux_dmabuf_v1_create_params(c->dmabuf);
  zwp_linux_buffer_params_v1_add(params, dfd, 0, 0, (uint32_t)stride, 0, 0);
  struct wl_buffer *buf = zwp_linux_buffer_params_v1_create_immed(
      params, w, h, DRM_FORMAT_ARGB8888, 0);
  zwp_linux_buffer_params_v1_destroy(params);
  close(dfd);
  return buf;
}

static int map_toplevel(struct conn *c, const char *app_id, int w, int h,
                        struct wl_buffer *buf, struct wl_surface **out) {
  struct wl_surface *surface = wl_compositor_create_surface(c->compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(c->wm, surface);
  xdg_configured = 0;
  xdg_surface_add_listener(xs, &xdg_surf_listener, NULL);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_app_id(top, app_id);
  xdg_toplevel_set_title(top, app_id);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(c->dpy) < 0 || !xdg_configured) {
    return -1;
  }
  xdg_surface_ack_configure(xs, xdg_serial);
  if (buf == NULL) {
    buf = shm_buffer(c->shm, w, h);
  }
  if (buf == NULL) {
    return -1;
  }
  wl_surface_attach(surface, buf, 0, 0);
  wl_surface_damage(surface, 0, 0, w, h);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(c->dpy) < 0) {
    return -1;
  }
  if (out != NULL) {
    *out = surface;
  }
  return 0;
}

/* ------------------------------------------------------------ presented */

struct pres_state {
  int presented;
  int discarded;
};
static void fb_sync_output(void *data, struct wp_presentation_feedback *fb,
                           struct wl_output *o) {
  (void)data;
  (void)fb;
  (void)o;
}
static void fb_presented(void *data, struct wp_presentation_feedback *fb,
                         uint32_t sh, uint32_t sl, uint32_t ns, uint32_t r,
                         uint32_t qh, uint32_t ql, uint32_t f) {
  (void)fb;
  (void)sh;
  (void)sl;
  (void)ns;
  (void)r;
  (void)qh;
  (void)ql;
  (void)f;
  ((struct pres_state *)data)->presented = 1;
}
static void fb_discarded(void *data, struct wp_presentation_feedback *fb) {
  (void)fb;
  ((struct pres_state *)data)->discarded = 1;
}
static const struct wp_presentation_feedback_listener fb_listener = {
    .sync_output = fb_sync_output,
    .presented = fb_presented,
    .discarded = fb_discarded,
};

/* ------------------------------------------------------- DnD listeners */

struct target_state {
  int enters, drops, mime_count, got_payload;
  struct wl_data_offer *offer;
};

static void t_offer_mime(void *data, struct wl_data_offer *o,
                         const char *mime_type) {
  (void)o;
  (void)mime_type;
  ((struct target_state *)data)->mime_count++;
}
static void t_offer_source_actions(void *data, struct wl_data_offer *o,
                                   uint32_t actions) {
  (void)data;
  (void)o;
  (void)actions;
}
static void t_offer_action(void *data, struct wl_data_offer *o,
                           uint32_t action) {
  (void)data;
  (void)o;
  (void)action;
}
static const struct wl_data_offer_listener target_offer_listener = {
    .offer = t_offer_mime,
    .source_actions = t_offer_source_actions,
    .action = t_offer_action,
};

static void t_dev_data_offer(void *data, struct wl_data_device *dev,
                             struct wl_data_offer *id) {
  (void)dev;
  struct target_state *st = data;
  st->offer = id;
  if (id != NULL) {
    wl_data_offer_add_listener(id, &target_offer_listener, st);
  }
}
static void t_dev_enter(void *data, struct wl_data_device *dev, uint32_t serial,
                        struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y,
                        struct wl_data_offer *id) {
  (void)dev;
  (void)serial;
  (void)surface;
  (void)x;
  (void)y;
  struct target_state *st = data;
  st->enters++;
  st->offer = id;
  if (id != NULL) {
    wl_data_offer_set_actions(id, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                              WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  }
}
static void t_dev_leave(void *data, struct wl_data_device *dev) {
  (void)dev;
  (void)data;
}
static void t_dev_motion(void *data, struct wl_data_device *dev, uint32_t time,
                         wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)dev;
  (void)time;
  (void)x;
  (void)y;
}
static void t_dev_drop(void *data, struct wl_data_device *dev) {
  (void)dev;
  struct target_state *st = data;
  st->drops++;
  if (st->offer == NULL) {
    return;
  }
  int p[2];
  if (pipe(p) != 0) {
    return;
  }
  wl_data_offer_accept(st->offer, 0, "text/plain");
  wl_data_offer_receive(st->offer, "text/plain", p[1]);
  close(p[1]);
  if (g_dpy != NULL) {
    wl_display_flush(g_dpy);
  }
  char buf[64];
  ssize_t n = read(p[0], buf, sizeof(buf) - 1);
  close(p[0]);
  if (n > 0 && (size_t)n == strlen(IT_PAYLOAD) &&
      memcmp(buf, IT_PAYLOAD, (size_t)n) == 0) {
    st->got_payload = 1;
  }
  wl_data_offer_finish(st->offer);
  wl_data_offer_destroy(st->offer);
  st->offer = NULL;
}
static void t_dev_selection(void *data, struct wl_data_device *dev,
                            struct wl_data_offer *id) {
  (void)data;
  (void)dev;
  (void)id;
}
static const struct wl_data_device_listener target_dev_listener = {
    .data_offer = t_dev_data_offer,
    .enter = t_dev_enter,
    .leave = t_dev_leave,
    .motion = t_dev_motion,
    .drop = t_dev_drop,
    .selection = t_dev_selection,
};

struct source_state {
  int cancels, drop_performed, finished;
};
static void s_src_target(void *data, struct wl_data_source *s,
                         const char *mime_type) {
  (void)data;
  (void)s;
  (void)mime_type;
}
static void s_src_send(void *data, struct wl_data_source *s,
                       const char *mime_type, int32_t fd) {
  (void)data;
  (void)s;
  (void)mime_type;
  ssize_t ignored = write(fd, IT_PAYLOAD, strlen(IT_PAYLOAD));
  (void)ignored;
  close(fd);
}
static void s_src_cancelled(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->cancels++;
}
static void s_src_drop_performed(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->drop_performed++;
}
static void s_src_finished(void *data, struct wl_data_source *s) {
  (void)s;
  ((struct source_state *)data)->finished++;
}
static void s_src_action(void *data, struct wl_data_source *s, uint32_t a) {
  (void)data;
  (void)s;
  (void)a;
}
static const struct wl_data_source_listener source_listener = {
    .target = s_src_target,
    .send = s_src_send,
    .cancelled = s_src_cancelled,
    .dnd_drop_performed = s_src_drop_performed,
    .dnd_finished = s_src_finished,
    .action = s_src_action,
};

/* --------------------------------------------------------------- clients */

static int run_target(const char *socket_name) {
  struct conn c;
  if (conn_open(&c, socket_name, 1) != 0) {
    return 2;
  }
  struct target_state st;
  memset(&st, 0, sizeof(st));
  wl_data_device_add_listener(c.dev, &target_dev_listener, &st);
  struct pres_state ps;
  memset(&ps, 0, sizeof(ps));

  struct wl_surface *surface = NULL;
  struct wl_buffer *buf = shm_buffer(c.shm, 64, 64);
  if (buf == NULL || map_toplevel(&c, "td.it.target", 64, 64, buf, &surface) != 0) {
    return 3;
  }
  if (c.pres != NULL) {
    struct wp_presentation_feedback *fb = wp_presentation_feedback(c.pres, surface);
    wp_presentation_feedback_add_listener(fb, &fb_listener, &ps);
    wl_surface_attach(surface, buf, 0, 0);
    wl_surface_damage(surface, 0, 0, 64, 64);
    wl_surface_commit(surface);
  }
  for (int i = 0; i < 2000; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 4;
    }
    if (st.got_payload && (c.pres == NULL || ps.presented)) {
      break;
    }
  }
  if (wl_display_get_error(c.dpy) != 0) {
    return 5;
  }
  if (st.enters < 1 || st.drops != 1 || !st.got_payload) {
    return 6;
  }
  if (c.pres != NULL && !ps.presented) {
    return 7;
  }
  return 0;
}

static int run_source(const char *socket_name) {
  struct conn c;
  if (conn_open(&c, socket_name, 1) != 0) {
    return 2;
  }
  struct source_state st;
  memset(&st, 0, sizeof(st));
  struct wl_data_source *src = wl_data_device_manager_create_data_source(c.mgr);
  wl_data_source_add_listener(src, &source_listener, &st);
  wl_data_source_offer(src, "text/plain");
  wl_data_source_set_actions(src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  struct wl_surface *origin = NULL;
  struct wl_buffer *buf = shm_buffer(c.shm, 64, 64);
  if (buf == NULL ||
      map_toplevel(&c, "td.it.source", 64, 64, buf, &origin) != 0) {
    return 3;
  }
  char cmd;
  if (read(g_cmd_fd, &cmd, 1) != 1 || cmd != 'D') {
    return 4;
  }
  wl_data_device_start_drag(c.dev, src, origin, NULL, 0);
  for (int i = 0; i < 2000 && st.finished == 0; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 5;
    }
  }
  if (wl_display_get_error(c.dpy) != 0) {
    return 6;
  }
  if (st.finished != 1 || st.drop_performed != 1) {
    return 7;
  }
  return 0;
}

/* Third client: shm or dma-buf commit + presentation, then disconnect. */
static int run_gpu(const char *socket_name) {
  struct conn c;
  if (conn_open(&c, socket_name, 0) != 0) {
    return 2;
  }
  struct pres_state ps;
  memset(&ps, 0, sizeof(ps));
  struct wl_buffer *buf = dmabuf_buffer(&c, 64, 64);
  int used_dmabuf = buf != NULL;
  if (buf == NULL) {
    buf = shm_buffer(c.shm, 64, 64);
  }
  struct wl_surface *surface = NULL;
  if (buf == NULL || map_toplevel(&c, "td.it.gpu", 64, 64, buf, &surface) != 0) {
    return 3;
  }
  if (c.pres != NULL) {
    struct wp_presentation_feedback *fb = wp_presentation_feedback(c.pres, surface);
    wp_presentation_feedback_add_listener(fb, &fb_listener, &ps);
    wl_surface_attach(surface, buf, 0, 0);
    wl_surface_damage(surface, 0, 0, 64, 64);
    wl_surface_commit(surface);
  }
  for (int i = 0; i < 2000; i++) {
    if (wl_display_roundtrip(c.dpy) < 0) {
      return 4;
    }
    if (c.pres == NULL || ps.presented) {
      break;
    }
  }
  if (wl_display_get_error(c.dpy) != 0) {
    return 5;
  }
  if (c.pres != NULL && !ps.presented) {
    return 6;
  }
  printf("it-gpu: %s\n", used_dmabuf ? "dmabuf" : "shm");
  fflush(stdout);
  return 0;
}

/* ---------------------------------------------------------------- parent */

static int count_fds(void) {
  DIR *d = opendir("/proc/self/fd");
  if (d == NULL) {
    return -1;
  }
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_name[0] != '.') {
      n++;
    }
  }
  closedir(d);
  return n;
}

/* Run the loop once and report a synthetic page flip whenever a client commit
 * produced new content, so deferred presentation feedback fires. */
static uint64_t g_last_commits = 0;
static uint64_t g_flip_seq = 0;
static void pump(td_loop *loop, td_wl_server *srv) {
  CHECK(td_loop_run_once(loop, 20) >= 0);
  uint64_t commits = td_wl_server_commit_count(srv);
  if (commits != g_last_commits) {
    g_last_commits = commits;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    (void)td_wl_server_presentation_page_flipped(srv, ns, 16666667u,
                                                 ++g_flip_seq);
  }
}

static void wait_exit(td_loop *loop, td_wl_server *srv, pid_t pid, int *st) {
  for (int i = 0; i < 3000; i++) {
    if (waitpid(pid, st, WNOHANG) == pid) {
      return;
    }
    pump(loop, srv);
  }
  kill(pid, SIGKILL);
  waitpid(pid, st, 0);
}

int main(void) {
  char run_dir[] = "/tmp/td-wlit-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);
  g_cmd_fd = pfd[0];

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_dmabuf(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_presentation(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_decoration(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_viewporter(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_fractional_scale(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_single_pixel_buffer(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_cursor_shape(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_data_device(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_primary_selection(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_activation(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_pointer_constraints(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_relative_pointer(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-it"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);
  td_wl_server_presentation_use_scanout(srv);

  pid_t pt = fork();
  CHECK(pt >= 0);
  if (pt == 0) {
    close(pfd[0]);
    _exit(run_target("wayland-td-it"));
  }
  pid_t pgs = fork();
  CHECK(pgs >= 0);
  if (pgs == 0) {
    /* Keep the command pipe read end: run_source blocks on it. */
    _exit(run_source("wayland-td-it"));
  }
  pid_t pg = fork();
  CHECK(pg >= 0);
  if (pg == 0) {
    close(pfd[0]);
    _exit(run_gpu("wayland-td-it"));
  }
  close(pfd[0]);
  /* Baseline after the parent dropped its copy of the command pipe and before
   * any client object exists. */
  int fds_before = count_fds();
  CHECK(fds_before > 0);

  /* Three toplevels: target, source, gpu. */
  int mapped = 0;
  for (int i = 0; i < 2000; i++) {
    if (td_wl_server_window_count(srv) >= 3) {
      mapped = 1;
      break;
    }
    pump(loop, srv);
  }
  CHECK(mapped && "three client windows did not map");

  /* Aim at the target window only. */
  int32_t tx = -1, ty = -1;
  uint64_t wn = td_wl_server_window_count(srv);
  for (uint64_t i = 0; i < wn; i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) == TD_OK &&
        strcmp(wi.app_id, "td.it.target") == 0) {
      tx = wi.x;
      ty = wi.y;
      break;
    }
  }
  CHECK(tx >= 0 && ty >= 0);
  (void)td_wl_server_seat_pointer_motion(srv, 1, tx + 4, ty + 4);
  CHECK_EQ_INT(write(pfd[1], "D", 1), 1);

  int entered = 0;
  for (int i = 0; i < 2000; i++) {
    if (td_wl_server_drag_enter_count(srv) >= 1) {
      entered = 1;
      break;
    }
    pump(loop, srv);
  }
  CHECK(entered && "drag did not enter the target");
  (void)td_wl_server_seat_pointer_motion(srv, 2, tx + 5, ty + 5);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(
                   srv, 3, 0x110, WL_POINTER_BUTTON_STATE_RELEASED),
               1);

  int st_t = 0, st_s = 0, st_g = 0;
  wait_exit(loop, srv, pt, &st_t);
  wait_exit(loop, srv, pgs, &st_s);
  wait_exit(loop, srv, pg, &st_g);
  CHECK(WIFEXITED(st_t));
  CHECK_EQ_INT(WEXITSTATUS(st_t), 0);
  CHECK(WIFEXITED(st_s));
  CHECK_EQ_INT(WEXITSTATUS(st_s), 0);
  CHECK(WIFEXITED(st_g));
  CHECK_EQ_INT(WEXITSTATUS(st_g), 0);

  CHECK_EQ_INT(td_wl_server_drag_drop_count(srv), 1);
  CHECK_EQ_INT(td_wl_server_drag_finished_count(srv), 1);
  CHECK(td_wl_server_presentation_presented_count(srv) >= 2);

  /* Let the server reap every client resource. */
  int cleaned = 0;
  for (int i = 0; i < 1000; i++) {
    pump(loop, srv);
    if (td_wl_server_window_count(srv) == 0 &&
        td_wl_server_data_offer_count(srv) == 0 &&
        td_wl_server_data_source_count(srv) == 0 &&
        td_wl_server_data_device_count(srv) == 0) {
      cleaned = 1;
      break;
    }
  }
  CHECK(cleaned && "client objects were not released");
  CHECK_EQ_INT(td_wl_server_client_count(srv), 0);

  int fds_after = count_fds();
  printf("integration: fds %d -> %d, presented=%llu windows=%llu\n", fds_before,
         fds_after,
         (unsigned long long)td_wl_server_presentation_presented_count(srv),
         (unsigned long long)td_wl_server_window_count(srv));
  CHECK_EQ_INT(fds_after, fds_before);

  close(pfd[1]);
  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-integration-leak: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-integration-leak: ok\n");
  return 0;
}