/* td-wl-viewporter.c — wp_viewporter (crop & scale) server.
 *
 *   wp_viewporter.get_viewport(wl_surface) -> wp_viewport
 *       set_source(x, y, w, h)     (wl_fixed, all -1.0 unsets)
 *       set_destination(w, h)      (-1,-1 unsets)
 *
 * The crop/scale state is normally double-buffered and applied on the next
 * wl_surface.commit; here we validate each request and record the latest state
 * so a compositor (or a test) can read it.  There is one viewport per surface.
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "td-error.h"
#include "viewporter-server-protocol.h"

#define TD_VP_UNSET_FIXED ((wl_fixed_t)-256) /* wl_fixed_from_int(-1) */
#define TD_VP_UNSET_INT (-1)

static void remember(struct td_wl_viewport *vp) {
  struct td_wl_server *srv = vp->srv;
  srv->last_viewport.source_x = vp->src_x;
  srv->last_viewport.source_y = vp->src_y;
  srv->last_viewport.source_width = vp->src_w;
  srv->last_viewport.source_height = vp->src_h;
  srv->last_viewport.dest_width = vp->dst_w;
  srv->last_viewport.dest_height = vp->dst_h;
  srv->have_viewport = 1;
}

static void viewport_resource_destroy(struct wl_resource *res) {
  struct td_wl_viewport *vp = wl_resource_get_user_data(res);
  if (vp == NULL) {
    return;
  }
  vp->resource = NULL;
  if (vp->surface != NULL) {
    vp->surface->viewport = NULL;
    vp->surface = NULL;
  }
  free(vp);
}

static void viewport_destroy(struct wl_client *client,
                             struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void viewport_set_source(struct wl_client *client,
                                struct wl_resource *res, wl_fixed_t x,
                                wl_fixed_t y, wl_fixed_t width,
                                wl_fixed_t height) {
  (void)client;
  struct td_wl_viewport *vp = wl_resource_get_user_data(res);
  if (vp->surface == NULL) {
    wl_resource_post_error(res, WP_VIEWPORT_ERROR_NO_SURFACE,
                           "the wl_surface is gone");
    return;
  }
  if (x == TD_VP_UNSET_FIXED && y == TD_VP_UNSET_FIXED &&
      width == TD_VP_UNSET_FIXED && height == TD_VP_UNSET_FIXED) {
    vp->src_x = vp->src_y = vp->src_w = vp->src_h = TD_VP_UNSET_FIXED;
  } else if (x < 0 || y < 0 || width <= 0 || height <= 0) {
    wl_resource_post_error(res, WP_VIEWPORT_ERROR_BAD_VALUE,
                           "invalid source rectangle");
    return;
  } else {
    vp->src_x = x;
    vp->src_y = y;
    vp->src_w = width;
    vp->src_h = height;
  }
  vp->srv->viewport_set_source++;
  remember(vp);
}

static void viewport_set_destination(struct wl_client *client,
                                     struct wl_resource *res, int32_t width,
                                     int32_t height) {
  (void)client;
  struct td_wl_viewport *vp = wl_resource_get_user_data(res);
  if (vp->surface == NULL) {
    wl_resource_post_error(res, WP_VIEWPORT_ERROR_NO_SURFACE,
                           "the wl_surface is gone");
    return;
  }
  if (width == TD_VP_UNSET_INT && height == TD_VP_UNSET_INT) {
    vp->dst_w = vp->dst_h = TD_VP_UNSET_INT;
  } else if (width <= 0 || height <= 0) {
    wl_resource_post_error(res, WP_VIEWPORT_ERROR_BAD_VALUE,
                           "invalid destination size");
    return;
  } else {
    vp->dst_w = width;
    vp->dst_h = height;
  }
  vp->srv->viewport_set_destination++;
  remember(vp);
}

static const struct wp_viewport_interface viewport_impl = {
    .destroy = viewport_destroy,
    .set_source = viewport_set_source,
    .set_destination = viewport_set_destination,
};

static void viewporter_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void viewporter_get_viewport(struct wl_client *client,
                                    struct wl_resource *res, uint32_t id,
                                    struct wl_resource *surface) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (surface == NULL ||
      wl_resource_get_interface(surface) != &wl_surface_interface) {
    wl_client_post_implementation_error(client, "not a wl_surface");
    return;
  }
  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf == NULL) {
    wl_client_post_implementation_error(client, "unknown wl_surface");
    return;
  }
  if (surf->viewport != NULL) {
    wl_resource_post_error(res, WP_VIEWPORTER_ERROR_VIEWPORT_EXISTS,
                           "surface already has a viewport");
    return;
  }
  struct wl_resource *vres = wl_resource_create(
      client, &wp_viewport_interface, wl_resource_get_version(res), id);
  if (vres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_viewport *vp = calloc(1, sizeof(*vp));
  if (vp == NULL) {
    wl_resource_destroy(vres);
    wl_client_post_no_memory(client);
    return;
  }
  vp->srv = srv;
  vp->resource = vres;
  vp->surface = surf;
  vp->src_x = vp->src_y = vp->src_w = vp->src_h = TD_VP_UNSET_FIXED;
  vp->dst_w = vp->dst_h = TD_VP_UNSET_INT;
  surf->viewport = vp;
  wl_resource_set_implementation(vres, &viewport_impl, vp,
                                 viewport_resource_destroy);
  srv->viewports_created++;
}

static const struct wp_viewporter_interface viewporter_impl = {
    .destroy = viewporter_destroy,
    .get_viewport = viewporter_get_viewport,
};

static void bind_viewporter(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wp_viewporter_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &viewporter_impl, srv, NULL);
}

void td_wl_viewport_strip(struct td_wl_surface *surf) {
  if (surf == NULL) {
    return;
  }
  struct td_wl_viewport *vp = surf->viewport;
  if (vp == NULL) {
    return;
  }
  surf->viewport = NULL;
  vp->surface = NULL;
  struct wl_resource *r = vp->resource;
  vp->resource = NULL;
  if (r != NULL) {
    wl_resource_destroy(r);
  }
}

int td_wl_server_install_viewporter(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->viewporter_installed) {
    return TD_ERR_BUSY;
  }
  srv->viewporter_global = wl_global_create(
      srv->display, &wp_viewporter_interface, 1, srv, bind_viewporter);
  if (srv->viewporter_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->viewporter_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_viewport_count(const td_wl_server *srv) {
  return srv != NULL ? srv->viewports_created : 0;
}

int td_wl_server_last_viewport(const td_wl_server *srv,
                               td_wl_viewport_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_viewport) {
    return TD_ERR_NOTFOUND;
  }
  *out = srv->last_viewport;
  return TD_OK;
}