/* td-wl-subsurface.c — core wl_subcompositor / wl_subsurface (libtd-wayland).
 *
 * A wl_subsurface turns a plain wl_surface into a child placed relative to a
 * parent wl_surface.  This slice implements the protocol and records the
 * placement state (position, z-order request, sync/desync) so the scene model
 * can expose it; child pixels are not yet composited into the parent.  The
 * interface and error codes come from libwayland's core protocol
 * (wayland-server-protocol.h); no extra XML is needed.
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "td-error.h"

static void subsurface_resource_destroy(struct wl_resource *res) {
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  if (sub == NULL) {
    return;
  }
  sub->resource = NULL;
  if (sub->surface != NULL) {
    sub->surface->subsurface = NULL;
    sub->surface = NULL;
  }
  if (sub->parent != NULL) {
    wl_list_remove(&sub->parent_link);
    wl_list_init(&sub->parent_link);
    sub->parent = NULL;
  }
  wl_list_remove(&sub->link);
  wl_list_init(&sub->link);
  free(sub);
}

static void subsurface_destroy_req(struct wl_client *client,
                                   struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void subsurface_set_position(struct wl_client *client,
                                    struct wl_resource *res, int32_t x,
                                    int32_t y) {
  (void)client;
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  sub->x = x;
  sub->y = y;
  sub->srv->subsurface_positions++;
  sub->srv->have_subsurface = 1;
  sub->srv->last_subsurface_x = x;
  sub->srv->last_subsurface_y = y;
}

/* A valid restack reference is the parent surface or a sibling subsurface of
 * the same parent. */
static int sibling_ok(const struct td_wl_subsurface *sub,
                      struct wl_resource *sibling_res) {
  struct td_wl_surface *sib = wl_resource_get_user_data(sibling_res);
  if (sub->parent == NULL || sib == NULL) {
    return 0;
  }
  if (sib == sub->parent) {
    return 1;
  }
  return sib->subsurface != NULL && sib->subsurface->parent == sub->parent;
}

static void subsurface_place_above(struct wl_client *client,
                                   struct wl_resource *res,
                                   struct wl_resource *sibling) {
  (void)client;
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  if (!sibling_ok(sub, sibling)) {
    wl_resource_post_error(res, WL_SUBSURFACE_ERROR_BAD_SURFACE,
                           "invalid place_above sibling");
    return;
  }
  sub->srv->subsurface_places++;
}

static void subsurface_place_below(struct wl_client *client,
                                   struct wl_resource *res,
                                   struct wl_resource *sibling) {
  (void)client;
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  if (!sibling_ok(sub, sibling)) {
    wl_resource_post_error(res, WL_SUBSURFACE_ERROR_BAD_SURFACE,
                           "invalid place_below sibling");
    return;
  }
  sub->srv->subsurface_places++;
}

static void subsurface_set_sync(struct wl_client *client,
                                struct wl_resource *res) {
  (void)client;
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  sub->sync = 1;
  sub->srv->subsurface_sync_sets++;
  sub->srv->last_subsurface_sync = 1;
}

static void subsurface_set_desync(struct wl_client *client,
                                  struct wl_resource *res) {
  (void)client;
  struct td_wl_subsurface *sub = wl_resource_get_user_data(res);
  sub->sync = 0;
  sub->srv->subsurface_sync_sets++;
  sub->srv->last_subsurface_sync = 0;
}

static const struct wl_subsurface_interface subsurface_impl = {
    .destroy = subsurface_destroy_req,
    .set_position = subsurface_set_position,
    .place_above = subsurface_place_above,
    .place_below = subsurface_place_below,
    .set_sync = subsurface_set_sync,
    .set_desync = subsurface_set_desync,
};

