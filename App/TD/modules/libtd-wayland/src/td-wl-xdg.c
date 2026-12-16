/* td-wl-xdg.c — xdg-shell server protocol for libtd-wayland (phase M2).
 *
 * Implements the xdg_shell role objects a normal desktop client needs:
 *
 *   xdg_wm_base (v6) -> xdg_positioner, xdg_surface -> xdg_toplevel
 *                                                     -> xdg_popup
 *
 * The protocol interface structs and event senders come from the generated
 * `xdg-shell-server-protocol.h` (wayland-scanner, see the module's protocols/
 * directory).  This file holds the role state machine: the initial
 * wl_surface.commit of an xdg_surface (with no buffer) triggers a
 * toplevel/popup configure followed by xdg_surface.configure; the client must
 * ack that serial before attaching a buffer.
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "xdg-shell-server-protocol.h"

/* ------------------------------------------------------------- positioner */

static void positioner_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}
static void positioner_set_size(struct wl_client *client, struct wl_resource *res,
                                int32_t width, int32_t height) {
  (void)client;
  (void)res;
  (void)width;
  (void)height;
}
static void positioner_set_anchor_rect(struct wl_client *client,
                                       struct wl_resource *res, int32_t x,
                                       int32_t y, int32_t width, int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}
static void positioner_set_anchor(struct wl_client *client,
                                  struct wl_resource *res, uint32_t anchor) {
  (void)client;
  (void)res;
  (void)anchor;
}
static void positioner_set_gravity(struct wl_client *client,
                                   struct wl_resource *res, uint32_t gravity) {
  (void)client;
  (void)res;
  (void)gravity;
}
static void positioner_set_constraint_adjustment(struct wl_client *client,
                                                 struct wl_resource *res,
                                                 uint32_t adjustment) {
  (void)client;
  (void)res;
  (void)adjustment;
}
static void positioner_set_offset(struct wl_client *client,
                                  struct wl_resource *res, int32_t x,
                                  int32_t y) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
}
static void positioner_set_reactive(struct wl_client *client,
                                    struct wl_resource *res) {
  (void)client;
  (void)res;
}
static void positioner_set_parent_size(struct wl_client *client,
                                       struct wl_resource *res, int32_t width,
                                       int32_t height) {
  (void)client;
  (void)res;
  (void)width;
  (void)height;
}
static void positioner_set_parent_configure(struct wl_client *client,
                                            struct wl_resource *res,
                                            uint32_t serial) {
  (void)client;
  (void)res;
  (void)serial;
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = positioner_destroy,
    .set_size = positioner_set_size,
    .set_anchor_rect = positioner_set_anchor_rect,
    .set_anchor = positioner_set_anchor,
    .set_gravity = positioner_set_gravity,
    .set_constraint_adjustment = positioner_set_constraint_adjustment,
    .set_offset = positioner_set_offset,
    .set_reactive = positioner_set_reactive,
    .set_parent_size = positioner_set_parent_size,
    .set_parent_configure = positioner_set_parent_configure,
};

