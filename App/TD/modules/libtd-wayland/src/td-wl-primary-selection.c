/* td-wl-primary-selection.c — zwp_primary_selection_device_manager_v1 server.
 *
 * Implements the primary-selection (middle-click paste) protocol: a client
 * creates a zwp_primary_selection_source_v1 advertising mime types and sets it
 * as the seat's primary selection; the server creates a
 * zwp_primary_selection_offer_v1 on every *other* device and sends
 * `selection`.  A destination's `receive(mime, fd)` is forwarded as
 * `zwp_primary_selection_source_v1.send(mime, fd)` to the source client, so the
 * bytes travel through a pipe over the Wayland socket (no server buffering).
 *
 * This mirrors the core wl_data_device_manager selection path, minus the
 * drag-and-drop / action machinery that primary selection does not have.
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "primary-selection-unstable-v1-server-protocol.h"
#include "td-error.h"

/* ------------------------------------------------------------------ offer */

static void primary_offer_resource_destroy(struct wl_resource *res) {
  struct td_wl_primary_offer *off = wl_resource_get_user_data(res);
  if (off == NULL) {
    return;
  }
  off->resource = NULL;
  wl_list_remove(&off->link);
  wl_list_init(&off->link);
  free(off);
}

static void primary_offer_receive(struct wl_client *client,
                                  struct wl_resource *res,
                                  const char *mime_type, int32_t fd) {
  (void)client;
  struct td_wl_primary_offer *off = wl_resource_get_user_data(res);
  struct td_wl_server *srv = off->srv;
  int handed_off = 0;
  if (off->source != NULL && off->source->resource != NULL &&
      mime_type != NULL) {
    int p[2];
    if (srv->clipboard != NULL && pipe(p) == 0) {
      /* Tee the primary selection into the store while forwarding. */
      zwp_primary_selection_source_v1_send_send(off->source->resource,
                                                mime_type, p[1]);
      close(p[1]);
      if (srv->loop != NULL &&
          td_wl_capture_begin(srv, p[0], fd, 1, mime_type) == TD_OK) {
        handed_off = 1;
      } else {
        wl_display_flush_clients(srv->display);
        (void)td_clipboard_capture_to(srv->clipboard, 1, mime_type, p[0], fd);
        close(p[0]);
      }
    } else {
      /* Forward to the source; libwayland copies the fd onto the source
       * client's socket, so we drop our copy afterwards. */
      zwp_primary_selection_source_v1_send_send(off->source->resource,
                                                mime_type, fd);
    }
  }
  if (!handed_off) {
    close(fd);
  }
  srv->primary_receives++;
}

