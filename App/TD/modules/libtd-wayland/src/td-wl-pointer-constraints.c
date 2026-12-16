/* td-wl-pointer-constraints.c — pointer-constraints + relative-pointer server.
 *
 * Two small pointer extensions used by games, remote-desktop and Chromium:
 *
 *   zwp_pointer_constraints_v1.lock_pointer(surface, pointer, region, lifetime)
 *       -> zwp_locked_pointer_v1  (locked / unlocked)
 *   zwp_pointer_constraints_v1.confine_pointer(surface, pointer, region, lifetime)
 *       -> zwp_confined_pointer_v1  (confined / unconfined)
 *   zwp_relative_pointer_manager_v1.get_relative_pointer(pointer)
 *       -> zwp_relative_pointer_v1  (relative_motion)
 *
 * The constraints take effect immediately (there is no user-interaction gate to
 * model): creating a lock sends `locked` and creating a confine sends
 * `confined`.  While a lock is active on the seat, td-wl-input.c suppresses
 * wl_pointer.motion (per the protocol) but still emits relative_motion; while a
 * confine is active it clamps the pointer to the entered surface.  There is one
 * seat, so a constraint applies to every pointer bound to it, and the client's
 * region argument is not yet used for geometry (surfaces have no stored region).
 */
#include "td-wl-internal.h"

#include <stdlib.h>
#include <string.h>

#include "pointer-constraints-unstable-v1-server-protocol.h"
#include "relative-pointer-unstable-v1-server-protocol.h"
#include "td-error.h"

/* ------------------------------------------------------- locked pointer */

static void locked_resource_destroy(struct wl_resource *res) {
  struct td_wl_locked_pointer *lp = wl_resource_get_user_data(res);
  if (lp == NULL) {
    return;
  }
  lp->resource = NULL;
  wl_list_remove(&lp->link);
  wl_list_init(&lp->link);
  free(lp);
}

static void locked_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void locked_set_cursor_position_hint(struct wl_client *client,
                                            struct wl_resource *res,
                                            wl_fixed_t sx, wl_fixed_t sy) {
  (void)client;
  (void)res;
  (void)sx;
  (void)sy;
  /* Recorded state only: this compositor has no pointer warp yet. */
}

static void locked_set_region(struct wl_client *client, struct wl_resource *res,
                              struct wl_resource *region) {
  (void)client;
  (void)res;
  (void)region;
}

static const struct zwp_locked_pointer_v1_interface locked_impl = {
    .destroy = locked_destroy,
    .set_cursor_position_hint = locked_set_cursor_position_hint,
    .set_region = locked_set_region,
};

/* ----------------------------------------------------- confined pointer */

static void confined_resource_destroy(struct wl_resource *res) {
  struct td_wl_confined_pointer *cp = wl_resource_get_user_data(res);
  if (cp == NULL) {
    return;
  }
  cp->resource = NULL;
  wl_list_remove(&cp->link);
  wl_list_init(&cp->link);
  free(cp);
}

static void confined_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void confined_set_region(struct wl_client *client,
                                struct wl_resource *res,
                                struct wl_resource *region) {
  (void)client;
  (void)res;
  (void)region;
}

static const struct zwp_confined_pointer_v1_interface confined_impl = {
    .destroy = confined_destroy,
    .set_region = confined_set_region,
};

/* -------------------------------------------------------------- manager */

static void pc_manager_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

/* True when `client` already holds a lock or confine for `surface`. */
static int already_constrained(struct td_wl_server *srv,
                               struct wl_resource *surface) {
  struct td_wl_locked_pointer *lp;
  wl_list_for_each(lp, &srv->pc_locks, link) {
    if (lp->surface == surface) {
      return 1;
    }
  }
  struct td_wl_confined_pointer *cp;
  wl_list_for_each(cp, &srv->pc_confines, link) {
    if (cp->surface == surface) {
      return 1;
    }
  }
  return 0;
}