int td_wl_xdg_request_size(struct td_wl_xdg_surface *xdg, int32_t w,
                           int32_t h) {
  if (xdg == NULL || xdg->toplevel == NULL || xdg->resource == NULL ||
      w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  struct wl_array states;
  wl_array_init(&states);
  xdg_toplevel_send_configure(xdg->toplevel, w, h, &states);
  wl_array_release(&states);
  uint32_t serial = wl_display_next_serial(xdg->srv->display);
  xdg_surface_send_configure(xdg->resource, serial);
  xdg->last_serial = serial;
  xdg->srv->win_configures++;
  xdg->srv->last_win_conf_w = w;
  xdg->srv->last_win_conf_h = h;
  xdg->srv->last_win_conf_serial = serial;
  return TD_OK;
}

/* --------------------------------------------------------------- toplevel */

static void toplevel_resource_destroy(struct wl_resource *res) {
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg != NULL) {
    xdg->toplevel = NULL;
  }
}
static void toplevel_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}
static void toplevel_set_parent(struct wl_client *client,
                                struct wl_resource *res,
                                struct wl_resource *parent) {
  (void)client;
  (void)res;
  (void)parent;
}
static void toplevel_set_title(struct wl_client *client, struct wl_resource *res,
                               const char *title) {
  (void)client;
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg != NULL && title != NULL) {
    strncpy(xdg->title, title, sizeof(xdg->title) - 1);
  }
}
static void toplevel_set_app_id(struct wl_client *client,
                                struct wl_resource *res, const char *app_id) {
  (void)client;
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg != NULL && app_id != NULL) {
    strncpy(xdg->app_id, app_id, sizeof(xdg->app_id) - 1);
  }
}
static void toplevel_show_window_menu(struct wl_client *client,
                                      struct wl_resource *res,
                                      struct wl_resource *seat, uint32_t serial,
                                      int32_t x, int32_t y) {
  (void)client;
  (void)res;
  (void)seat;
  (void)serial;
  (void)x;
  (void)y;
}
static void toplevel_move(struct wl_client *client, struct wl_resource *res,
                          struct wl_resource *seat, uint32_t serial) {
  (void)client;
  (void)res;
  (void)seat;
  (void)serial;
}
static void toplevel_resize(struct wl_client *client, struct wl_resource *res,
                            struct wl_resource *seat, uint32_t serial,
                            uint32_t edges) {
  (void)client;
  (void)res;
  (void)seat;
  (void)serial;
  (void)edges;
}
static void toplevel_set_max_size(struct wl_client *client,
                                  struct wl_resource *res, int32_t width,
                                  int32_t height) {
  (void)client;
  (void)res;
  (void)width;
  (void)height;
}
static void toplevel_set_min_size(struct wl_client *client,
                                  struct wl_resource *res, int32_t width,
                                  int32_t height) {
  (void)client;
  (void)res;
  (void)width;
  (void)height;
}
static void toplevel_set_maximized(struct wl_client *client,
                                   struct wl_resource *res) {
  (void)client;
  (void)res;
}
static void toplevel_unset_maximized(struct wl_client *client,
                                     struct wl_resource *res) {
  (void)client;
  (void)res;
}
static void toplevel_set_fullscreen(struct wl_client *client,
                                    struct wl_resource *res,
                                    struct wl_resource *output) {
  (void)client;
  (void)res;
  (void)output;
}
static void toplevel_unset_fullscreen(struct wl_client *client,
                                      struct wl_resource *res) {
  (void)client;
  (void)res;
}
static void toplevel_set_minimized(struct wl_client *client,
                                   struct wl_resource *res) {
  (void)client;
  (void)res;
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy = toplevel_destroy,
    .set_parent = toplevel_set_parent,
    .set_title = toplevel_set_title,
    .set_app_id = toplevel_set_app_id,
    .show_window_menu = toplevel_show_window_menu,
    .move = toplevel_move,
    .resize = toplevel_resize,
    .set_max_size = toplevel_set_max_size,
    .set_min_size = toplevel_set_min_size,
    .set_maximized = toplevel_set_maximized,
    .unset_maximized = toplevel_unset_maximized,
    .set_fullscreen = toplevel_set_fullscreen,
    .unset_fullscreen = toplevel_unset_fullscreen,
    .set_minimized = toplevel_set_minimized,
};

/* ------------------------------------------------------------------ popup */

static void popup_resource_destroy(struct wl_resource *res) {
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg != NULL) {
    xdg->popup = NULL;
  }
}
static void popup_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}
static void popup_grab(struct wl_client *client, struct wl_resource *res,
                       struct wl_resource *seat, uint32_t serial) {
  (void)client;
  (void)res;
  (void)seat;
  (void)serial;
}
static void popup_reposition(struct wl_client *client, struct wl_resource *res,
                             struct wl_resource *positioner, uint32_t token) {
  (void)client;
  (void)res;
  (void)positioner;
  (void)token;
}
static const struct xdg_popup_interface popup_impl = {
    .destroy = popup_destroy,
    .grab = popup_grab,
    .reposition = popup_reposition,
};

/* ---------------------------------------------------------- xdg_surface */

static void xdg_surface_resource_destroy(struct wl_resource *res) {
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg == NULL) {
    return;
  }
  if (xdg->surface != NULL) {
    xdg->surface->xdg = NULL;
    xdg->surface = NULL;
  }
  struct wl_resource *role = xdg->toplevel;
  if (role != NULL) {
    xdg->toplevel = NULL;
    wl_resource_destroy(role);
  }
  role = xdg->popup;
  if (role != NULL) {
    xdg->popup = NULL;
    wl_resource_destroy(role);
  }
  if (xdg->decoration != NULL) {
    xdg->decoration->xdg = NULL; /* client may still destroy the decoration */
    xdg->decoration = NULL;
  }
  free(xdg);
}