static void primary_offer_destroy(struct wl_client *client,
                                  struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zwp_primary_selection_offer_v1_interface offer_impl = {
    .receive = primary_offer_receive,
    .destroy = primary_offer_destroy,
};

/* ----------------------------------------------------------------- source */

static void primary_source_resource_destroy(struct wl_resource *res) {
  struct td_wl_primary_source *src = wl_resource_get_user_data(res);
  if (src == NULL) {
    return;
  }
  src->resource = NULL;
  struct td_wl_primary_offer *off;
  wl_list_for_each(off, &src->srv->primary_offers, link) {
    if (off->source == src) {
      off->source = NULL;
    }
  }
  if (src->srv->primary_source == src) {
    src->srv->primary_source = NULL;
    src->srv->have_primary_selection = 0;
  }
  wl_list_remove(&src->link);
  wl_list_init(&src->link);
  free(src);
}

static void primary_source_offer(struct wl_client *client,
                                 struct wl_resource *res,
                                 const char *mime_type) {
  (void)client;
  struct td_wl_primary_source *src = wl_resource_get_user_data(res);
  if (mime_type == NULL || src->n_mimes >= TD_WL_MAX_MIME) {
    return;
  }
  snprintf(src->mimes[src->n_mimes], TD_WL_MIME_LEN, "%s", mime_type);
  src->n_mimes++;
}

static void primary_source_destroy(struct wl_client *client,
                                   struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zwp_primary_selection_source_v1_interface source_impl = {
    .offer = primary_source_offer,
    .destroy = primary_source_destroy,
};

/* ----------------------------------------------------------------- device */

/* Create an offer for `dev` from `source` and advertise the selection.  A NULL
 * `source` clears the selection. */
static void primary_device_send_selection(struct td_wl_primary_device *dev,
                                          struct td_wl_primary_source *source) {
  struct wl_resource *offer_res = NULL;
  if (source != NULL && source->resource != NULL) {
    struct wl_client *client = wl_resource_get_client(dev->resource);
    int version = wl_resource_get_version(dev->resource);
    if (version > 1) {
      version = 1;
    }
    struct td_wl_primary_offer *off = calloc(1, sizeof(*off));
    if (off == NULL) {
      wl_client_post_no_memory(client);
      return;
    }
    offer_res = wl_resource_create(
        client, &zwp_primary_selection_offer_v1_interface, version, 0);
    if (offer_res == NULL) {
      free(off);
      wl_client_post_no_memory(client);
      return;
    }
    off->srv = dev->srv;
    off->resource = offer_res;
    off->source = source;
    off->device = dev;
    wl_list_init(&off->link);
    wl_list_insert(dev->srv->primary_offers.prev, &off->link);
    wl_resource_set_implementation(offer_res, &offer_impl, off,
                                   primary_offer_resource_destroy);
    dev->srv->primary_offers_created++;

    zwp_primary_selection_device_v1_send_data_offer(dev->resource, offer_res);
    for (int i = 0; i < source->n_mimes; i++) {
      zwp_primary_selection_offer_v1_send_offer(offer_res, source->mimes[i]);
    }
  }
  zwp_primary_selection_device_v1_send_selection(dev->resource, offer_res);
}

static void primary_device_resource_destroy(struct wl_resource *res) {
  struct td_wl_primary_device *dev = wl_resource_get_user_data(res);
  if (dev == NULL) {
    return;
  }
  dev->resource = NULL;
  struct td_wl_primary_offer *off;
  wl_list_for_each(off, &dev->srv->primary_offers, link) {
    if (off->device == dev) {
      off->device = NULL;
    }
  }
  wl_list_remove(&dev->link);
  wl_list_init(&dev->link);
  free(dev);
}

static void primary_device_set_selection(struct wl_client *client,
                                         struct wl_resource *res,
                                         struct wl_resource *source_res,
                                         uint32_t serial) {
  (void)serial;
  struct td_wl_primary_device *dev = wl_resource_get_user_data(res);
  struct td_wl_primary_source *source =
      source_res != NULL ? wl_resource_get_user_data(source_res) : NULL;
  if (source != NULL && wl_resource_get_client(source->resource) != client) {
    wl_client_post_implementation_error(client,
                                        "primary source is not from this client");
    return;
  }

  dev->srv->primary_set_selections++;
  dev->srv->primary_source = source;
  dev->srv->have_primary_selection = source != NULL && source->n_mimes > 0;
  if (source != NULL && source->n_mimes > 0) {
    snprintf(dev->srv->primary_selection_mime, TD_WL_MIME_LEN, "%s",
             source->mimes[0]);
  } else {
    dev->srv->primary_selection_mime[0] = '\0';
  }

  /* Notify every other device of the new selection. */
  struct td_wl_primary_device *other;
  wl_list_for_each(other, &dev->srv->primary_devices, link) {
    if (other != dev) {
      primary_device_send_selection(other, source);
    }
  }
}

static void primary_device_destroy(struct wl_client *client,
                                   struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zwp_primary_selection_device_v1_interface device_impl = {
    .set_selection = primary_device_set_selection,
    .destroy = primary_device_destroy,
};

/* ---------------------------------------------------------------- manager */

static void manager_create_source(struct wl_client *client,
                                  struct wl_resource *res, uint32_t id) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_primary_source *src = calloc(1, sizeof(*src));
  if (src == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *sres = wl_resource_create(
      client, &zwp_primary_selection_source_v1_interface, version, id);
  if (sres == NULL) {
    free(src);
    wl_client_post_no_memory(client);
    return;
  }
  src->srv = srv;
  src->resource = sres;
  wl_list_init(&src->link);
  wl_list_insert(srv->primary_sources.prev, &src->link);
  wl_resource_set_implementation(sres, &source_impl, src,
                                 primary_source_resource_destroy);
  srv->primary_sources_created++;
}

static void manager_get_device(struct wl_client *client,
                               struct wl_resource *res, uint32_t id,
                               struct wl_resource *seat) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_primary_device *dev = calloc(1, sizeof(*dev));
  if (dev == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *dres = wl_resource_create(
      client, &zwp_primary_selection_device_v1_interface, version, id);
  if (dres == NULL) {
    free(dev);
    wl_client_post_no_memory(client);
    return;
  }
  dev->srv = srv;
  dev->resource = dres;
  dev->seat = seat; /* borrowed */
  wl_list_init(&dev->link);
  wl_list_insert(srv->primary_devices.prev, &dev->link);
  wl_resource_set_implementation(dres, &device_impl, dev,
                                 primary_device_resource_destroy);
  srv->primary_devices_created++;
}

static void manager_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct zwp_primary_selection_device_manager_v1_interface
    manager_impl = {
        .create_source = manager_create_source,
        .get_device = manager_get_device,
        .destroy = manager_destroy,
};

static void bind_primary_selection(struct wl_client *client, void *data,
                                   uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res =
      wl_resource_create(client, &zwp_primary_selection_device_manager_v1_interface,
                         (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_primary_selection(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->primary_selection_installed) {
    return TD_ERR_BUSY;
  }
  srv->primary_selection_global = wl_global_create(
      srv->display, &zwp_primary_selection_device_manager_v1_interface, 1, srv,
      bind_primary_selection);
  if (srv->primary_selection_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->primary_selection_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_primary_source_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_primary_source *src;
  wl_list_for_each(src, (struct wl_list *)&srv->primary_sources, link) {
    (void)src;
    n++;
  }
  return n;
}

uint64_t td_wl_server_primary_device_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_primary_device *dev;
  wl_list_for_each(dev, (struct wl_list *)&srv->primary_devices, link) {
    (void)dev;
    n++;
  }
  return n;
}

uint64_t td_wl_server_primary_offer_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_primary_offer *off;
  wl_list_for_each(off, (struct wl_list *)&srv->primary_offers, link) {
    (void)off;
    n++;
  }
  return n;
}

uint64_t td_wl_server_primary_receive_count(const td_wl_server *srv) {
  return srv != NULL ? srv->primary_receives : 0;
}

uint64_t td_wl_server_primary_set_selection_count(const td_wl_server *srv) {
  return srv != NULL ? srv->primary_set_selections : 0;
}

int td_wl_server_primary_selection(const td_wl_server *srv,
                                   td_wl_selection_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_primary_selection) {
    return TD_ERR_NOTFOUND;
  }
  out->has_selection = 1;
  snprintf(out->mime, sizeof(out->mime), "%s", srv->primary_selection_mime);
  return TD_OK;
}