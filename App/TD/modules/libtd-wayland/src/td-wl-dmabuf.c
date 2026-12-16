/* td-wl-dmabuf.c — linux-dmabuf (zwp_linux_dmabuf_v1) for libtd-wayland.
 *
 * Lets clients hand us real dma-buf file descriptors and turn them into
 * wl_buffers:
 *
 *   zwp_linux_dmabuf_v1 (v3) -> zwp_linux_buffer_params_v1
 *                                   .add(fd, plane, offset, stride, modifier)
 *                                   .create(...)   -> created(wl_buffer)
 *                                   .create_immed(...) -> wl_buffer by id
 *
 * We advertise two linear ARGB8888/XRGB8888 formats.  `add` keeps the received
 * dma-buf fd (libwayland hands ownership to the request handler); the buffer
 * closes all plane fds when its last reference is dropped.  Import validation
 * checks the geometry and confirms the fd really is a dma-buf with
 * DMA_BUF_IOCTL_SYNC before accepting it.
 */
#include "td-wl-internal.h"

#include <linux/dma-buf.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "linux-dmabuf-v1-server-protocol.h"
#include "td-error.h"

/* DRM fourcc codes we accept (kept local: we do not link libdrm). */
#define TD_DRM_FOURCC(a, b, c, d)                                              \
  ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) |              \
   ((uint32_t)(d) << 24))
#define TD_DRM_FORMAT_ARGB8888 TD_DRM_FOURCC('A', 'R', '2', '4')
#define TD_DRM_FORMAT_XRGB8888 TD_DRM_FOURCC('X', 'R', '2', '4')
#define TD_DRM_FORMAT_MOD_LINEAR 0ull

struct td_wl_dmabuf_params {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  int used;          /* create/create_immed already called */
  uint32_t plane_mask;
  int n_planes;      /* highest plane index + 1 */
  int fd[TD_WL_MAX_PLANES];
  uint32_t offset[TD_WL_MAX_PLANES];
  uint32_t stride[TD_WL_MAX_PLANES];
  uint64_t modifier[TD_WL_MAX_PLANES];
};

/* ------------------------------------------------------------------ format */

static void send_formats(struct wl_resource *res, uint32_t version) {
  static const uint32_t formats[] = {TD_DRM_FORMAT_ARGB8888,
                                     TD_DRM_FORMAT_XRGB8888};
  for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
    if (version >= 3) {
      /* modifier event carries the full 64-bit layout token */
      zwp_linux_dmabuf_v1_send_modifier(
          res, formats[i], (uint32_t)(TD_DRM_FORMAT_MOD_LINEAR >> 32),
          (uint32_t)TD_DRM_FORMAT_MOD_LINEAR);
    } else {
      zwp_linux_dmabuf_v1_send_format(res, formats[i]);
    }
  }
}

/* ------------------------------------------------------------- validation */

static int is_dma_buf(int fd) {
  struct dma_buf_sync sync = {.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ};
  if (ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync) != 0) {
    return 0;
  }
  sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
  (void)ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
  return 1;
}

/* Build a dmabuf-backed td_wl_buffer from the collected params.
 * Returns 0 with *out set, -1 after posting a fatal protocol error, or 1 for a
 * soft (runtime) import failure the caller reports with the `failed` event. */
