/* test-wayland-dmabuf.c — a real libwayland-client imports real dma-bufs.
 *
 * The child allocates genuine dma-bufs with /dev/udmabuf (a memfd turned into a
 * dma-buf by the kernel), passes the fds over the Wayland socket through
 * zwp_linux_dmabuf_v1, and commits the resulting wl_buffer to a surface.  The
 * server (parent) validates the geometry, probes the fd with
 * DMA_BUF_IOCTL_SYNC, and records the committed buffer.
 *
 * Covered paths: `create` -> created(wl_buffer), `create_immed`, and the
 * non-fatal `failed` event for a plain memfd that is not a dma-buf.
 */
#include <fcntl.h>
#include <linux/udmabuf.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "linux-dmabuf-v1-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define DRM_FORMAT_ARGB8888 (('A') | ('R' << 8) | ('2' << 16) | ('4' << 24))
#define W 64
#define H 64
#define STRIDE (W * 4)

struct globals {
  uint32_t compositor_name, compositor_version;
  uint32_t dmabuf_name, dmabuf_version;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "zwp_linux_dmabuf_v1") == 0) {
    g->dmabuf_name = name;
    g->dmabuf_version = version;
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

struct dmabuf_state {
  int modifier_for_argb;
  int format_count;
};
static void dmabuf_format(void *data, struct zwp_linux_dmabuf_v1 *dmabuf,
                          uint32_t format) {
  (void)dmabuf;
  (void)format;
  ((struct dmabuf_state *)data)->format_count++;
}
static void dmabuf_modifier(void *data, struct zwp_linux_dmabuf_v1 *dmabuf,
                            uint32_t format, uint32_t hi, uint32_t lo) {
  (void)dmabuf;
  (void)hi;
  (void)lo;
  struct dmabuf_state *st = data;
  st->format_count++;
  if (format == DRM_FORMAT_ARGB8888) {
    st->modifier_for_argb = 1;
  }
}
static const struct zwp_linux_dmabuf_v1_listener dmabuf_listener = {
    .format = dmabuf_format,
    .modifier = dmabuf_modifier,
};

struct params_state {
  struct wl_buffer *created;
  int failed;
};
static void params_created(void *data, struct zwp_linux_buffer_params_v1 *p,
                           struct wl_buffer *buffer) {
  (void)p;
  ((struct params_state *)data)->created = buffer;
}
static void params_failed(void *data, struct zwp_linux_buffer_params_v1 *p) {
  (void)p;
  ((struct params_state *)data)->failed = 1;
}
static const struct zwp_linux_buffer_params_v1_listener params_listener = {
    .created = params_created,
    .failed = params_failed,
};

/* Turn a fresh memfd into a dma-buf via /dev/udmabuf.  Returns the dma-buf fd
 * or -1.  (udmabuf rejects F_SEAL_WRITE, so only protect against shrinking.) */
static int make_udmabuf(size_t size) {
  int memfd = memfd_create("td-dmabuf", MFD_ALLOW_SEALING | MFD_CLOEXEC);
  if (memfd < 0) {
    return -1;
  }
  if (ftruncate(memfd, (off_t)size) != 0) {
    close(memfd);
    return -1;
  }
  void *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
  if (map == MAP_FAILED) {
    close(memfd);
    return -1;
  }
  memset(map, 0x7f, size); /* fault the pages in before exporting */
  munmap(map, size);
  (void)fcntl(memfd, F_ADD_SEALS, F_SEAL_SHRINK);

  int dev = open("/dev/udmabuf", O_RDWR);
  if (dev < 0) {
    close(memfd);
    return -1;
  }
  struct udmabuf_create create = {
      .memfd = (__u32)memfd,
      .flags = UDMABUF_FLAGS_CLOEXEC,
      .offset = 0,
      .size = size,
  };
  int dma = ioctl(dev, UDMABUF_CREATE, &create);
  close(dev);
  close(memfd);
  return dma;
}

static int make_plain_memfd(size_t size) {
  int memfd = memfd_create("td-not-dmabuf", MFD_CLOEXEC);
  if (memfd < 0) {
    return -1;
  }
  if (ftruncate(memfd, (off_t)size) != 0) {
    close(memfd);
    return -1;
  }
  return memfd;
}

/* Runs in the forked child.  Return 0 on success, 77 to skip (no udmabuf). */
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
  if (g.compositor_name == 0 || g.dmabuf_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t dver = g.dmabuf_version < 3 ? g.dmabuf_version : 3;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct zwp_linux_dmabuf_v1 *dmabuf =
      wl_registry_bind(reg, g.dmabuf_name, &zwp_linux_dmabuf_v1_interface, dver);
  struct dmabuf_state dmst = {0};
  zwp_linux_dmabuf_v1_add_listener(dmabuf, &dmabuf_listener, &dmst);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (!dmst.modifier_for_argb) {
    return 6; /* server must advertise ARGB8888 + a modifier at v3 */
  }

  int dma = make_udmabuf((size_t)STRIDE * H);
  if (dma < 0) {
    return 77; /* /dev/udmabuf unavailable: skip */
  }

  struct wl_surface *surface = wl_compositor_create_surface(compositor);

  /* --- create -> created(wl_buffer) --- */
  struct zwp_linux_buffer_params_v1 *params =
      zwp_linux_dmabuf_v1_create_params(dmabuf);
  struct params_state pst = {0};
  zwp_linux_buffer_params_v1_add_listener(params, &params_listener, &pst);
  zwp_linux_buffer_params_v1_add(params, dma, 0, 0, STRIDE, 0, 0);
  zwp_linux_buffer_params_v1_create(params, W, H, DRM_FORMAT_ARGB8888, 0);
  close(dma);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }
  if (pst.created == NULL || pst.failed) {
    return 8;
  }

  wl_surface_attach(surface, pst.created, 0, 0);
  wl_surface_damage(surface, 0, 0, W, H);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 9;
  }
  wl_buffer_destroy(pst.created);
  zwp_linux_buffer_params_v1_destroy(params);

  /* --- create with a plain memfd -> non-fatal `failed` --- */
  int plain = make_plain_memfd((size_t)STRIDE * H);
  if (plain < 0) {
    return 10;
  }
  struct zwp_linux_buffer_params_v1 *bad =
      zwp_linux_dmabuf_v1_create_params(dmabuf);
  struct params_state badst = {0};
  zwp_linux_buffer_params_v1_add_listener(bad, &params_listener, &badst);
  zwp_linux_buffer_params_v1_add(bad, plain, 0, 0, STRIDE, 0, 0);
  zwp_linux_buffer_params_v1_create(bad, W, H, DRM_FORMAT_ARGB8888, 0);
  close(plain);
  if (wl_display_roundtrip(dpy) < 0) {
    return 11;
  }
  if (!badst.failed || badst.created != NULL) {
    return 12;
  }
  zwp_linux_buffer_params_v1_destroy(bad);

  /* --- create_immed -> wl_buffer by id, no event --- */
  dma = make_udmabuf((size_t)STRIDE * H);
  if (dma < 0) {
    return 77;
  }
  struct zwp_linux_buffer_params_v1 *immed =
      zwp_linux_dmabuf_v1_create_params(dmabuf);
  struct params_state imst = {0};
  zwp_linux_buffer_params_v1_add_listener(immed, &params_listener, &imst);
  zwp_linux_buffer_params_v1_add(immed, dma, 0, 0, STRIDE, 0, 0);
  struct wl_buffer *ibuf = zwp_linux_buffer_params_v1_create_immed(
      immed, W, H, DRM_FORMAT_ARGB8888, 0);
  close(dma);
  if (wl_display_roundtrip(dpy) < 0) {
    return 13;
  }
  if (imst.failed || ibuf == NULL) {
    return 14;
  }
  wl_surface_attach(surface, ibuf, 0, 0);
  wl_surface_damage(surface, 0, 0, W, H);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 15;
  }
  wl_buffer_destroy(ibuf);
  zwp_linux_buffer_params_v1_destroy(immed);

  wl_surface_destroy(surface);
  zwp_linux_dmabuf_v1_destroy(dmabuf);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wldmabuf-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);

  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_dmabuf(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_dmabuf(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_dmabuf(NULL), TD_ERR_INVALID);

  td_wl_dmabuf_info info;
  CHECK_EQ_INT(td_wl_server_last_dmabuf(srv, &info), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wl_server_last_dmabuf(srv, NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-dmabuf"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    _exit(run_client("wayland-td-dmabuf"));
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
    int rc = WEXITSTATUS(status);
    if (rc == 77) {
      printf("test-wayland-dmabuf: SKIP (/dev/udmabuf unavailable)\n");
      td_wl_server_detach(srv);
      td_loop_free(loop);
      td_wl_server_destroy(srv);
      rmdir(run_dir);
      return 0;
    }
    CHECK_EQ_INT(rc, 0);
  }

  CHECK(td_wl_server_dmabuf_buffer_count(srv) >= 2); /* create + create_immed */
  CHECK(td_wl_server_dmabuf_failed_count(srv) >= 1); /* plain memfd rejected */
  CHECK_EQ_INT(td_wl_server_last_dmabuf(srv, &info), TD_OK);
  CHECK_EQ_INT(info.width, W);
  CHECK_EQ_INT(info.height, H);
  CHECK_EQ_INT(info.drm_format, DRM_FORMAT_ARGB8888);
  CHECK_EQ_INT(info.plane_count, 1);
  CHECK_EQ_INT(info.planes[0].offset, 0);
  CHECK_EQ_INT(info.planes[0].stride, STRIDE);
  CHECK(info.planes[0].modifier == 0);
  CHECK(info.planes[0].is_dma_buf == 1);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-dmabuf: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-dmabuf: ok\n");
  return 0;
}