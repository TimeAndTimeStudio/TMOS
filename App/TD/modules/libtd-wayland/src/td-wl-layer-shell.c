/* td-wl-layer-shell.c — wlr-layer-shell-unstable-v1 (zwlr_layer_shell_v1).
 *
 *   zwlr_layer_shell_v1.get_layer_surface(surface, output, layer, namespace)
 *       -> zwlr_layer_surface_v1
 *
 * A layer surface lets the shell place panels, wallpapers and overlays on a
 * named layer (background/bottom/top/overlay).  The client sets anchor, size,
 * exclusive zone, margins and keyboard interactivity, then does an initial
 * commit; the compositor replies with a configure carrying the resolved size and
 * the client acks it before attaching a buffer.  State is applied at
 * wl_surface.commit (double-buffered by the protocol).
 *
 * This first slice models the role, resolves geometry from anchor + margins and
 * tracks configure/ack/map.  Exclusive zones do not yet shrink the usable area
 * of regular windows, and layer surfaces are not composited into the GPU scene
 * (they are queryable via td_wl_server_layer_at).
 */
#include "td-wl-internal.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "wlr-layer-shell-unstable-v1-server-protocol.h"

#define TD_WL_MAX_LAYER_NAMESPACE 64

/* ------------------------------------------------------------- helpers */

static int valid_layer(uint32_t layer) {
  return layer <= ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
}

/* Resolve a layer surface's output-space geometry from its anchor + margins.
 * width/height of 0 mean "compositor assigns": stretch across the anchored axis
 * (or the full output when unanchored on both opposite edges). */
static void resolve_geometry(struct td_wl_server *srv,
                             struct td_wl_layer_surface *l, int32_t *ox,
                             int32_t *oy, int32_t *ow, int32_t *oh) {
  int32_t out_w = srv->output_width > 0 ? srv->output_width : TD_WL_OUTPUT_WIDTH;
  int32_t out_h =
      srv->output_height > 0 ? srv->output_height : TD_WL_OUTPUT_HEIGHT;

  int32_t w = (int32_t)l->width;
  int32_t h = (int32_t)l->height;
  if (w == 0) {
    w = out_w - l->margin_left - l->margin_right;
  }
  if (h == 0) {
    h = out_h - l->margin_top - l->margin_bottom;
  }
  if (w < 1) {
    w = 1;
  }
  if (h < 1) {
    h = 1;
  }

  int anchor_left = (l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) != 0;
  int anchor_right = (l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) != 0;
  int anchor_top = (l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) != 0;
  int anchor_bottom = (l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) != 0;

  int32_t x;
  if (anchor_left && anchor_right) {
    x = l->margin_left;
  } else if (anchor_left) {
    x = l->margin_left;
  } else if (anchor_right) {
    x = out_w - w - l->margin_right;
  } else {
    x = (out_w - w) / 2;
  }

  int32_t y;
  if (anchor_top && anchor_bottom) {
    y = l->margin_top;
  } else if (anchor_top) {
    y = l->margin_top;
  } else if (anchor_bottom) {
    y = out_h - h - l->margin_bottom;
  } else {
    y = (out_h - h) / 2;
  }

  *ox = x;
  *oy = y;
  *ow = w;
  *oh = h;
}

static void remember_last(struct td_wl_server *srv,
                          const struct td_wl_layer_surface *l) {
  td_wl_layer_info *out = &srv->last_layer;
  memset(out, 0, sizeof(*out));
  out->layer = l->layer;
  out->anchor = l->anchor;
  out->exclusive_zone = l->exclusive_zone;
  out->margin_top = l->margin_top;
  out->margin_right = l->margin_right;
  out->margin_bottom = l->margin_bottom;
  out->margin_left = l->margin_left;
  out->keyboard_interactivity = l->keyboard_interactivity;
  out->width = l->width;
  out->height = l->height;
  out->configured = l->configured;
  out->acked = l->acked;
  out->mapped = l->mapped;
  out->x = l->x;
  out->y = l->y;
  out->w = l->w;
  out->h = l->h;
  memcpy(out->namespace, l->namespace, sizeof(out->namespace));
  srv->have_layer = 1;
}

/* ------------------------------------------------- layer_surface object */

static void layer_resource_destroy(struct wl_resource *res) {
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  if (l == NULL) {
    return;
  }
  l->resource = NULL;
  if (l->surface != NULL && l->surface->layer == l) {
    l->surface->layer = NULL;
  }
  td_wl_buffer_unref(l->buffer);
  l->buffer = NULL;
  wl_list_remove(&l->link);
  wl_list_init(&l->link);
  free(l);
}