static int build_buffer(struct td_wl_dmabuf_params *p, int32_t width,
                        int32_t height, uint32_t format, uint32_t flags,
                        struct td_wl_buffer **out) {
  *out = NULL;
  struct wl_resource *res = p->resource;
  if (p->used) {
    wl_resource_post_error(res, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED,
                           "params object already used");
    return -1;
  }
  p->used = 1;

  if (width <= 0 || height <= 0) {
    wl_resource_post_error(
        res, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS,
        "non-positive dimensions");
    return -1;
  }
  if (format != TD_DRM_FORMAT_ARGB8888 && format != TD_DRM_FORMAT_XRGB8888) {
    wl_resource_post_error(res,
                           ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT,
                           "unsupported DRM format");
    return -1;
  }
  if (p->n_planes != 1) {
    wl_resource_post_error(res, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
                           "expected exactly one plane");
    return -1;
  }
  if ((uint64_t)p->stride[0] < (uint64_t)width * 4ull) {
    wl_resource_post_error(res,
                           ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                           "stride smaller than one row");
    return -1;
  }
  int fd = p->fd[0];
  if (!is_dma_buf(fd)) {
    return 1; /* not a dma-buf — report via `failed` */
  }
  off_t size = lseek(fd, 0, SEEK_END);
  if (size > 0 && (uint64_t)p->offset[0] + (uint64_t)p->stride[0] *
                                                (uint64_t)height >
                      (uint64_t)size) {
    wl_resource_post_error(res,
                           ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                           "plane does not fit the dma-buf");
    return -1;
  }

  struct td_wl_buffer *buf = calloc(1, sizeof(*buf));
  if (buf == NULL) {
    wl_client_post_no_memory(wl_resource_get_client(res));
    return -1;
  }
  for (int i = 0; i < TD_WL_MAX_PLANES; i++) {
    buf->planes[i].fd = -1;
  }
  buf->refs = 1;
  buf->kind = TD_WL_BUFFER_DMABUF;
  buf->width = width;
  buf->height = height;
  buf->format = format;
  buf->flags = flags;
  buf->stride = (int32_t)p->stride[0];
  buf->n_planes = 1;
  buf->planes[0].fd = fd;
  buf->planes[0].offset = p->offset[0];
  buf->planes[0].stride = p->stride[0];
  buf->planes[0].modifier = p->modifier[0];
  buf->planes[0].is_dma_buf = 1;
  p->fd[0] = -1; /* ownership moved into the buffer */
  *out = buf;
  return 0;
}

/* ---------------------------------------------------------- buffer_params */

static void params_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void params_add(struct wl_client *client, struct wl_resource *res,
                       int32_t fd, uint32_t plane_idx, uint32_t offset,
                       uint32_t stride, uint32_t modifier_hi,
                       uint32_t modifier_lo) {
  (void)client;
  struct td_wl_dmabuf_params *p = wl_resource_get_user_data(res);
  if (plane_idx >= TD_WL_MAX_PLANES) {
    close(fd);
    wl_resource_post_error(res, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX,
                           "plane index out of bounds");
    return;
  }
  if ((p->plane_mask & (1u << plane_idx)) != 0) {
    close(fd);
    wl_resource_post_error(res, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET,
                           "plane index already set");
    return;
  }
  p->plane_mask |= 1u << plane_idx;
  p->fd[plane_idx] = fd;
  p->offset[plane_idx] = offset;
  p->stride[plane_idx] = stride;
  p->modifier[plane_idx] =
      ((uint64_t)modifier_hi << 32) | (uint64_t)modifier_lo;
  if ((int)plane_idx + 1 > p->n_planes) {
    p->n_planes = (int)plane_idx + 1;
  }
}

static void params_finish(struct wl_client *client, struct td_wl_dmabuf_params *p,
                          uint32_t buffer_id, int immediate, int32_t width,
                          int32_t height, uint32_t format, uint32_t flags) {
  struct td_wl_buffer *buf = NULL;
  int rc = build_buffer(p, width, height, format, flags, &buf);
  if (rc != 0) {
    if (rc == 1) {
      p->srv->dmabuf_failed++;
      zwp_linux_buffer_params_v1_send_failed(p->resource);
    }
    return;
  }

  struct wl_resource *bres;
  if (immediate) {
    bres = td_wl_buffer_publish(client, 1, buffer_id, buf);
    if (bres == NULL) {
      td_wl_buffer_unref(buf);
      wl_client_post_no_memory(client);
      return;
    }
  } else {
    bres = td_wl_buffer_publish(client, 1, 0, buf);
    if (bres == NULL) {
      td_wl_buffer_unref(buf);
      wl_client_post_no_memory(client);
      return;
    }
    zwp_linux_buffer_params_v1_send_created(p->resource, bres);
  }
  p->srv->dmabuf_buffers++;
}

static void params_create(struct wl_client *client, struct wl_resource *res,
                          int32_t width, int32_t height, uint32_t format,
                          uint32_t flags) {
  struct td_wl_dmabuf_params *p = wl_resource_get_user_data(res);
  params_finish(client, p, 0, 0, width, height, format, flags);
}

static void params_create_immed(struct wl_client *client,
                                struct wl_resource *res, uint32_t buffer_id,
                                int32_t width, int32_t height, uint32_t format,
                                uint32_t flags) {
  struct td_wl_dmabuf_params *p = wl_resource_get_user_data(res);
  params_finish(client, p, buffer_id, 1, width, height, format, flags);
}