static void subcompositor_destroy_req(struct wl_client *client,
                                      struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void subcompositor_get_subsurface(struct wl_client *client,
                                         struct wl_resource *res, uint32_t id,
                                         struct wl_resource *surface_res,
                                         struct wl_resource *parent_res) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_surface *child = wl_resource_get_user_data(surface_res);
  struct td_wl_surface *parent = wl_resource_get_user_data(parent_res);
  if (child == NULL || parent == NULL) {
    wl_resource_post_error(res, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                           "surface has no role object");
    return;
  }
  if (child == parent) {
    wl_resource_post_error(res, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT,
                           "parent is the child surface");
    return;
  }
  /* The child must not already have a role. */
  if (child->subsurface != NULL || child->xdg != NULL ||
      child->window != NULL) {
    wl_resource_post_error(res, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                           "surface already has a role");
    return;
  }
  /* The parent must not be a descendant of the child. */
  for (struct td_wl_surface *p = parent;
       p != NULL && p->subsurface != NULL && p->subsurface->parent != NULL;
       p = p->subsurface->parent) {
    if (p == child) {
      wl_resource_post_error(res, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT,
                             "parent is a descendant of the child");
      return;
    }
  }

  struct td_wl_subsurface *sub = calloc(1, sizeof(*sub));
  if (sub == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct wl_resource *sres = wl_resource_create(
      client, &wl_subsurface_interface, wl_resource_get_version(res), id);
  if (sres == NULL) {
    free(sub);
    wl_client_post_no_memory(client);
    return;
  }
  sub->srv = srv;
  sub->resource = sres;
  sub->surface = child;
  sub->parent = parent;
  sub->sync = 1; /* synchronized by default */
  wl_list_init(&sub->parent_link);
  wl_list_insert(parent->subsurfaces.prev, &sub->parent_link);
  wl_list_insert(srv->subsurfaces.prev, &sub->link);
  child->subsurface = sub;
  wl_resource_set_implementation(sres, &subsurface_impl, sub,
                                 subsurface_resource_destroy);
  srv->subsurfaces_created++;
}

static const struct wl_subcompositor_interface subcompositor_impl = {
    .destroy = subcompositor_destroy_req,
    .get_subsurface = subcompositor_get_subsurface,
};

static void bind_subcompositor(struct wl_client *client, void *data,
                               uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wl_subcompositor_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &subcompositor_impl, srv, NULL);
}

int td_wl_server_install_subcompositor(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->subcompositor_installed) {
    return TD_ERR_BUSY;
  }
  srv->subcompositor_global =
      wl_global_create(srv->display, &wl_subcompositor_interface, 1, srv,
                       bind_subcompositor);
  if (srv->subcompositor_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->subcompositor_installed = 1;
  return TD_OK;
}

void td_wl_subsurface_strip(struct td_wl_surface *surf) {
  if (surf == NULL) {
    return;
  }
  /* Drop this surface's own subsurface role (as a child). */
  if (surf->subsurface != NULL) {
    struct td_wl_subsurface *sub = surf->subsurface;
    surf->subsurface = NULL;
    sub->surface = NULL;
    if (sub->resource != NULL) {
      wl_resource_destroy(sub->resource); /* frees sub via destroy callback */
    }
  }
  /* Detach any children: their parent is gone, so they become inert. */
  struct td_wl_subsurface *s, *tmp;
  wl_list_for_each_safe(s, tmp, &surf->subsurfaces, parent_link) {
    s->parent = NULL;
    wl_list_remove(&s->parent_link);
    wl_list_init(&s->parent_link);
  }
}

uint64_t td_wl_server_subsurface_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_subsurface *s;
  wl_list_for_each(s, (struct wl_list *)&srv->subsurfaces, link) {
    (void)s;
    n++;
  }
  return n;
}

uint64_t td_wl_server_subsurface_position_count(const td_wl_server *srv) {
  return srv != NULL ? srv->subsurface_positions : 0;
}

uint64_t td_wl_server_subsurface_place_count(const td_wl_server *srv) {
  return srv != NULL ? srv->subsurface_places : 0;
}

int td_wl_server_last_subsurface(const td_wl_server *srv,
                                 td_wl_subsurface_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_subsurface) {
    return TD_ERR_NOTFOUND;
  }
  out->x = srv->last_subsurface_x;
  out->y = srv->last_subsurface_y;
  out->sync = srv->last_subsurface_sync;
  out->has_parent = 1;
  return TD_OK;
}