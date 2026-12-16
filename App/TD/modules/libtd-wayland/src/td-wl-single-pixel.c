/* td-wl-single-pixel.c — single-pixel-buffer-v1
 * (wp_single_pixel_buffer_manager_v1).
 *
 *   wp_single_pixel_buffer_manager_v1.create_u32_rgba_buffer(r,g,b,a)
 *       -> wl_buffer
 *
 * The buffer is a 1x1 solid colour (pre-multiplied RGBA, each 0..UINT32_MAX).
 * Clients normally stretch it to a surface with the viewporter.  We only
 * record the colour; nothing is composited yet.
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "single-pixel-buffer-v1-server-protocol.h"
#include "td-error.h"

void td_wl_solid_remember(struct td_wl_server *srv,
                          const struct td_wl_buffer *buf) {
  srv->last_solid.r = buf->solid_rgba[0];
  srv->last_solid.g = buf->solid_rgba[1];
  srv->last_solid.b = buf->solid_rgba[2];
  srv->last_solid.a = buf->solid_rgba[3];
  srv->last_solid.width = buf->width;
  srv->last_solid.height = buf->height;
  srv->have_solid = 1;
}

static void manager_destroy(struct wl_client *client,
                            struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void manager_create_u32_rgba_buffer(struct wl_client *client,
                                           struct wl_resource *res, uint32_t id,
                                           uint32_t r, uint32_t g, uint32_t b,
                                           uint32_t a) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_buffer *buf = calloc(1, sizeof(*buf));
  if (buf == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  for (int i = 0; i < TD_WL_MAX_PLANES; i++) {
    buf->planes[i].fd = -1;
  }
  buf->kind = TD_WL_BUFFER_SOLID;
  buf->width = 1;
  buf->height = 1;
  buf->format = WL_SHM_FORMAT_ARGB8888; /* nearest core format for a solid */
  buf->solid_rgba[0] = r;
  buf->solid_rgba[1] = g;
  buf->solid_rgba[2] = b;
  buf->solid_rgba[3] = a;

  struct wl_resource *bres = td_wl_buffer_publish(
      client, wl_resource_get_version(res), id, buf);
  if (bres == NULL) {
    free(buf);
    wl_client_post_no_memory(client);
    return;
  }
  td_wl_solid_remember(srv, buf);
  srv->single_pixel_buffers++;
}

static const struct wp_single_pixel_buffer_manager_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .create_u32_rgba_buffer = manager_create_u32_rgba_buffer,
};

static void bind_single_pixel(struct wl_client *client, void *data,
                              uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wp_single_pixel_buffer_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_single_pixel_buffer(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->single_pixel_installed) {
    return TD_ERR_BUSY;
  }
  srv->single_pixel_global = wl_global_create(
      srv->display, &wp_single_pixel_buffer_manager_v1_interface, 1, srv,
      bind_single_pixel);
  if (srv->single_pixel_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->single_pixel_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_single_pixel_buffer_count(const td_wl_server *srv) {
  return srv != NULL ? srv->single_pixel_buffers : 0;
}

int td_wl_server_last_single_pixel_buffer(const td_wl_server *srv,
                                          td_wl_solid_buffer_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_solid) {
    return TD_ERR_NOTFOUND;
  }
  *out = srv->last_solid;
  return TD_OK;
}