static void xdg_surface_destroy(struct wl_client *client,
                                struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void xdg_surface_get_toplevel(struct wl_client *client,
                                     struct wl_resource *res, uint32_t id) {
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (xdg->toplevel != NULL || xdg->popup != NULL) {
    wl_resource_post_error(res, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                           "xdg_surface already has a role");
    return;
  }
  struct wl_resource *tres = wl_resource_create(
      client, &xdg_toplevel_interface, wl_resource_get_version(res), id);
  if (tres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  xdg->toplevel = tres;
  xdg->constructed = 1;
  wl_resource_set_implementation(tres, &toplevel_impl, xdg,
                                 toplevel_resource_destroy);
  xdg->srv->xdg_toplevels++;
}

static void xdg_surface_get_popup(struct wl_client *client,
                                  struct wl_resource *res, uint32_t id,
                                  struct wl_resource *parent,
                                  struct wl_resource *positioner) {
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  (void)parent;
  if (xdg->toplevel != NULL || xdg->popup != NULL) {
    wl_resource_post_error(res, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                           "xdg_surface already has a role");
    return;
  }
  if (positioner == NULL ||
      wl_resource_get_interface(positioner) != &xdg_positioner_interface) {
    wl_resource_post_error(res, XDG_WM_BASE_ERROR_INVALID_POSITIONER,
                           "get_popup without a valid positioner");
    return;
  }
  struct wl_resource *pres = wl_resource_create(
      client, &xdg_popup_interface, wl_resource_get_version(res), id);
  if (pres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  xdg->popup = pres;
  xdg->constructed = 1;
  wl_resource_set_implementation(pres, &popup_impl, xdg, popup_resource_destroy);
  xdg->srv->xdg_popups++;
}

static void xdg_surface_set_window_geometry(struct wl_client *client,
                                            struct wl_resource *res, int32_t x,
                                            int32_t y, int32_t width,
                                            int32_t height) {
  (void)client;
  (void)res;
  (void)x;
  (void)y;
  (void)width;
  (void)height;
}

static void xdg_surface_ack_configure(struct wl_client *client,
                                      struct wl_resource *res,
                                      uint32_t serial) {
  (void)client;
  struct td_wl_xdg_surface *xdg = wl_resource_get_user_data(res);
  if (serial != xdg->last_serial) {
    wl_resource_post_error(res, XDG_SURFACE_ERROR_INVALID_SERIAL,
                           "ack_configure with unknown serial");
    return;
  }
  xdg->acked = 1;
  xdg->srv->xdg_acks++;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = xdg_surface_destroy,
    .get_toplevel = xdg_surface_get_toplevel,
    .get_popup = xdg_surface_get_popup,
    .set_window_geometry = xdg_surface_set_window_geometry,
    .ack_configure = xdg_surface_ack_configure,
};

/* ------------------------------------------------------------- wm_base */

static void wm_base_resource_destroy(struct wl_resource *res) {
  struct td_wl_wm_base *base = wl_resource_get_user_data(res);
  if (base == NULL) {
    return;
  }
  wl_list_remove(&base->link);
  free(base);
}

static void wm_base_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void wm_base_create_positioner(struct wl_client *client,
                                      struct wl_resource *res, uint32_t id) {
  struct wl_resource *pres = wl_resource_create(
      client, &xdg_positioner_interface, wl_resource_get_version(res), id);
  if (pres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(pres, &positioner_impl, NULL, NULL);
}

static void wm_base_get_xdg_surface(struct wl_client *client,
                                    struct wl_resource *res, uint32_t id,
                                    struct wl_resource *surface) {
  struct td_wl_wm_base *base = wl_resource_get_user_data(res);
  struct td_wl_server *srv = base->srv;
  if (surface == NULL ||
      wl_resource_get_interface(surface) != &wl_surface_interface) {
    wl_resource_post_error(res, XDG_WM_BASE_ERROR_ROLE,
                           "get_xdg_surface on a non-wl_surface");
    return;
  }
  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf == NULL) {
    wl_resource_post_error(res, XDG_WM_BASE_ERROR_ROLE, "invalid surface");
    return;
  }
  if (surf->xdg != NULL) {
    wl_resource_post_error(res, XDG_WM_BASE_ERROR_ROLE,
                           "wl_surface already has an xdg role");
    return;
  }
  if (surf->layer != NULL) {
    wl_resource_post_error(res, XDG_WM_BASE_ERROR_ROLE,
                           "wl_surface already has a layer role");
    return;
  }
  struct wl_resource *xres = wl_resource_create(
      client, &xdg_surface_interface, wl_resource_get_version(res), id);
  if (xres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_xdg_surface *xdg = calloc(1, sizeof(*xdg));
  if (xdg == NULL) {
    wl_resource_destroy(xres);
    wl_client_post_no_memory(client);
    return;
  }
  xdg->srv = srv;
  xdg->resource = xres;
  xdg->surface = surf;
  surf->xdg = xdg;
  wl_resource_set_implementation(xres, &xdg_surface_impl, xdg,
                                 xdg_surface_resource_destroy);
}

static void wm_base_pong(struct wl_client *client, struct wl_resource *res,
                         uint32_t serial) {
  (void)client;
  (void)serial;
  struct td_wl_wm_base *base = wl_resource_get_user_data(res);
  base->srv->xdg_pongs++;
}

static const struct xdg_wm_base_interface wm_base_impl = {
    .destroy = wm_base_destroy,
    .create_positioner = wm_base_create_positioner,
    .get_xdg_surface = wm_base_get_xdg_surface,
    .pong = wm_base_pong,
};

static void bind_xdg_wm_base(struct wl_client *client, void *data,
                             uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  uint32_t ver = version > 6 ? 6 : version;
  struct wl_resource *res =
      wl_resource_create(client, &xdg_wm_base_interface, (int)ver, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_wm_base *base = calloc(1, sizeof(*base));
  if (base == NULL) {
    wl_resource_destroy(res);
    wl_client_post_no_memory(client);
    return;
  }
  base->srv = srv;
  base->resource = res;
  wl_list_insert(&srv->xdg_wm_bases, &base->link);
  wl_resource_set_implementation(res, &wm_base_impl, base,
                                 wm_base_resource_destroy);
}

/* ------------------------------------------------------- commit handshake */

int td_wl_xdg_on_commit(struct td_wl_surface *surf, int had_buffer) {
  struct td_wl_xdg_surface *xdg = surf->xdg;
  if (xdg == NULL) {
    return 0;
  }
  struct td_wl_server *srv = xdg->srv;
  if (!xdg->constructed) {
    wl_resource_post_error(xdg->resource, XDG_SURFACE_ERROR_NOT_CONSTRUCTED,
                           "xdg_surface committed without a role");
    return -1;
  }
  if (had_buffer && !xdg->configured) {
    wl_resource_post_error(xdg->resource, XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,
                           "buffer attached before first configure");
    return -1;
  }
  if (!xdg->configured) {
    uint32_t serial = wl_display_next_serial(srv->display);
    if (xdg->toplevel != NULL) {
      struct wl_array states;
      wl_array_init(&states);
      xdg_toplevel_send_configure(xdg->toplevel, 0, 0, &states);
      wl_array_release(&states);
    } else if (xdg->popup != NULL) {
      xdg_popup_send_configure(xdg->popup, 0, 0, 0, 0);
    }
    xdg->last_serial = serial;
    xdg_surface_send_configure(xdg->resource, serial);
    xdg->configured = 1;
    srv->xdg_configures++;
  }
  return 0;
}

void td_wl_xdg_strip_role(struct td_wl_surface *surf) {
  if (surf == NULL || surf->xdg == NULL) {
    return;
  }
  struct td_wl_xdg_surface *xdg = surf->xdg;
  surf->xdg = NULL;
  xdg->surface = NULL;
  struct wl_resource *r = xdg->resource;
  xdg->resource = NULL;
  if (r != NULL) {
    wl_resource_destroy(r);
  }
}

/* --------------------------------------------------------------- install */

int td_wl_server_install_xdg(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->xdg_installed) {
    return TD_ERR_BUSY;
  }
  srv->xdg_wm_base_global = wl_global_create(
      srv->display, &xdg_wm_base_interface, 6, srv, bind_xdg_wm_base);
  if (srv->xdg_wm_base_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->xdg_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_xdg_configure_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_configures : 0;
}

uint64_t td_wl_server_xdg_ack_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_acks : 0;
}

uint64_t td_wl_server_xdg_toplevel_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_toplevels : 0;
}

uint64_t td_wl_server_xdg_popup_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_popups : 0;
}

uint64_t td_wl_server_xdg_pong_count(const td_wl_server *srv) {
  return srv != NULL ? srv->xdg_pongs : 0;
}

int td_wl_server_xdg_ping(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  uint32_t serial = wl_display_next_serial(srv->display);
  struct td_wl_wm_base *base;
  int sent = 0;
  wl_list_for_each(base, &srv->xdg_wm_bases, link) {
    xdg_wm_base_send_ping(base->resource, serial);
    sent++;
  }
  srv->xdg_pings++;
  return sent;
}