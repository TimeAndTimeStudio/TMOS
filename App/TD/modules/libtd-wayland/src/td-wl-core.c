/* td-wl-core.c — core Wayland protocol objects for libtd-wayland (phase M2).
 *
 * Implements the minimum server-side object set a shm client needs to present
 * a frame:
 *
 *   wl_compositor (v4)  -> wl_surface, wl_region
 *   wl_shm (v1)         -> wl_shm_pool -> wl_buffer
 *
 * `wl_surface.commit` copies the pending buffer's geometry into the server (so
 * later slices can render it), sends `wl_buffer.release` (we keep no reference
 * after commit) and fires any pending frame callback.  The shm pool is mmap'd
 * read-only; buffer objects are refcounted so they outlive a destroyed pool.
 */
#include "td-wl-internal.h"

#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#include "td-error.h"

/* ------------------------------------------------------------------ region */

static void region_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void region_add(struct wl_client *client, struct wl_resource *res,
                       int32_t x, int32_t y, int32_t width, int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}

static void region_subtract(struct wl_client *client, struct wl_resource *res,
                            int32_t x, int32_t y, int32_t width,
                            int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}

static const struct wl_region_interface region_impl = {
    .destroy = region_destroy,
    .add = region_add,
    .subtract = region_subtract,
};

/* ------------------------------------------------------------------ buffer */

static void buffer_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_buffer_interface buffer_impl = {
    .destroy = buffer_destroy,
};

/* ------------------------------------------------------------- shm (pool) */

static void pool_unref(struct td_wl_pool *pool);

void td_wl_buffer_unref(struct td_wl_buffer *buf) {
  if (buf == NULL || --buf->refs > 0) {
    return;
  }
  if (buf->pool != NULL) {
    pool_unref(buf->pool);
  }
  for (int i = 0; i < buf->n_planes; i++) {
    if (buf->planes[i].fd >= 0) {
      close(buf->planes[i].fd);
    }
  }
  free(buf);
}

void td_wl_buffer_ref(struct td_wl_buffer *buf) {
  if (buf != NULL) {
    buf->refs++;
  }
}

static void pool_unref(struct td_wl_pool *pool) {
  if (pool == NULL || --pool->refs > 0) {
    return;
  }
  if (pool->data != NULL && pool->data != MAP_FAILED) {
    munmap(pool->data, pool->size);
  }
  free(pool);
}

static void buffer_resource_destroy(struct wl_resource *res) {
  struct td_wl_buffer *buf = wl_resource_get_user_data(res);
  if (buf == NULL) {
    return;
  }
  buf->resource = NULL; /* client is gone; no more release events */
  td_wl_buffer_unref(buf);
}

/* Create the wl_buffer resource for `buf` (ownership of `buf` is transferred to
 * the resource).  `id` may be 0 to let libwayland allocate a server-side id
 * (used for the linux-dmabuf `created` event).  Returns the resource, or NULL
 * on allocation failure (leaving ownership of `buf` with the caller). */
struct wl_resource *td_wl_buffer_publish(struct wl_client *client, int version,
                                         uint32_t id, struct td_wl_buffer *buf) {
  struct wl_resource *bres =
      wl_resource_create(client, &wl_buffer_interface, version, id);
  if (bres == NULL) {
    return NULL;
  }
  buf->refs = 1;
  buf->resource = bres;
  wl_resource_set_implementation(bres, &buffer_impl, buf,
                                 buffer_resource_destroy);
  return bres;
}

static void pool_resource_destroy(struct wl_resource *res) {
  struct td_wl_pool *pool = wl_resource_get_user_data(res);
  if (pool != NULL) {
    pool->resource = NULL;
    pool_unref(pool);
  }
}