static void manager_lock_pointer(struct wl_client *client,
                                 struct wl_resource *res, uint32_t id,
                                 struct wl_resource *surface,
                                 struct wl_resource *pointer,
                                 struct wl_resource *region,
                                 uint32_t lifetime) {
  (void)pointer;
  (void)region;
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (surface == NULL ||
      wl_resource_get_interface(surface) != &wl_surface_interface) {
    wl_client_post_implementation_error(client, "lock: not a wl_surface");
    return;
  }
  if (already_constrained(srv, surface)) {
    wl_resource_post_error(res, ZWP_POINTER_CONSTRAINTS_V1_ERROR_ALREADY_CONSTRAINED,
                           "surface already has a pointer constraint");
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *lres = wl_resource_create(
      client, &zwp_locked_pointer_v1_interface, version, id);
  if (lres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_locked_pointer *lp = calloc(1, sizeof(*lp));
  if (lp == NULL) {
    wl_resource_destroy(lres);
    wl_client_post_no_memory(client);
    return;
  }
  lp->srv = srv;
  lp->resource = lres;
  lp->surface = surface;
  lp->lifetime = lifetime;
  lp->active = 1;
  wl_list_init(&lp->link);
  wl_list_insert(srv->pc_locks.prev, &lp->link);
  wl_resource_set_implementation(lres, &locked_impl, lp,
                                 locked_resource_destroy);
  srv->pc_locks_created++;
  zwp_locked_pointer_v1_send_locked(lres);
  srv->pc_locked_events++;
}

static void manager_confine_pointer(struct wl_client *client,
                                    struct wl_resource *res, uint32_t id,
                                    struct wl_resource *surface,
                                    struct wl_resource *pointer,
                                    struct wl_resource *region,
                                    uint32_t lifetime) {
  (void)pointer;
  (void)region;
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (surface == NULL ||
      wl_resource_get_interface(surface) != &wl_surface_interface) {
    wl_client_post_implementation_error(client, "confine: not a wl_surface");
    return;
  }
  if (already_constrained(srv, surface)) {
    wl_resource_post_error(res, ZWP_POINTER_CONSTRAINTS_V1_ERROR_ALREADY_CONSTRAINED,
                           "surface already has a pointer constraint");
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *cres = wl_resource_create(
      client, &zwp_confined_pointer_v1_interface, version, id);
  if (cres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_confined_pointer *cp = calloc(1, sizeof(*cp));
  if (cp == NULL) {
    wl_resource_destroy(cres);
    wl_client_post_no_memory(client);
    return;
  }
  cp->srv = srv;
  cp->resource = cres;
  cp->surface = surface;
  cp->lifetime = lifetime;
  cp->active = 1;
  wl_list_init(&cp->link);
  wl_list_insert(srv->pc_confines.prev, &cp->link);
  wl_resource_set_implementation(cres, &confined_impl, cp,
                                 confined_resource_destroy);
  srv->pc_confines_created++;
  zwp_confined_pointer_v1_send_confined(cres);
  srv->pc_confined_events++;
}

static const struct zwp_pointer_constraints_v1_interface pc_manager_impl = {
    .destroy = pc_manager_destroy,
    .lock_pointer = manager_lock_pointer,
    .confine_pointer = manager_confine_pointer,
};

static void bind_pointer_constraints(struct wl_client *client, void *data,
                                     uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &zwp_pointer_constraints_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &pc_manager_impl, srv, NULL);
}

int td_wl_server_install_pointer_constraints(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->pc_installed) {
    return TD_ERR_BUSY;
  }
  srv->pc_global = wl_global_create(
      srv->display, &zwp_pointer_constraints_v1_interface, 1, srv,
      bind_pointer_constraints);
  if (srv->pc_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->pc_installed = 1;
  return TD_OK;
}

/* --------------------------------------------------- relative pointer */

static void rel_resource_destroy(struct wl_resource *res) {
  struct td_wl_relative_pointer *rp = wl_resource_get_user_data(res);
  if (rp == NULL) {
    return;
  }
  rp->resource = NULL;
  wl_list_remove(&rp->link);
  wl_list_init(&rp->link);
  free(rp);
}

static void rel_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zwp_relative_pointer_v1_interface rel_impl = {
    .destroy = rel_destroy,
};

static void rp_manager_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void rp_manager_get_relative_pointer(struct wl_client *client,
                                            struct wl_resource *res, uint32_t id,
                                            struct wl_resource *pointer) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (pointer == NULL ||
      wl_resource_get_interface(pointer) != &wl_pointer_interface) {
    wl_client_post_implementation_error(client, "get_relative_pointer: not a "
                                                "wl_pointer");
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *rres = wl_resource_create(
      client, &zwp_relative_pointer_v1_interface, version, id);
  if (rres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_relative_pointer *rp = calloc(1, sizeof(*rp));
  if (rp == NULL) {
    wl_resource_destroy(rres);
    wl_client_post_no_memory(client);
    return;
  }
  rp->srv = srv;
  rp->resource = rres;
  rp->pointer = pointer; /* borrowed */
  wl_list_init(&rp->link);
  wl_list_insert(srv->rel_pointers.prev, &rp->link);
  wl_resource_set_implementation(rres, &rel_impl, rp, rel_resource_destroy);
  srv->rel_pointers_created++;
}

static const struct zwp_relative_pointer_manager_v1_interface rp_manager_impl = {
    .destroy = rp_manager_destroy,
    .get_relative_pointer = rp_manager_get_relative_pointer,
};

static void bind_relative_pointer(struct wl_client *client, void *data,
                                  uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &zwp_relative_pointer_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &rp_manager_impl, srv, NULL);
}

int td_wl_server_install_relative_pointer(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->rp_installed) {
    return TD_ERR_BUSY;
  }
  srv->rp_global = wl_global_create(
      srv->display, &zwp_relative_pointer_manager_v1_interface, 1, srv,
      bind_relative_pointer);
  if (srv->rp_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->rp_installed = 1;
  return TD_OK;
}

/* ----------------------------------------------------------- queries */

int td_wl_server_pointer_locked(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_locked_pointer *lp;
  wl_list_for_each(lp, (struct wl_list *)&srv->pc_locks, link) {
    if (lp->active) {
      return 1;
    }
  }
  return 0;
}

int td_wl_server_pointer_confined(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_confined_pointer *cp;
  wl_list_for_each(cp, (struct wl_list *)&srv->pc_confines, link) {
    if (cp->active) {
      return 1;
    }
  }
  return 0;
}

void td_wl_server_emit_relative_motion(td_wl_server *srv, uint32_t time,
                                       wl_fixed_t dx, wl_fixed_t dy) {
  if (srv == NULL || srv->rel_pointers.next == NULL) {
    return;
  }
  uint64_t us = (uint64_t)time * 1000u;
  uint32_t hi = (uint32_t)(us >> 32);
  uint32_t lo = (uint32_t)(us & 0xffffffffu);
  struct td_wl_relative_pointer *rp;
  int sent = 0;
  wl_list_for_each(rp, &srv->rel_pointers, link) {
    zwp_relative_pointer_v1_send_relative_motion(rp->resource, hi, lo, dx, dy, dx,
                                                 dy);
    sent++;
  }
  if (sent > 0) {
    srv->rel_motion_sent++;
    srv->last_rel_dx = dx;
    srv->last_rel_dy = dy;
  }
}

uint64_t td_wl_server_pointer_lock_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_locked_pointer *lp;
  wl_list_for_each(lp, (struct wl_list *)&srv->pc_locks, link) {
    (void)lp;
    n++;
  }
  return n;
}

uint64_t td_wl_server_pointer_lock_active_count(const td_wl_server *srv) {
  return td_wl_server_pointer_locked(srv) ? 1 : 0;
}

uint64_t td_wl_server_pointer_confine_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_confined_pointer *cp;
  wl_list_for_each(cp, (struct wl_list *)&srv->pc_confines, link) {
    (void)cp;
    n++;
  }
  return n;
}

uint64_t td_wl_server_pointer_confine_active_count(const td_wl_server *srv) {
  return td_wl_server_pointer_confined(srv) ? 1 : 0;
}

uint64_t td_wl_server_relative_pointer_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_relative_pointer *rp;
  wl_list_for_each(rp, (struct wl_list *)&srv->rel_pointers, link) {
    (void)rp;
    n++;
  }
  return n;
}