static void layer_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void layer_set_size(struct wl_client *client, struct wl_resource *res,
                           uint32_t width, uint32_t height) {
  (void)client;
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  l->width = width;
  l->height = height;
}

static void layer_set_anchor(struct wl_client *client, struct wl_resource *res,
                             uint32_t anchor) {
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  if (anchor > (ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT)) {
    wl_resource_post_error(res,
                           ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_ANCHOR,
                           "invalid anchor bitfield");
    return;
  }
  (void)client;
  l->anchor = anchor;
}

static void layer_set_exclusive_zone(struct wl_client *client,
                                     struct wl_resource *res, int32_t zone) {
  (void)client;
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  l->exclusive_zone = zone;
}

static void layer_set_margin(struct wl_client *client, struct wl_resource *res,
                             int32_t top, int32_t right, int32_t bottom,
                             int32_t left) {
  (void)client;
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  l->margin_top = top;
  l->margin_right = right;
  l->margin_bottom = bottom;
  l->margin_left = left;
}

static void layer_set_keyboard_interactivity(struct wl_client *client,
                                             struct wl_resource *res,
                                             uint32_t interactivity) {
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  if (interactivity >
      ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
    wl_resource_post_error(
        res, ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_KEYBOARD_INTERACTIVITY,
        "invalid keyboard interactivity");
    return;
  }
  (void)client;
  l->keyboard_interactivity = interactivity;
}

static void layer_get_popup(struct wl_client *client, struct wl_resource *res,
                            struct wl_resource *popup) {
  (void)client;
  (void)res;
  (void)popup; /* parent assignment recorded only; popups not placed yet */
}

static void layer_ack_configure(struct wl_client *client,
                                struct wl_resource *res, uint32_t serial) {
  (void)client;
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  if (serial != l->last_serial) {
    wl_resource_post_error(res,
                           ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_SURFACE_STATE,
                           "ack_configure with unknown serial");
    return;
  }
  l->acked = 1;
  l->srv->layer_acks++;
}

static void layer_set_layer(struct wl_client *client, struct wl_resource *res,
                            uint32_t layer) {
  struct td_wl_layer_surface *l = wl_resource_get_user_data(res);
  if (!valid_layer(layer)) {
    wl_resource_post_error(res, ZWLR_LAYER_SHELL_V1_ERROR_INVALID_LAYER,
                           "invalid layer");
    return;
  }
  (void)client;
  l->layer = layer;
}

static void layer_set_exclusive_edge(struct wl_client *client,
                                     struct wl_resource *res, uint32_t edge) {
  (void)client;
  (void)res;
  (void)edge; /* exclusive-edge disambiguation recorded only */
}

static const struct zwlr_layer_surface_v1_interface layer_surface_impl = {
    .set_size = layer_set_size,
    .set_anchor = layer_set_anchor,
    .set_exclusive_zone = layer_set_exclusive_zone,
    .set_margin = layer_set_margin,
    .set_keyboard_interactivity = layer_set_keyboard_interactivity,
    .get_popup = layer_get_popup,
    .ack_configure = layer_ack_configure,
    .destroy = layer_destroy,
    .set_layer = layer_set_layer,
    .set_exclusive_edge = layer_set_exclusive_edge,
};

/* ------------------------------------------------------------- manager */

static void shell_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void shell_get_layer_surface(struct wl_client *client,
                                    struct wl_resource *res, uint32_t id,
                                    struct wl_resource *surface,
                                    struct wl_resource *output, uint32_t layer,
                                    const char *namespace) {
  (void)output;
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (surface == NULL ||
      wl_resource_get_interface(surface) != &wl_surface_interface) {
    wl_resource_post_error(res, ZWLR_LAYER_SHELL_V1_ERROR_ROLE,
                           "get_layer_surface on a non-wl_surface");
    return;
  }
  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf == NULL) {
    wl_resource_post_error(res, ZWLR_LAYER_SHELL_V1_ERROR_ROLE,
                           "invalid surface");
    return;
  }
  if (!valid_layer(layer)) {
    wl_resource_post_error(res, ZWLR_LAYER_SHELL_V1_ERROR_INVALID_LAYER,
                           "invalid layer");
    return;
  }
  if (surf->xdg != NULL || surf->layer != NULL) {
    wl_resource_post_error(res, ZWLR_LAYER_SHELL_V1_ERROR_ROLE,
                           "wl_surface already has a role");
    return;
  }
  struct wl_resource *lres = wl_resource_create(
      client, &zwlr_layer_surface_v1_interface, wl_resource_get_version(res),
      id);
  if (lres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_layer_surface *l = calloc(1, sizeof(*l));
  if (l == NULL) {
    wl_resource_destroy(lres);
    wl_client_post_no_memory(client);
    return;
  }
  l->srv = srv;
  l->resource = lres;
  l->surface = surf;
  l->layer = layer;
  l->keyboard_interactivity =
      ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE;
  if (namespace != NULL) {
    strncpy(l->namespace, namespace, TD_WL_MAX_LAYER_NAMESPACE - 1);
    l->namespace[TD_WL_MAX_LAYER_NAMESPACE - 1] = '\0';
  }
  wl_list_init(&l->link);
  wl_list_insert(srv->layer_surfaces.prev, &l->link);
  surf->layer = l;
  wl_resource_set_implementation(lres, &layer_surface_impl, l,
                                 layer_resource_destroy);
  srv->layer_surfaces_created++;
  remember_last(srv, l);
}