static void pool_create_buffer(struct wl_client *client, struct wl_resource *res,
                               uint32_t id, int32_t offset, int32_t width,
                               int32_t height, int32_t stride,
                               uint32_t format) {
  struct td_wl_pool *pool = wl_resource_get_user_data(res);
  uint64_t need = (uint64_t)(offset < 0 ? 0 : offset) +
                  (uint64_t)(stride < 0 ? 0 : stride) *
                      (uint64_t)(height < 0 ? 0 : height);
  if (width <= 0 || height <= 0 || stride <= 0 || offset < 0 ||
      need > pool->size) {
    wl_resource_post_error(res, WL_SHM_ERROR_INVALID_STRIDE,
                           "invalid shm buffer geometry");
    return;
  }
  if (format != WL_SHM_FORMAT_ARGB8888 && format != WL_SHM_FORMAT_XRGB8888) {
    wl_resource_post_error(res, WL_SHM_ERROR_INVALID_FORMAT,
                           "unsupported shm format");
    return;
  }

  struct td_wl_buffer *buf = calloc(1, sizeof(*buf));
  if (buf == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  for (int i = 0; i < TD_WL_MAX_PLANES; i++) {
    buf->planes[i].fd = -1;
  }
  buf->kind = TD_WL_BUFFER_SHM;
  buf->pool = pool;
  pool->refs++;
  buf->offset = offset;
  buf->width = width;
  buf->height = height;
  buf->stride = stride;
  buf->format = format;
  if (td_wl_buffer_publish(client, wl_resource_get_version(res), id, buf) ==
      NULL) {
    pool_unref(pool);
    free(buf);
    wl_client_post_no_memory(client);
    return;
  }
  pool->srv->buffers_created++;
}

static void pool_destroy_req(struct wl_client *client,
                             struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void pool_resize(struct wl_client *client, struct wl_resource *res,
                        int32_t size) {
  (void)client;
  (void)res;
  (void)size; /* wl_shm is advertised at v1, so this is never sent */
}

static const struct wl_shm_pool_interface pool_impl = {
    .create_buffer = pool_create_buffer,
    .destroy = pool_destroy_req,
    .resize = pool_resize,
};

static void shm_create_pool(struct wl_client *client, struct wl_resource *res,
                            uint32_t id, int32_t fd, int32_t size) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (size <= 0) {
    close(fd);
    wl_resource_post_error(res, WL_SHM_ERROR_INVALID_FD, "invalid pool size");
    return;
  }
  void *data = mmap(NULL, (size_t)size, PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  if (data == MAP_FAILED) {
    wl_resource_post_error(res, WL_SHM_ERROR_INVALID_FD, "mmap failed");
    return;
  }
  struct td_wl_pool *pool = calloc(1, sizeof(*pool));
  if (pool == NULL) {
    munmap(data, (size_t)size);
    wl_client_post_no_memory(client);
    return;
  }
  struct wl_resource *pres = wl_resource_create(
      client, &wl_shm_pool_interface, wl_resource_get_version(res), id);
  if (pres == NULL) {
    munmap(data, (size_t)size);
    free(pool);
    wl_client_post_no_memory(client);
    return;
  }
  pool->srv = srv;
  pool->resource = pres;
  pool->data = data;
  pool->size = (size_t)size;
  pool->refs = 1;
  wl_resource_set_implementation(pres, &pool_impl, pool, pool_resource_destroy);
}

static void shm_release(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_shm_interface shm_impl = {
    .create_pool = shm_create_pool,
    .release = shm_release,
};

static void bind_shm(struct wl_client *client, void *data, uint32_t version,
                     uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1; /* only create_pool exists at v1; releases are immediate */
  }
  struct wl_resource *res =
      wl_resource_create(client, &wl_shm_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &shm_impl, srv, NULL);
  wl_shm_send_format(res, WL_SHM_FORMAT_ARGB8888);
  wl_shm_send_format(res, WL_SHM_FORMAT_XRGB8888);
}

/* ----------------------------------------------------------------- surface */

static void surface_resource_destroy(struct wl_resource *res) {
  struct td_wl_surface *surf = wl_resource_get_user_data(res);
  if (surf == NULL) {
    return;
  }
  td_wl_window_on_surface_destroy(surf);
  td_wl_xdg_strip_role(surf);
  td_wl_layer_strip(surf);
  td_wl_subsurface_strip(surf);
  td_wl_viewport_strip(surf);
  td_wl_fractional_scale_strip(surf);
  td_wl_pointer_constraints_strip(surf);
  td_wl_dnd_strip_surface(surf->srv, res);
  td_wl_keyboard_grab_strip_surface(surf->srv, res);
  td_wl_pointer_grab_strip_surface(surf->srv, res);
  td_wl_presentation_on_destroy(surf);
  if (surf->pending != NULL) {
    td_wl_buffer_unref(surf->pending);
  }
  free(surf);
}

static void surface_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void surface_attach(struct wl_client *client, struct wl_resource *res,
                           struct wl_resource *buffer, int32_t x, int32_t y) {
  (void)client;
  (void)x;
  (void)y;
  struct td_wl_surface *surf = wl_resource_get_user_data(res);
  struct td_wl_buffer *buf =
      buffer != NULL ? wl_resource_get_user_data(buffer) : NULL;
  if (surf->pending != NULL) {
    td_wl_buffer_unref(surf->pending);
  }
  if (buf != NULL) {
    buf->refs++;
  }
  surf->pending = buf;
}

static void surface_damage(struct wl_client *client, struct wl_resource *res,
                           int32_t x, int32_t y, int32_t width,
                           int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}

static void surface_frame(struct wl_client *client, struct wl_resource *res,
                          uint32_t callback) {
  struct td_wl_surface *surf = wl_resource_get_user_data(res);
  struct wl_resource *cb = wl_resource_create(
      client, &wl_callback_interface, 1, callback);
  if (cb == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(cb, NULL, NULL, NULL);
  surf->pending_frame = cb; /* fired on the next commit */
}

static void surface_set_opaque_region(struct wl_client *client,
                                      struct wl_resource *res,
                                      struct wl_resource *region) {
  (void)client;
  (void)res;
  (void)region;
}

static void surface_set_input_region(struct wl_client *client,
                                     struct wl_resource *res,
                                     struct wl_resource *region) {
  (void)client;
  (void)res;
  (void)region;
}

static void surface_commit(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  struct td_wl_surface *surf = wl_resource_get_user_data(res);
  struct td_wl_server *srv = surf->srv;
  srv->commits++;

  int had_buffer = (surf->pending != NULL);
  if (td_wl_xdg_on_commit(surf, had_buffer) != 0) {
    return; /* a protocol error was posted */
  }
  if (td_wl_layer_on_commit(surf, had_buffer) != 0) {
    return; /* a protocol error was posted */
  }

  if (surf->pending != NULL) {
    struct td_wl_buffer *buf = surf->pending;
    srv->have_commit = 1;
    srv->last_width = buf->width;
    srv->last_height = buf->height;
    srv->last_stride = buf->stride;
    srv->last_format = buf->format;
    if (buf->kind == TD_WL_BUFFER_DMABUF) {
      td_wl_dmabuf_remember(srv, buf);
    } else if (buf->kind == TD_WL_BUFFER_SOLID) {
      td_wl_solid_remember(srv, buf);
    }
    td_wl_window_on_commit(surf, buf);
    if (buf->resource != NULL) {
      wl_buffer_send_release(buf->resource);
      srv->releases++;
    }
    surf->pending = NULL;
    td_wl_buffer_unref(buf);
  }

  td_wl_presentation_on_commit(surf, had_buffer);

  if (surf->pending_frame != NULL) {
    wl_callback_send_done(surf->pending_frame, 0);
    wl_resource_destroy(surf->pending_frame);
    surf->pending_frame = NULL;
  }
}

static void surface_set_buffer_transform(struct wl_client *client,
                                         struct wl_resource *res,
                                         int32_t transform) {
  (void)client;
  (void)res;
  (void)transform;
}

static void surface_set_buffer_scale(struct wl_client *client,
                                     struct wl_resource *res, int32_t scale) {
  (void)client;
  if (scale <= 0) {
    wl_resource_post_error(res, WL_SURFACE_ERROR_INVALID_SCALE,
                           "invalid buffer scale");
  }
}

static void surface_damage_buffer(struct wl_client *client,
                                  struct wl_resource *res, int32_t x, int32_t y,
                                  int32_t width, int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}

static const struct wl_surface_interface surface_impl = {
    .destroy = surface_destroy,
    .attach = surface_attach,
    .damage = surface_damage,
    .frame = surface_frame,
    .set_opaque_region = surface_set_opaque_region,
    .set_input_region = surface_set_input_region,
    .commit = surface_commit,
    .set_buffer_transform = surface_set_buffer_transform,
    .set_buffer_scale = surface_set_buffer_scale,
    .damage_buffer = surface_damage_buffer,
};

/* -------------------------------------------------------------- compositor */

static void compositor_create_surface(struct wl_client *client,
                                      struct wl_resource *res, uint32_t id) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct wl_resource *sres = wl_resource_create(
      client, &wl_surface_interface, wl_resource_get_version(res), id);
  if (sres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_surface *surf = calloc(1, sizeof(*surf));
  if (surf == NULL) {
    wl_resource_destroy(sres);
    wl_client_post_no_memory(client);
    return;
  }
  surf->srv = srv;
  surf->resource = sres;
  wl_list_init(&surf->presentation_feedbacks);
  wl_list_init(&surf->subsurfaces);
  wl_resource_set_implementation(sres, &surface_impl, surf,
                                 surface_resource_destroy);
}

static void compositor_create_region(struct wl_client *client,
                                     struct wl_resource *res, uint32_t id) {
  struct wl_resource *rres = wl_resource_create(
      client, &wl_region_interface, wl_resource_get_version(res), id);
  if (rres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(rres, &region_impl, NULL, NULL);
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = compositor_create_surface,
    .create_region = compositor_create_region,
};

static void bind_compositor(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 4) {
    version = 4; /* v5 adds offset, v7 adds get_release/release; later slices */
  }
  struct wl_resource *res =
      wl_resource_create(client, &wl_compositor_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &compositor_impl, srv, NULL);
}

/* ---------------------------------------------------------------- install */

int td_wl_server_install_core(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->core_installed) {
    return TD_ERR_BUSY;
  }
  srv->compositor_global = wl_global_create(
      srv->display, &wl_compositor_interface, 4, srv, bind_compositor);
  if (srv->compositor_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->shm_global =
      wl_global_create(srv->display, &wl_shm_interface, 1, srv, bind_shm);
  if (srv->shm_global == NULL) {
    wl_global_destroy(srv->compositor_global);
    srv->compositor_global = NULL;
    return TD_ERR_NOMEM;
  }
  /* wl_subcompositor is part of the core protocol; install it alongside the
   * compositor so subsurfaces work without an extra install step. */
  if (td_wl_server_install_subcompositor(srv) != TD_OK) {
    wl_global_destroy(srv->shm_global);
    wl_global_destroy(srv->compositor_global);
    srv->shm_global = NULL;
    srv->compositor_global = NULL;
    return TD_ERR_NOMEM;
  }
  srv->core_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_release_count(const td_wl_server *srv) {
  return srv != NULL ? srv->releases : 0;
}

uint64_t td_wl_server_commit_count(const td_wl_server *srv) {
  return srv != NULL ? srv->commits : 0;
}

uint64_t td_wl_server_buffer_count(const td_wl_server *srv) {
  return srv != NULL ? srv->buffers_created : 0;
}

int td_wl_server_last_commit(const td_wl_server *srv, td_wl_commit_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_commit) {
    return TD_ERR_NOTFOUND;
  }
  out->width = srv->last_width;
  out->height = srv->last_height;
  out->stride = srv->last_stride;
  out->format = srv->last_format;
  return TD_OK;
}