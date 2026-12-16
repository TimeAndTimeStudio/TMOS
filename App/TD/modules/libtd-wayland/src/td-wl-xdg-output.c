/* td-wl-xdg-output.c — xdg-output (zxdg_output_manager_v1) server.
 *
 * xdg-output gives a client the output's *logical* geometry and identity, which
 * `wl_output` alone cannot express once scale/transform are involved.  Chromium's
 * Wayland backend asks for it while enumerating displays.  There is one virtual
 * output here, so every zxdg_output_v1 reports the same fixed logical position,
 * size, name and description (shared with the wl_output global through the
 * TD_WL_OUTPUT_* constants).
 *
 *   zxdg_output_manager_v1.get_xdg_output(wl_output) -> zxdg_output_v1
 *       logical_position, logical_size, name, description (+ done for v1/v2)
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "xdg-output-unstable-v1-server-protocol.h"

static void xdg_output_resource_destroy(struct wl_resource *res) {
  struct td_wl_xdg_output *xo = wl_resource_get_user_data(res);
  if (xo == NULL) {
    return;
  }
  xo->resource = NULL;
  xo->output = NULL;
  wl_list_remove(&xo->link);
  wl_list_init(&xo->link);
  free(xo);
}

static void xdg_output_send_state(struct td_wl_xdg_output *xo) {
  struct td_wl_server *srv = xo->srv;
  int version = wl_resource_get_version(xo->resource);

  struct td_wl_output *out =
      xo->output != NULL ? wl_resource_get_user_data(xo->output) : NULL;
  int32_t lx = out != NULL ? out->x : 0;
  int32_t ly = out != NULL ? out->y : 0;
  int32_t ow = out != NULL && out->width > 0
                   ? out->width
                   : (srv->output_width > 0 ? srv->output_width
                                            : TD_WL_OUTPUT_WIDTH);
  int32_t oh = out != NULL && out->height > 0
                   ? out->height
                   : (srv->output_height > 0 ? srv->output_height
                                             : TD_WL_OUTPUT_HEIGHT);
  const char *name =
      out != NULL && out->name[0] != '\0' ? out->name : TD_WL_OUTPUT_NAME;
  const char *desc = out != NULL && out->description[0] != '\0'
                         ? out->description
                         : TD_WL_OUTPUT_DESCRIPTION;
  zxdg_output_v1_send_logical_position(xo->resource, lx, ly);
  zxdg_output_v1_send_logical_size(xo->resource, ow, oh);
  if (version >= ZXDG_OUTPUT_V1_NAME_SINCE_VERSION) {
    zxdg_output_v1_send_name(xo->resource, name);
    zxdg_output_v1_send_description(xo->resource, desc);
  }
  /* `done` is deprecated in v3: clients there infer the initial burst from the
   * wl_output.done that accompanies it. */
  if (version < 3) {
    zxdg_output_v1_send_done(xo->resource);
    srv->xdg_output_done++;
  }

  srv->have_xdg_output = 1;
  srv->last_xdg_logical_x = lx;
  srv->last_xdg_logical_y = ly;
  srv->last_xdg_logical_w = ow;
  srv->last_xdg_logical_h = oh;
  snprintf(srv->last_xdg_output_name, sizeof(srv->last_xdg_output_name), "%s",
           name);
  snprintf(srv->last_xdg_output_description,
           sizeof(srv->last_xdg_output_description), "%s", desc);
}

static void xdg_output_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zxdg_output_v1_interface xdg_output_impl = {
    .destroy = xdg_output_destroy,
};

static void manager_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void manager_get_xdg_output(struct wl_client *client,
                                   struct wl_resource *res, uint32_t id,
                                   struct wl_resource *output) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (output == NULL ||
      wl_resource_get_interface(output) != &wl_output_interface) {
    wl_client_post_implementation_error(client, "not a wl_output");
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *xres = wl_resource_create(
      client, &zxdg_output_v1_interface, version, id);
  if (xres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_xdg_output *xo = calloc(1, sizeof(*xo));
  if (xo == NULL) {
    wl_resource_destroy(xres);
    wl_client_post_no_memory(client);
    return;
  }
  xo->srv = srv;
  xo->resource = xres;
  xo->output = output;
  wl_list_init(&xo->link);
  wl_list_insert(srv->xdg_outputs.prev, &xo->link);
  wl_resource_set_implementation(xres, &xdg_output_impl, xo,
                                 xdg_output_resource_destroy);
  srv->xdg_outputs_created++;
  xdg_output_send_state(xo);
}

static const struct zxdg_output_manager_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .get_xdg_output = manager_get_xdg_output,
};

static void bind_xdg_output(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 3) {
    version = 3;
  }
  struct wl_resource *res = wl_resource_create(
      client, &zxdg_output_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_xdg_output(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->xdg_output_installed) {
    return TD_ERR_BUSY;
  }
  srv->xdg_output_global =
      wl_global_create(srv->display, &zxdg_output_manager_v1_interface, 3, srv,
                       bind_xdg_output);
  if (srv->xdg_output_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->xdg_output_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_xdg_output_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_xdg_output *xo;
  wl_list_for_each(xo, (struct wl_list *)&srv->xdg_outputs, link) {
    (void)xo;
    n++;
  }
  return n;
}

uint64_t td_wl_server_xdg_output_created_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_outputs_created : 0;
}

int td_wl_server_last_xdg_output(const td_wl_server *srv,
                                 td_wl_output_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_xdg_output) {
    return TD_ERR_NOTFOUND;
  }
  out->logical_x = srv->last_xdg_logical_x;
  out->logical_y = srv->last_xdg_logical_y;
  out->width = srv->last_xdg_logical_w;
  out->height = srv->last_xdg_logical_h;
  snprintf(out->name, sizeof(out->name), "%s", srv->last_xdg_output_name);
  snprintf(out->description, sizeof(out->description), "%s",
           srv->last_xdg_output_description);
  return TD_OK;
}