uint64_t td_wl_server_locked_pointer_event_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pc_locked_events : 0;
}

uint64_t td_wl_server_unlocked_pointer_event_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pc_unlocked_events : 0;
}

uint64_t td_wl_server_confined_pointer_event_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pc_confined_events : 0;
}

uint64_t td_wl_server_unconfined_pointer_event_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pc_unconfined_events : 0;
}

uint64_t td_wl_server_relative_motion_count(const td_wl_server *srv) {
  return srv != NULL ? srv->rel_motion_sent : 0;
}

int td_wl_server_last_relative_motion(const td_wl_server *srv, int32_t *dx,
                                      int32_t *dy) {
  if (srv == NULL || dx == NULL || dy == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->rel_motion_sent == 0) {
    return TD_ERR_NOTFOUND;
  }
  *dx = srv->last_rel_dx;
  *dy = srv->last_rel_dy;
  return TD_OK;
}

void td_wl_pointer_constraints_strip(struct td_wl_surface *surf) {
  if (surf == NULL) {
    return;
  }
  struct td_wl_server *srv = surf->srv;
  if (srv == NULL) {
    return;
  }
  struct td_wl_locked_pointer *lp;
  wl_list_for_each(lp, &srv->pc_locks, link) {
    if (lp->surface == surf->resource) {
      if (lp->active && lp->resource != NULL) {
        zwp_locked_pointer_v1_send_unlocked(lp->resource);
        srv->pc_unlocked_events++;
      }
      lp->active = 0;
      lp->surface = NULL;
    }
  }
  struct td_wl_confined_pointer *cp;
  wl_list_for_each(cp, &srv->pc_confines, link) {
    if (cp->surface == surf->resource) {
      if (cp->active && cp->resource != NULL) {
        zwp_confined_pointer_v1_send_unconfined(cp->resource);
        srv->pc_unconfined_events++;
      }
      cp->active = 0;
      cp->surface = NULL;
    }
  }
}