static const struct zwlr_layer_shell_v1_interface layer_shell_impl = {
    .get_layer_surface = shell_get_layer_surface,
    .destroy = shell_destroy,
};

static void bind_layer_shell(struct wl_client *client, void *data,
                             uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 4) {
    version = 4;
  }
  struct wl_resource *res = wl_resource_create(
      client, &zwlr_layer_shell_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &layer_shell_impl, srv, NULL);
}

int td_wl_server_install_layer_shell(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->layer_shell_installed) {
    return TD_ERR_BUSY;
  }
  srv->layer_shell_global = wl_global_create(
      srv->display, &zwlr_layer_shell_v1_interface, 4, srv,
      bind_layer_shell);
  if (srv->layer_shell_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->layer_shell_installed = 1;
  return TD_OK;
}

/* --------------------------------------------------------------- hooks */

int td_wl_layer_on_commit(struct td_wl_surface *surf, int had_buffer) {
  if (surf == NULL || surf->layer == NULL) {
    return 0;
  }
  struct td_wl_layer_surface *l = surf->layer;
  struct td_wl_server *srv = l->srv;

  int32_t x, y, w, h;
  resolve_geometry(srv, l, &x, &y, &w, &h);

  if (!l->configured) {
    uint32_t serial = wl_display_next_serial(srv->display);
    l->last_serial = serial;
    l->configured = 1;
    zwlr_layer_surface_v1_send_configure(l->resource, serial, (uint32_t)w,
                                         (uint32_t)h);
    srv->layer_configures++;
    remember_last(srv, l);
    return 0;
  }

  if (had_buffer && surf->pending != NULL) {
    /* The client maps with its committed buffer; retain it for compositing. */
    td_wl_buffer_ref(surf->pending);
    td_wl_buffer_unref(l->buffer);
    l->buffer = surf->pending;
    l->buffer_w = surf->pending->width;
    l->buffer_h = surf->pending->height;
    l->x = x;
    l->y = y;
    l->w = w;
    l->h = h;
    if (!l->mapped) {
      l->mapped = 1;
      srv->layer_mapped++; /* map transitions only, not every commit */
    }
    remember_last(srv, l);
  } else if (!had_buffer) {
    /* A commit without a buffer detaches the layer surface. */
    td_wl_buffer_unref(l->buffer);
    l->buffer = NULL;
    l->mapped = 0;
  }
  return 0;
}

void td_wl_layer_strip(struct td_wl_surface *surf) {
  if (surf == NULL || surf->layer == NULL) {
    return;
  }
  struct td_wl_layer_surface *l = surf->layer;
  surf->layer = NULL;
  /* Drop any pointer focus this layer surface still owns. */
  if (l->srv != NULL) {
    struct td_wl_pointer *p;
    wl_list_for_each(p, &l->srv->seat.pointers, link) {
      if (p->entered_layer == surf->resource) {
        p->entered_layer = NULL;
      }
    }
  }
  if (l->resource != NULL) {
    zwlr_layer_surface_v1_send_closed(l->resource);
    l->srv->layer_closed++;
  }
  /* The resource, if any, owns `l`; its destroy callback frees it.  When there
   * is no resource (client already gone), free it here. */
  if (l->resource == NULL) {
    td_wl_buffer_unref(l->buffer);
    l->buffer = NULL;
    wl_list_remove(&l->link);
    wl_list_init(&l->link);
    free(l);
  } else {
    l->surface = NULL;
  }
}

/* ------------------------------------------------------------- queries */

