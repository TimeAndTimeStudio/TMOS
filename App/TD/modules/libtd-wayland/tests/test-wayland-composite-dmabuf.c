/* test-wayland-composite-dmabuf.c — a real client dma-buf composited on the GPU.
 *
 * One forked libwayland-client child maps an xdg_toplevel whose buffer is a
 * genuine dma-buf (a memfd exported through /dev/udmabuf, passed over the
 * Wayland socket with zwp_linux_dmabuf_v1).  The parent (compositor) composites
 * the window scene through libtd-render's td_vkcomp, which imports the client's
 * dma-buf as a VkImage (VK_EXT_image_drm_format_modifier) and blits it on the
 * GPU with no CPU copy, then reads the frame back.  The test asserts the
 * client's colour landed in the composited pixels.
 *
 * This is the client-dmabuf -> GPU -> pixel junction: slice 11 proved
 * udmabuf -> vkcomp and slice 12 proved client-shm -> vkcomp, but not a real
 * client dma-buf flowing through the compositor.
 *
 * Exit 77 (skip) when /dev/udmabuf is unavailable; exit 0 (skip) when no Vulkan
 * ICD/device is available.
 */
#include <errno.h>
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
#include "xdg-shell-client-protocol.h"

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define DRM_FORMAT_ARGB8888 (('A') | ('R' << 8) | ('2' << 16) | ('4' << 24))

#define WIN_W 64
#define WIN_H 64
#define STRIDE (WIN_W * 4) /* == 256: satisfies RADV LINEAR pitch */
#define OUT_W 128
#define OUT_H 128

/* wl_shm/DRM ARGB8888 words are 0xAARRGGBB; in memory they are B,G,R,A. */
#define GREEN_ARGB 0xFF00FF00u /* opaque green */
/* Canonical 0xRRGGBBAA pixels returned by td_wl_server_composited_pixel(). */
#define EXPECT_GREEN 0x00FF00FFu
#define EXPECT_BLACK 0x000000FFu

