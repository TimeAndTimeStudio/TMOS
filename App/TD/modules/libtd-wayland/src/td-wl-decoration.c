/* td-wl-decoration.c — xdg-decoration (zxdg_decoration_manager_v1) server.
 *
 * Lets a client ask whether the compositor or the client draws window
 * decorations.  This compositor has no server-side decorations yet, so it
 * always answers `client_side` (whatever mode the client requested).
 *
 *   zxdg_decoration_manager_v1.get_toplevel_decoration(xdg_toplevel)
 *       -> zxdg_toplevel_decoration_v1
 *             set_mode / unset_mode -> configure(client_side)
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "td-error.h"
#include "xdg-decoration-unstable-v1-server-protocol.h"
#include "xdg-shell-server-protocol.h"

static void send_configure(struct td_wl_toplevel_decoration *deco) {
  deco->srv->decoration_configures++;
  deco->srv->last_decoration_mode =
      ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
  zxdg_toplevel_decoration_v1_send_configure(
      deco->resource, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
}

static void decoration_resource_destroy(struct wl_resource *res) {
  struct td_wl_toplevel_decoration *deco = wl_resource_get_user_data(res);
  if (deco == NULL) {
    return;
  }
  deco->resource = NULL;
  if (deco->xdg != NULL) {
    if (deco->xdg->decoration == deco) {
      deco->xdg->decoration = NULL;
    }
    deco->xdg = NULL;
  }
  wl_list_remove(&deco->link);
  free(deco);
}

static void decoration_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void decoration_set_mode(struct wl_client *client,
                                struct wl_resource *res, uint32_t mode) {
  (void)client;
  struct td_wl_toplevel_decoration *deco = wl_resource_get_user_data(res);
  if (deco->xdg == NULL) {
    wl_resource_post_error(res, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ORPHANED,
                           "the xdg_toplevel is gone");
    return;
  }
  if (mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE &&
      mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE) {
    wl_resource_post_error(res,
                           ZXDG_TOPLEVEL_DECORATION_V1_ERROR_INVALID_MODE,
                           "invalid decoration mode");
    return;
  }
  /* We only implement client-side decorations; tell the client so. */
  send_configure(deco);
}

static void decoration_unset_mode(struct wl_client *client,
                                  struct wl_resource *res) {
  (void)client;
  struct td_wl_toplevel_decoration *deco = wl_resource_get_user_data(res);
  if (deco->xdg == NULL) {
    wl_resource_post_error(res, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ORPHANED,
                           "the xdg_toplevel is gone");
    return;
  }
  send_configure(deco);
}

static const struct zxdg_toplevel_decoration_v1_interface decoration_impl = {
    .destroy = decoration_destroy,
    .set_mode = decoration_set_mode,
    .unset_mode = decoration_unset_mode,
};

static void manager_destroy(struct wl_client *client,
                            struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void manager_get_toplevel_decoration(struct wl_client *client,
                                            struct wl_resource *res,
                                            uint32_t id,
                                            struct wl_resource *toplevel) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (toplevel == NULL ||
      wl_resource_get_interface(toplevel) != &xdg_toplevel_interface) {
    wl_client_post_implementation_error(client, "not an xdg_toplevel");
    return;
  }
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(toplevel);
  if (xdg == NULL) {
    wl_client_post_implementation_error(client, "unknown xdg_toplevel");
    return;
  }
  if (xdg->decoration != NULL) {
    wl_resource_post_error(
        res, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ALREADY_CONSTRUCTED,
        "decoration already constructed for this toplevel");
    return;
  }
  struct wl_resource *dres = wl_resource_create(
      client, &zxdg_toplevel_decoration_v1_interface,
      wl_resource_get_version(res), id);
  if (dres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_toplevel_decoration *deco = calloc(1, sizeof(*deco));
  if (deco == NULL) {
    wl_resource_destroy(dres);
    wl_client_post_no_memory(client);
    return;
  }
  deco->srv = srv;
  deco->resource = dres;
  deco->xdg = xdg;
  xdg->decoration = deco;
  wl_list_insert(&srv->decorations, &deco->link);
  wl_resource_set_implementation(dres, &decoration_impl, deco,
                                 decoration_resource_destroy);
  srv->decoration_requests++;
}

static const struct zxdg_decoration_manager_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .get_toplevel_decoration = manager_get_toplevel_decoration,
};

static void bind_decoration(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &zxdg_decoration_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_decoration(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->decoration_installed) {
    return TD_ERR_BUSY;
  }
  srv->decoration_global =
      wl_global_create(srv->display, &zxdg_decoration_manager_v1_interface, 1,
                       srv, bind_decoration);
  if (srv->decoration_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->decoration_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_decoration_count(const td_wl_server *srv) {
  return srv != NULL ? srv->decoration_requests : 0;
}

uint64_t td_wl_server_decoration_configure_count(const td_wl_server *srv) {
  return srv != NULL ? srv->decoration_configures : 0;
}

uint32_t td_wl_server_last_decoration_mode(const td_wl_server *srv) {
  return srv != NULL ? srv->last_decoration_mode : 0;
}