int td_wl_server_layer_exclusive(const td_wl_server *srv, int32_t *top,
                                 int32_t *bottom, int32_t *left,
                                 int32_t *right) {
  if (top != NULL) {
    *top = 0;
  }
  if (bottom != NULL) {
    *bottom = 0;
  }
  if (left != NULL) {
    *left = 0;
  }
  if (right != NULL) {
    *right = 0;
  }
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_layer_surface *l;
  wl_list_for_each(l, (struct wl_list *)&srv->layer_surfaces, link) {
    if (!l->mapped || l->exclusive_zone <= 0) {
      continue;
    }
    /* A horizontal anchor (top/bottom) wins: a top bar anchored to
     * TOP|LEFT|RIGHT reserves the top edge only, not the sides. */
    int vertical = (l->anchor & (ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                 ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM)) != 0;
    if (vertical) {
      if ((l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) != 0 &&
          top != NULL) {
        *top += l->exclusive_zone;
      }
      if ((l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) != 0 &&
          bottom != NULL) {
        *bottom += l->exclusive_zone;
      }
    } else {
      if ((l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) != 0 &&
          left != NULL) {
        *left += l->exclusive_zone;
      }
      if ((l->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) != 0 &&
          right != NULL) {
        *right += l->exclusive_zone;
      }
    }
  }
  return TD_OK;
}

uint64_t td_wl_server_layer_surface_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_layer_surface *l;
  wl_list_for_each(l, (struct wl_list *)&srv->layer_surfaces, link) {
    (void)l;
    n++;
  }
  return n;
}

uint64_t td_wl_server_layer_surface_created_count(const td_wl_server *srv) {
  return srv != NULL ? srv->layer_surfaces_created : 0;
}

uint64_t td_wl_server_layer_configure_count(const td_wl_server *srv) {
  return srv != NULL ? srv->layer_configures : 0;
}

uint64_t td_wl_server_layer_ack_count(const td_wl_server *srv) {
  return srv != NULL ? srv->layer_acks : 0;
}

uint64_t td_wl_server_layer_visible_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_layer_surface *l;
  wl_list_for_each(l, (struct wl_list *)&srv->layer_surfaces, link) {
    if (l->mapped) {
      n++;
    }
  }
  return n;
}

uint64_t td_wl_server_layer_mapped_count(const td_wl_server *srv) {
  return srv != NULL ? srv->layer_mapped : 0;
}

uint64_t td_wl_server_layer_closed_count(const td_wl_server *srv) {
  return srv != NULL ? srv->layer_closed : 0;
}

int td_wl_server_last_layer(const td_wl_server *srv, td_wl_layer_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_layer) {
    return TD_ERR_NOTFOUND;
  }
  *out = srv->last_layer;
  return TD_OK;
}

struct td_wl_layer_surface *td_wl_layer_surface_at(struct td_wl_server *srv,
                                                   int32_t x, int32_t y) {
  if (srv == NULL) {
    return NULL;
  }
  for (int want = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
       want >= ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND; want--) {
    struct td_wl_layer_surface *l;
    wl_list_for_each_reverse(l, &srv->layer_surfaces, link) {
      if (!l->mapped || (int)l->layer != want) {
        continue;
      }
      if (x >= l->x && x < l->x + l->w && y >= l->y && y < l->y + l->h) {
        return l;
      }
    }
  }
  return NULL;
}

struct td_wl_layer_surface *td_wl_layer_keyboard_owner(struct td_wl_server *srv) {
  if (srv == NULL) {
    return NULL;
  }
  for (int want = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
       want >= ZWLR_LAYER_SHELL_V1_LAYER_TOP; want--) {
    struct td_wl_layer_surface *l;
    wl_list_for_each_reverse(l, &srv->layer_surfaces, link) {
      if (!l->mapped || (int)l->layer != want) {
        continue;
      }
      if (l->keyboard_interactivity !=
          ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE) {
        return l;
      }
    }
  }
  return NULL;
}

int td_wl_server_layer_at(const td_wl_server *srv, int32_t x, int32_t y,
                          td_wl_layer_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  /* Walk the layers from top (overlay) to bottom (background); within a layer
   * the most recently created surface wins. */
  for (int want = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
       want >= ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND; want--) {
    struct td_wl_layer_surface *best = NULL;
    struct td_wl_layer_surface *l;
    wl_list_for_each_reverse(l, (struct wl_list *)&srv->layer_surfaces, link) {
      if (!l->mapped || (int)l->layer != want) {
        continue;
      }
      if (x >= l->x && x < l->x + l->w && y >= l->y && y < l->y + l->h) {
        best = l;
        break;
      }
    }
    if (best != NULL) {
      remember_last((struct td_wl_server *)srv, best);
      *out = srv->last_layer;
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}