struct c_globals {
  uint32_t compositor_name, compositor_version;
  uint32_t dmabuf_name, dmabuf_version;
  uint32_t xdg_name, xdg_version;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                         const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_compositor") == 0) {
    g->compositor_name = name;
    g->compositor_version = version;
  } else if (strcmp(interface, "zwp_linux_dmabuf_v1") == 0) {
    g->dmabuf_name = name;
    g->dmabuf_version = version;
  } else if (strcmp(interface, "xdg_wm_base") == 0) {
    g->xdg_name = name;
    g->xdg_version = version;
  }
}
static void c_reg_global_remove(void *data, struct wl_registry *reg,
                                uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener c_reg_listener = {
    .global = c_reg_global,
    .global_remove = c_reg_global_remove,
};

struct dmabuf_state {
  int modifier_for_argb;
};
static void dmabuf_format(void *data, struct zwp_linux_dmabuf_v1 *dmabuf,
                          uint32_t format) {
  (void)data;
  (void)dmabuf;
  (void)format;
}
static void dmabuf_modifier(void *data, struct zwp_linux_dmabuf_v1 *dmabuf,
                            uint32_t format, uint32_t hi, uint32_t lo) {
  (void)dmabuf;
  (void)hi;
  (void)lo;
  if (format == DRM_FORMAT_ARGB8888) {
    ((struct dmabuf_state *)data)->modifier_for_argb = 1;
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

struct xdg_state {
  uint32_t serial;
  int configured;
};
static void xdg_surf_configure(void *data, struct xdg_surface *s,
                               uint32_t serial) {
  (void)s;
  struct xdg_state *st = data;
  st->serial = serial;
  st->configured = 1;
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
static void top_bounds(void *data, struct xdg_toplevel *t, int32_t w,
                       int32_t h) {
  (void)data;
  (void)t;
  (void)w;
  (void)h;
}
static void top_caps(void *data, struct xdg_toplevel *t, struct wl_array *c) {
  (void)data;
  (void)t;
  (void)c;
}
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure,
    .close = top_close,
    .configure_bounds = top_bounds,
    .wm_capabilities = top_caps,
};
static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

/* Create a dma-buf whose pixels are all `argb`.  Returns the dma-buf fd or -1.
 * (udmabuf rejects F_SEAL_WRITE, so only protect against shrinking.) */
static int make_udmabuf_colored(size_t size, uint32_t argb) {
  int memfd = memfd_create("td-comp-dmabuf", MFD_ALLOW_SEALING | MFD_CLOEXEC);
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
  uint32_t *px = map;
  for (size_t i = 0; i < size / 4; i++) {
    px[i] = argb;
  }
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

/* Runs in the forked child.  Returns 0 on success, 77 to skip (no udmabuf). */
static int run_client(const char *socket_name, const char *app_id, int stop_fd) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &c_reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.compositor_name == 0 || g.dmabuf_name == 0 || g.xdg_name == 0) {
    return 4;
  }

  uint32_t cver = g.compositor_version < 4 ? g.compositor_version : 4;
  uint32_t dver = g.dmabuf_version < 3 ? g.dmabuf_version : 3;
  uint32_t xver = g.xdg_version < 6 ? g.xdg_version : 6;
  struct wl_compositor *compositor =
      wl_registry_bind(reg, g.compositor_name, &wl_compositor_interface, cver);
  struct zwp_linux_dmabuf_v1 *dmabuf =
      wl_registry_bind(reg, g.dmabuf_name, &zwp_linux_dmabuf_v1_interface, dver);
  struct xdg_wm_base *wm =
      wl_registry_bind(reg, g.xdg_name, &xdg_wm_base_interface, xver);
  xdg_wm_base_add_listener(wm, &wm_listener, NULL);
  struct dmabuf_state dmst = {0};
  zwp_linux_dmabuf_v1_add_listener(dmabuf, &dmabuf_listener, &dmst);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (!dmst.modifier_for_argb) {
    return 6;
  }

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surface);
  struct xdg_state xst;
  memset(&xst, 0, sizeof(xst));
  xdg_surface_add_listener(xs, &xdg_surf_listener, &xst);
  struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
  xdg_toplevel_add_listener(top, &top_listener, NULL);
  xdg_toplevel_set_title(top, app_id);
  xdg_toplevel_set_app_id(top, app_id);

  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 7;
  }
  if (!xst.configured) {
    return 8;
  }
  xdg_surface_ack_configure(xs, xst.serial);

  int dma = make_udmabuf_colored((size_t)STRIDE * WIN_H, GREEN_ARGB);
  if (dma < 0) {
    return 77; /* /dev/udmabuf unavailable: skip */
  }
  struct zwp_linux_buffer_params_v1 *params =
      zwp_linux_dmabuf_v1_create_params(dmabuf);
  struct params_state pst = {0};
  zwp_linux_buffer_params_v1_add_listener(params, &params_listener, &pst);
  zwp_linux_buffer_params_v1_add(params, dma, 0, 0, STRIDE, 0, 0);
  zwp_linux_buffer_params_v1_create(params, WIN_W, WIN_H, DRM_FORMAT_ARGB8888,
                                    0);
  close(dma);
  if (wl_display_roundtrip(dpy) < 0) {
    return 9;
  }
  if (pst.created == NULL || pst.failed) {
    return 10;
  }
  wl_surface_attach(surface, pst.created, 0, 0);
  wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
  wl_surface_commit(surface);
  if (wl_display_roundtrip(dpy) < 0) {
    return 11;
  }

  /* Stay mapped (and keep the buffer alive) until the parent is done. */
  char c;
  ssize_t n;
  do {
    n = read(stop_fd, &c, 1);
  } while (n < 0 && errno == EINTR);
  close(stop_fd);

  wl_buffer_destroy(pst.created);
  zwp_linux_buffer_params_v1_destroy(params);
  xdg_toplevel_destroy(top);
  xdg_surface_destroy(xs);
  wl_surface_destroy(surface);
  xdg_wm_base_destroy(wm);
  zwp_linux_dmabuf_v1_destroy(dmabuf);
  wl_compositor_destroy(compositor);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlcompdmabuf-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_dmabuf(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-compdmabuf"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int rel[2];
  CHECK_EQ_INT(pipe(rel), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    _exit(run_client("wayland-td-compdmabuf", "td.comp.dmabuf", rel[0]));
  }
  close(rel[0]);

  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_window_count(srv) >= 1) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK(mapped && "dmabuf window did not map in time");
  if (!mapped) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 1;
  }

  int crc = td_wl_server_composite(srv, OUT_W, OUT_H);
  if (crc == TD_ERR_NOTFOUND) {
    printf("test-wayland-composite-dmabuf: SKIP (no Vulkan ICD/device)\n");
    (void)write(rel[1], "x", 1);
    close(rel[1]);
    waitpid(pid, NULL, 0);
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 0;
  }
  CHECK_EQ_INT(crc, TD_OK);

  printf("test-wayland-composite-dmabuf: device '%s' software=%d\n",
         td_wl_server_composite_device(srv),
         td_wl_server_composite_is_software(srv));

  /* The imported client dma-buf's colour must land in the composited frame. */
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 10, 10), EXPECT_GREEN);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 40, 40), EXPECT_GREEN);
  CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 120, 120), EXPECT_BLACK);
  CHECK_EQ_INT(td_wl_server_composite_count(srv), 1);

  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  int status = 0;
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  int rc = WEXITSTATUS(status);
  if (rc == 77) {
    printf("test-wayland-composite-dmabuf: SKIP (/dev/udmabuf unavailable)\n");
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 0;
  }
  CHECK_EQ_INT(rc, 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-composite-dmabuf: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-composite-dmabuf: ok\n");
  return 0;
}
