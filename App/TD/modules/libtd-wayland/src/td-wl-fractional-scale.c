/* td-wl-fractional-scale.c — fractional-scale-v1 (wp_fractional_scale_manager_v1).
 *
 *   wp_fractional_scale_manager_v1.get_fractional_scale(wl_surface)
 *       -> wp_fractional_scale_v1
 *             preferred_scale(scale)   (scale is a numerator over 120)
 *
 * A surface may have at most one fractional-scale object (a second yields
 * `fractional_scale_exists`).  We emulate a single output at 1.0x and so send
 * `preferred_scale(120)` when the object is created; real per-output scaling
 * waits on the compositor/output path.
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "fractional-scale-v1-server-protocol.h"
#include "td-error.h"

#define TD_FRACTIONAL_SCALE_ONE 120u /* 120/120 = 1.0 */

static void fs_resource_destroy(struct wl_resource *res) {
  struct td_wl_fractional_scale *fs = wl_resource_get_user_data(res);
  if (fs == NULL) {
    return;
  }
  fs->resource = NULL;
  if (fs->surface != NULL) {
    if (fs->surface->fractional_scale == fs) {
      fs->surface->fractional_scale = NULL;
    }
    fs->surface = NULL;
  }
  free(fs);
}

static void fs_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wp_fractional_scale_v1_interface fs_impl = {
    .destroy = fs_destroy,
};

static void manager_destroy(struct wl_client *client,
                            struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void manager_get_fractional_scale(struct wl_client *client,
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
  if (surf->fractional_scale != NULL) {
    wl_resource_post_error(
        res, WP_FRACTIONAL_SCALE_MANAGER_V1_ERROR_FRACTIONAL_SCALE_EXISTS,
        "surface already has a fractional scale object");
    return;
  }
  struct wl_resource *fres = wl_resource_create(
      client, &wp_fractional_scale_v1_interface, wl_resource_get_version(res),
      id);
  if (fres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_fractional_scale *fs = calloc(1, sizeof(*fs));
  if (fs == NULL) {
    wl_resource_destroy(fres);
    wl_client_post_no_memory(client);
    return;
  }
  fs->srv = srv;
  fs->resource = fres;
  fs->surface = surf;
  surf->fractional_scale = fs;
  wl_resource_set_implementation(fres, &fs_impl, fs, fs_resource_destroy);
  srv->fractional_scale_objects++;

  srv->last_fractional_scale = TD_FRACTIONAL_SCALE_ONE;
  wp_fractional_scale_v1_send_preferred_scale(fres, TD_FRACTIONAL_SCALE_ONE);
}

static const struct wp_fractional_scale_manager_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .get_fractional_scale = manager_get_fractional_scale,
};

static void bind_fractional_scale(struct wl_client *client, void *data,
                                  uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wp_fractional_scale_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

void td_wl_fractional_scale_strip(struct td_wl_surface *surf) {
  if (surf == NULL) {
    return;
  }
  struct td_wl_fractional_scale *fs = surf->fractional_scale;
  if (fs == NULL) {
    return;
  }
  surf->fractional_scale = NULL;
  fs->surface = NULL;
  struct wl_resource *r = fs->resource;
  fs->resource = NULL;
  if (r != NULL) {
    wl_resource_destroy(r);
  }
}

int td_wl_server_install_fractional_scale(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->fractional_scale_installed) {
    return TD_ERR_BUSY;
  }
  srv->fractional_scale_global = wl_global_create(
      srv->display, &wp_fractional_scale_manager_v1_interface, 1, srv,
      bind_fractional_scale);
  if (srv->fractional_scale_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->fractional_scale_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_fractional_scale_count(const td_wl_server *srv) {
  return srv != NULL ? srv->fractional_scale_objects : 0;
}

uint32_t td_wl_server_last_fractional_scale(const td_wl_server *srv) {
  return srv != NULL ? srv->last_fractional_scale : 0;
}