static void params_set_sampling_device(struct wl_client *client,
                                       struct wl_resource *res,
                                       struct wl_array *device) {
  (void)client;
  (void)res;
  (void)device; /* only reachable at v6 feedback; we advertise v3 */
}

static void params_resource_destroy(struct wl_resource *res) {
  struct td_wl_dmabuf_params *p = wl_resource_get_user_data(res);
  if (p == NULL) {
    return;
  }
  for (int i = 0; i < TD_WL_MAX_PLANES; i++) {
    if (p->fd[i] >= 0) {
      close(p->fd[i]);
    }
  }
  free(p);
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy = params_destroy,
    .add = params_add,
    .create = params_create,
    .create_immed = params_create_immed,
    .set_sampling_device = params_set_sampling_device,
};

/* ------------------------------------------------------ zwp_linux_dmabuf */

static void dmabuf_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void dmabuf_create_params(struct wl_client *client,
                                 struct wl_resource *res, uint32_t params_id) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_dmabuf_params *p = calloc(1, sizeof(*p));
  if (p == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  for (int i = 0; i < TD_WL_MAX_PLANES; i++) {
    p->fd[i] = -1;
  }
  struct wl_resource *pres = wl_resource_create(
      client, &zwp_linux_buffer_params_v1_interface,
      wl_resource_get_version(res), params_id);
  if (pres == NULL) {
    free(p);
    wl_client_post_no_memory(client);
    return;
  }
  p->srv = srv;
  p->resource = pres;
  wl_resource_set_implementation(pres, &params_impl, p,
                                 params_resource_destroy);
}

static void dmabuf_get_default_feedback(struct wl_client *client,
                                        struct wl_resource *res, uint32_t id) {
  (void)res;
  (void)id;
  wl_client_post_implementation_error(
      client, "linux-dmabuf feedback requires version 4");
}

static void dmabuf_get_surface_feedback(struct wl_client *client,
                                        struct wl_resource *res, uint32_t id,
                                        struct wl_resource *surface) {
  (void)res;
  (void)id;
  (void)surface;
  wl_client_post_implementation_error(
      client, "linux-dmabuf feedback requires version 4");
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = dmabuf_destroy,
    .create_params = dmabuf_create_params,
    .get_default_feedback = dmabuf_get_default_feedback,
    .get_surface_feedback = dmabuf_get_surface_feedback,
};

static void bind_dmabuf(struct wl_client *client, void *data, uint32_t version,
                        uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 3) {
    version = 3; /* feedback (v4+) is a later slice */
  }
  struct wl_resource *res = wl_resource_create(
      client, &zwp_linux_dmabuf_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &dmabuf_impl, srv, NULL);
  send_formats(res, version);
}

/* --------------------------------------------------------------- install */

int td_wl_server_install_dmabuf(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->dmabuf_installed) {
    return TD_ERR_BUSY;
  }
  srv->dmabuf_global = wl_global_create(
      srv->display, &zwp_linux_dmabuf_v1_interface, 3, srv, bind_dmabuf);
  if (srv->dmabuf_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->dmabuf_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_dmabuf_buffer_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dmabuf_buffers : 0;
}

uint64_t td_wl_server_dmabuf_failed_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dmabuf_failed : 0;
}

void td_wl_dmabuf_remember(struct td_wl_server *srv,
                           const struct td_wl_buffer *buf) {
  srv->have_dmabuf = 1;
  srv->last_dmabuf.width = buf->width;
  srv->last_dmabuf.height = buf->height;
  srv->last_dmabuf.drm_format = buf->format;
  srv->last_dmabuf.flags = buf->flags;
  int n = buf->n_planes;
  if (n > TD_WL_DMABUF_MAX_PLANES) {
    n = TD_WL_DMABUF_MAX_PLANES;
  }
  srv->last_dmabuf.plane_count = n;
  for (int i = 0; i < n; i++) {
    srv->last_dmabuf.planes[i].offset = buf->planes[i].offset;
    srv->last_dmabuf.planes[i].stride = buf->planes[i].stride;
    srv->last_dmabuf.planes[i].modifier = buf->planes[i].modifier;
    srv->last_dmabuf.planes[i].is_dma_buf = buf->planes[i].is_dma_buf;
  }
}

int td_wl_server_last_dmabuf(const td_wl_server *srv, td_wl_dmabuf_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_dmabuf) {
    return TD_ERR_NOTFOUND;
  }
  *out = srv->last_dmabuf;
  return TD_OK;
}