/* td-wl-data-device.c — core wl_data_device_manager (clipboard / selection).
 *
 * Implements the clipboard/selection half of libwayland's core data-device
 * protocol: a client creates a wl_data_source advertising mime types and sets
 * it as the seat selection; the server then creates a wl_data_offer on every
 * *other* data device for the same seat and sends wl_data_device.selection.
 * When a destination calls wl_data_offer.receive(mime, fd), the server forwards
 * wl_data_source.send(mime, fd) to the source client, which streams the data
 * into the pipe — the real clipboard transfer path (fds over the socket, no
 * server-side buffering).
 *
 * The drag-and-drop path runs a real session: start_drag makes the server the
 * drag owner, the data device under the pointer receives enter/motion/drop with
 * a wl_data_offer, and the source receives drop_performed/finished/cancelled.
 * Interfaces come from libwayland's core protocol
 * (wayland-server-protocol.h); no extra XML is needed.
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"

static void dnd_enter(struct td_wl_server *srv, struct td_wl_window *win);
static void dnd_end(struct td_wl_server *srv, int finished);
static void dnd_cancel(struct td_wl_server *srv);

/* ------------------------------------------------------------------ offer */

static void data_offer_resource_destroy(struct wl_resource *res) {
  struct td_wl_data_offer *off = wl_resource_get_user_data(res);
  if (off == NULL) {
    return;
  }
  td_wl_dnd_offer_destroyed(off->srv, off);
  off->resource = NULL;
  wl_list_remove(&off->link);
  wl_list_init(&off->link);
  free(off);
}

static void data_offer_accept(struct wl_client *client, struct wl_resource *res,
                              uint32_t serial, const char *mime_type) {
  (void)client;
  (void)serial;
  struct td_wl_data_offer *off = wl_resource_get_user_data(res);
  off->has_accepted = mime_type != NULL;
  if (mime_type != NULL) {
    snprintf(off->accepted, sizeof(off->accepted), "%s", mime_type);
    if (off->is_drag) {
      /* Tell the source which mime the target will take. */
      if (off->source != NULL && off->source->resource != NULL) {
        wl_data_source_send_target(off->source->resource, mime_type);
      }
      snprintf(off->srv->drag.accepted, sizeof(off->srv->drag.accepted), "%s",
               mime_type);
    }
  } else {
    off->accepted[0] = '\0';
  }
}

static void data_offer_receive(struct wl_client *client,
                               struct wl_resource *res, const char *mime_type,
                               int32_t fd) {
  (void)client;
  struct td_wl_data_offer *off = wl_resource_get_user_data(res);
  struct td_wl_server *srv = off->srv;
  int handed_off = 0;
  if (off->source != NULL && off->source->resource != NULL &&
      mime_type != NULL) {
    int p[2];
    if (srv->clipboard != NULL && pipe(p) == 0) {
      /* Tee: give the source the pipe write end, then either hand the read end
       * to a loop fd-watch (non-blocking) or drain it synchronously. */
      wl_data_source_send_send(off->source->resource, mime_type, p[1]);
      close(p[1]);
      if (srv->loop != NULL &&
          td_wl_capture_begin(srv, p[0], fd, 0, mime_type) == TD_OK) {
        handed_off = 1; /* the capture now owns p[0] and fd */
      } else {
        /* Flush the forwarded send event so the source can write, then capture
         * + forward in one pass. */
        wl_display_flush_clients(srv->display);
        (void)td_clipboard_capture_to(srv->clipboard, 0, mime_type, p[0], fd);
        close(p[0]);
      }
    } else {
      /* Forward the request to the source; libwayland copies the fd onto the
       * source client's socket, so we close our copy afterwards. */
      wl_data_source_send_send(off->source->resource, mime_type, fd);
    }
  }
  if (!handed_off) {
    close(fd);
  }
  srv->data_receives++;
}

static void data_offer_destroy(struct wl_client *client,
                               struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void data_offer_finish(struct wl_client *client,
                              struct wl_resource *res) {
  (void)client;
  struct td_wl_data_offer *off = wl_resource_get_user_data(res);
  if (off == NULL) {
    return;
  }
  if (off->is_drag && off->srv->drag.offer == off) {
    /* The target is done with the drop: finish the session. */
    dnd_end(off->srv, 1);
  }
}

static void data_offer_set_actions(struct wl_client *client,
                                   struct wl_resource *res, uint32_t dnd_actions,
                                   uint32_t preferred_action) {
  (void)client;
  struct td_wl_data_offer *off = wl_resource_get_user_data(res);
  if (off == NULL || !off->is_drag) {
    return;
  }
  struct td_wl_drag *d = &off->srv->drag;
  uint32_t source_actions =
      off->source != NULL ? off->source->actions
                          : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
  uint32_t common = dnd_actions & source_actions;
  uint32_t action = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
  if (preferred_action != WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE &&
      (common & preferred_action) != 0) {
    action = preferred_action;
  } else if ((common & WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) != 0) {
    action = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
  } else if ((common & WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE) != 0) {
    action = WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
  } else if ((common & WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK) != 0) {
    action = WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK;
  }
  if (action == d->action) {
    return;
  }
  d->action = action;
  off->srv->dnd_actions++;
  if (wl_resource_get_version(res) >= 3) {
    wl_data_offer_send_action(res, action);
  }
  if (off->source != NULL && off->source->resource != NULL &&
      wl_resource_get_version(off->source->resource) >= 3) {
    wl_data_source_send_action(off->source->resource, action);
  }
}

static const struct wl_data_offer_interface data_offer_impl = {
    .accept = data_offer_accept,
    .receive = data_offer_receive,
    .destroy = data_offer_destroy,
    .finish = data_offer_finish,
    .set_actions = data_offer_set_actions,
};

/* ----------------------------------------------------------------- source */

static void data_source_resource_destroy(struct wl_resource *res) {
  struct td_wl_data_source *src = wl_resource_get_user_data(res);
  if (src == NULL) {
    return;
  }
  src->resource = NULL;
  if (src->srv->drag.active && src->srv->drag.source == src) {
    dnd_cancel(src->srv);
  }
  /* Offers that referenced this source become inert. */
  struct td_wl_data_offer *off;
  wl_list_for_each(off, &src->srv->data_offers, link) {
    if (off->source == src) {
      off->source = NULL;
    }
  }
  if (src->srv->selection_source == src) {
    src->srv->selection_source = NULL;
    src->srv->have_selection = 0;
  }
  wl_list_remove(&src->link);
  wl_list_init(&src->link);
  free(src);
}

static void data_source_offer(struct wl_client *client, struct wl_resource *res,
                              const char *mime_type) {
  (void)client;
  struct td_wl_data_source *src = wl_resource_get_user_data(res);
  if (mime_type == NULL || src->n_mimes >= TD_WL_MAX_MIME) {
    return;
  }
  snprintf(src->mimes[src->n_mimes], TD_WL_MIME_LEN, "%s", mime_type);
  src->n_mimes++;
}

static void data_source_destroy(struct wl_client *client,
                                struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void data_source_set_actions(struct wl_client *client,
                                    struct wl_resource *res,
                                    uint32_t dnd_actions) {
  (void)client;
  struct td_wl_data_source *src = wl_resource_get_user_data(res);
  /* The mask may only use the four known action bits. */
  const uint32_t known = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE |
                         WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
                         WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE |
                         WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK;
  if ((dnd_actions & ~known) != 0) {
    wl_resource_post_error(res, WL_DATA_SOURCE_ERROR_INVALID_ACTION_MASK,
                           "invalid action mask 0x%x", dnd_actions);
    return;
  }
  src->actions = dnd_actions;
}

static const struct wl_data_source_interface data_source_impl = {
    .offer = data_source_offer,
    .destroy = data_source_destroy,
    .set_actions = data_source_set_actions,
};

/* ----------------------------------------------------------------- device */

/* Create a wl_data_offer for `dev` from `source`, advertise its mime types and
 * return the offer.  `is_drag` marks a drag-and-drop offer.  The resource is
 * owned by the client; the server keeps `off` in srv->data_offers until it is
 * destroyed.  Returns NULL on allocation failure (client already notified). */
static struct td_wl_data_offer *data_offer_create(struct td_wl_data_device *dev,
                                                  struct td_wl_data_source *source,
                                                  int is_drag) {
  struct td_wl_server *srv = dev->srv;
  if (source == NULL || source->resource == NULL) {
    return NULL;
  }
  struct wl_client *client = wl_resource_get_client(dev->resource);
  int version = wl_resource_get_version(dev->resource);
  if (version > 3) {
    version = 3;
  }
  struct td_wl_data_offer *off = calloc(1, sizeof(*off));
  if (off == NULL) {
    wl_client_post_no_memory(client);
    return NULL;
  }
  struct wl_resource *offer_res =
      wl_resource_create(client, &wl_data_offer_interface, version, 0);
  if (offer_res == NULL) {
    free(off);
    wl_client_post_no_memory(client);
    return NULL;
  }
  off->srv = srv;
  off->resource = offer_res;
  off->source = source;
  off->device = dev;
  off->is_drag = is_drag;
  wl_list_insert(srv->data_offers.prev, &off->link);
  wl_resource_set_implementation(offer_res, &data_offer_impl, off,
                                 data_offer_resource_destroy);
  srv->data_offers_created++;

  wl_data_device_send_data_offer(dev->resource, offer_res);
  for (int i = 0; i < source->n_mimes; i++) {
    wl_data_offer_send_offer(offer_res, source->mimes[i]);
  }
  if (is_drag && version >= 3) {
    wl_data_offer_send_source_actions(offer_res, source->actions);
  }
  return off;
}

/* Create a wl_data_offer for `dev` from `source` and advertise the selection.
 * `source` may be NULL to clear the selection. */
static void data_device_send_selection(struct td_wl_data_device *dev,
                                       struct td_wl_data_source *source) {
  struct wl_resource *offer_res = NULL;
  if (source != NULL && source->resource != NULL) {
    struct td_wl_data_offer *off = data_offer_create(dev, source, 0);
    if (off != NULL) {
      offer_res = off->resource;
    }
  }
  wl_data_device_send_selection(dev->resource, offer_res);
}

static void data_device_resource_destroy(struct wl_resource *res) {
  struct td_wl_data_device *dev = wl_resource_get_user_data(res);
  if (dev == NULL) {
    return;
  }
  dev->resource = NULL;
  struct td_wl_data_offer *off;
  wl_list_for_each(off, &dev->srv->data_offers, link) {
    if (off->device == dev) {
      off->device = NULL;
    }
  }
  wl_list_remove(&dev->link);
  wl_list_init(&dev->link);
  free(dev);
}

/* ------------------------------------------------------- drag and drop */

/* The data device of the client that owns `win`, or NULL. */
static struct td_wl_data_device *dnd_device_for_window(
    struct td_wl_server *srv, const struct td_wl_window *win) {
  if (win == NULL || win->surface == NULL || win->surface->resource == NULL) {
    return NULL;
  }
  struct wl_client *c = wl_resource_get_client(win->surface->resource);
  struct td_wl_data_device *dev;
  wl_list_for_each(dev, &srv->data_devices, link) {
    if (dev->resource != NULL && wl_resource_get_client(dev->resource) == c) {
      return dev;
    }
  }
  return NULL;
}

/* Tell the current target the pointer left.  The wl_data_offer is not
 * destroyed here: the target owns that resource and may still use/destroy it,
 * and destroying a server-created object mid-session would recycle its id while
 * the client's proxy still holds it.  Clearing the session reference makes the
 * offer inert. */
static void dnd_leave_target(struct td_wl_server *srv) {
  struct td_wl_drag *d = &srv->drag;
  if (d->target_device != NULL && d->target_device->resource != NULL) {
    wl_data_device_send_leave(d->target_device->resource);
    srv->dnd_leaves++;
  }
  d->offer = NULL;
  d->target = NULL;
  d->target_device = NULL;
  d->accepted[0] = '\0';
}

/* Begin the session on `win`: create an offer on its data device and send
 * wl_data_device.enter.  No-op when `win` is already the target. */
static void dnd_enter(struct td_wl_server *srv, struct td_wl_window *win) {
  struct td_wl_drag *d = &srv->drag;
  if (!d->active || win == d->target || d->dropping) {
    return;
  }
  dnd_leave_target(srv);
  if (win == NULL || d->source == NULL) {
    return;
  }
  struct td_wl_data_device *dev = dnd_device_for_window(srv, win);
  if (dev == NULL) {
    return; /* the window's client never bound a data device */
  }
  struct td_wl_data_offer *off = data_offer_create(dev, d->source, 1);
  if (off == NULL) {
    return;
  }
  d->target = win;
  d->target_device = dev;
  d->offer = off;
  wl_fixed_t sx = wl_fixed_from_double(d->x - win->x);
  wl_fixed_t sy = wl_fixed_from_double(d->y - win->y);
  uint32_t serial = wl_display_next_serial(srv->display);
  wl_data_device_send_enter(dev->resource, serial, win->surface->resource, sx,
                            sy, off->resource);
  srv->dnd_enters++;
}

/* Reset the session.  `finished` sends the v3 dnd_finished + action to the
 * source; without it the session is over without a successful drop. */
static void dnd_end(struct td_wl_server *srv, int finished) {
  struct td_wl_drag *d = &srv->drag;
  if (!d->active) {
    return;
  }
  struct wl_resource *src =
      d->source != NULL && d->source->resource != NULL ? d->source->resource
                                                       : NULL;
  uint32_t action = d->action;
  dnd_leave_target(srv);
  if (finished) {
    if (src != NULL && wl_resource_get_version(src) >= 3) {
      wl_data_source_send_action(src, action);
      wl_data_source_send_dnd_finished(src);
    }
    srv->dnd_finished++;
  }
  memset(d, 0, sizeof(*d));
  d->srv = srv;
}

static void dnd_cancel(struct td_wl_server *srv) {
  struct td_wl_drag *d = &srv->drag;
  if (!d->active) {
    return;
  }
  struct wl_resource *src =
      d->source != NULL && d->source->resource != NULL ? d->source->resource
                                                       : NULL;
  dnd_leave_target(srv);
  if (src != NULL && wl_resource_get_version(src) >= 3) {
    wl_data_source_send_cancelled(src);
  }
  srv->dnd_cancels++;
  memset(d, 0, sizeof(*d));
  d->srv = srv;
}

void td_wl_dnd_motion(struct td_wl_server *srv, uint32_t time, double x,
                      double y) {
  if (srv == NULL || !srv->drag.active) {
    return;
  }
  struct td_wl_drag *d = &srv->drag;
  if (d->dropping) {
    return;
  }
  d->x = x;
  d->y = y;
  dnd_enter(srv, td_wl_window_at_point(srv, x, y));
  if (d->target != NULL && d->target_device != NULL &&
      d->target_device->resource != NULL) {
    wl_fixed_t sx = wl_fixed_from_double(x - d->target->x);
    wl_fixed_t sy = wl_fixed_from_double(y - d->target->y);
    wl_data_device_send_motion(d->target_device->resource, time, sx, sy);
    srv->dnd_motions++;
  }
}

int td_wl_dnd_button(struct td_wl_server *srv, uint32_t time, uint32_t button,
                     uint32_t state) {
  (void)time;
  (void)button;
  if (srv == NULL || !srv->drag.active) {
    return 0;
  }
  struct td_wl_drag *d = &srv->drag;
  if (state != WL_POINTER_BUTTON_STATE_RELEASED) {
    return 1; /* a press during a drag belongs to the drag, not the window */
  }
  if (d->offer != NULL && d->target_device != NULL &&
      d->target_device->resource != NULL) {
    wl_data_device_send_drop(d->target_device->resource);
    srv->dnd_drops++;
    d->dropping = 1;
    if (d->source != NULL && d->source->resource != NULL &&
        wl_resource_get_version(d->source->resource) >= 3) {
      wl_data_source_send_dnd_drop_performed(d->source->resource);
    }
  } else {
    dnd_cancel(srv);
  }
  return 1;
}

void td_wl_dnd_offer_destroyed(struct td_wl_server *srv,
                               struct td_wl_data_offer *off) {
  if (srv == NULL || off == NULL || srv->drag.offer != off) {
    return;
  }
  struct td_wl_drag *d = &srv->drag;
  /* The offer's client is going away (wl_client_destroy), so never post an
   * event back to it or to its device.  If the source is that same client the
   * whole session belongs to the dying client: just drop the state. */
  struct wl_client *oc =
      off->resource != NULL ? wl_resource_get_client(off->resource) : NULL;
  int same_source = oc != NULL && d->source != NULL &&
                    d->source->resource != NULL &&
                    wl_resource_get_client(d->source->resource) == oc;
  d->offer = NULL;
  d->target = NULL;
  d->target_device = NULL;
  if (!d->active) {
    return;
  }
  if (same_source) {
    memset(d, 0, sizeof(*d));
    d->srv = srv;
    return;
  }
  if (d->dropping) {
    dnd_end(srv, 1); /* drop already performed; target is done */
  } else {
    dnd_cancel(srv); /* target destroyed the offer mid-drag */
  }
}

void td_wl_dnd_strip_surface(struct td_wl_server *srv, struct wl_resource *res) {
  if (srv == NULL || res == NULL || !srv->drag.active) {
    return;
  }
  if (srv->drag.origin == res || srv->drag.icon == res) {
    dnd_cancel(srv);
  }
}

static void data_device_start_drag(struct wl_client *client,
                                   struct wl_resource *res,
                                   struct wl_resource *source_res,
                                   struct wl_resource *origin,
                                   struct wl_resource *icon, uint32_t serial) {
  (void)serial;
  struct td_wl_data_device *dev = wl_resource_get_user_data(res);
  struct td_wl_server *srv = dev->srv;
  struct td_wl_data_source *source =
      source_res != NULL ? wl_resource_get_user_data(source_res) : NULL;
  if (source == NULL || source->resource == NULL) {
    return; /* nothing to drag */
  }
  if (wl_resource_get_client(source->resource) != client) {
    wl_resource_post_error(res, WL_DATA_DEVICE_ERROR_USED_SOURCE,
                           "source is not from this client");
    return;
  }
  if (origin == NULL) {
    return;
  }
  if (srv->drag.active) {
    dnd_cancel(srv); /* a second start_drag supersedes the first */
  }
  struct td_wl_drag *d = &srv->drag;
  memset(d, 0, sizeof(*d));
  d->srv = srv;
  d->source = source;
  d->origin = origin;
  d->icon = icon;
  d->active = 1;
  d->x = wl_fixed_to_double(srv->last_ptr_x);
  d->y = wl_fixed_to_double(srv->last_ptr_y);
  srv->data_start_drags++;
  dnd_enter(srv, td_wl_window_at_point(srv, d->x, d->y));
}

static void data_device_set_selection(struct wl_client *client,
                                      struct wl_resource *res,
                                      struct wl_resource *source_res,
                                      uint32_t serial) {
  (void)serial;
  struct td_wl_data_device *dev = wl_resource_get_user_data(res);
  struct td_wl_data_source *source =
      source_res != NULL ? wl_resource_get_user_data(source_res) : NULL;
  if (source != NULL &&
      wl_resource_get_client(source->resource) != client) {
    wl_resource_post_error(res, WL_DATA_DEVICE_ERROR_USED_SOURCE,
                           "source is not from this client");
    return;
  }

  dev->srv->data_set_selections++;
  dev->srv->selection_source = source;
  dev->srv->have_selection = source != NULL && source->n_mimes > 0;
  if (source != NULL && source->n_mimes > 0) {
    snprintf(dev->srv->selection_mime, TD_WL_MIME_LEN, "%s", source->mimes[0]);
  } else {
    dev->srv->selection_mime[0] = '\0';
  }

  /* Notify every other data device of the new selection. */
  struct td_wl_data_device *other;
  wl_list_for_each(other, &dev->srv->data_devices, link) {
    if (other != dev) {
      data_device_send_selection(other, source);
    }
  }
}

static void data_device_release(struct wl_client *client,
                                struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_data_device_interface data_device_impl = {
    .start_drag = data_device_start_drag,
    .set_selection = data_device_set_selection,
    .release = data_device_release,
};

/* ------------------------------------------------------------- manager */

static void manager_create_data_source(struct wl_client *client,
                                       struct wl_resource *res, uint32_t id) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_data_source *src = calloc(1, sizeof(*src));
  if (src == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *sres = wl_resource_create(client, &wl_data_source_interface,
                                                version, id);
  if (sres == NULL) {
    free(src);
    wl_client_post_no_memory(client);
    return;
  }
  src->srv = srv;
  src->resource = sres;
  wl_list_init(&src->link);
  wl_list_insert(srv->data_sources.prev, &src->link);
  wl_resource_set_implementation(sres, &data_source_impl, src,
                                 data_source_resource_destroy);
  srv->data_sources_created++;
}

static void manager_get_data_device(struct wl_client *client,
                                    struct wl_resource *res, uint32_t id,
                                    struct wl_resource *seat) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_data_device *dev = calloc(1, sizeof(*dev));
  if (dev == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  int version = wl_resource_get_version(res);
  struct wl_resource *dres = wl_resource_create(client, &wl_data_device_interface,
                                                version, id);
  if (dres == NULL) {
    free(dev);
    wl_client_post_no_memory(client);
    return;
  }
  dev->srv = srv;
  dev->resource = dres;
  dev->seat = seat; /* borrowed */
  wl_list_init(&dev->link);
  wl_list_insert(srv->data_devices.prev, &dev->link);
  wl_resource_set_implementation(dres, &data_device_impl, dev,
                                 data_device_resource_destroy);
  srv->data_devices_created++;
}

static void manager_release(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_data_device_manager_interface manager_impl = {
    .create_data_source = manager_create_data_source,
    .get_data_device = manager_get_data_device,
    .release = manager_release,
};

static void bind_data_device_manager(struct wl_client *client, void *data,
                                     uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 3) {
    version = 3;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wl_data_device_manager_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_data_device(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->data_device_installed) {
    return TD_ERR_BUSY;
  }
  srv->data_device_global =
      wl_global_create(srv->display, &wl_data_device_manager_interface, 3, srv,
                       bind_data_device_manager);
  if (srv->data_device_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->data_device_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_data_source_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_data_source *src;
  wl_list_for_each(src, (struct wl_list *)&srv->data_sources, link) {
    (void)src;
    n++;
  }
  return n;
}

uint64_t td_wl_server_data_device_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_data_device *dev;
  wl_list_for_each(dev, (struct wl_list *)&srv->data_devices, link) {
    (void)dev;
    n++;
  }
  return n;
}

uint64_t td_wl_server_data_offer_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_data_offer *off;
  wl_list_for_each(off, (struct wl_list *)&srv->data_offers, link) {
    (void)off;
    n++;
  }
  return n;
}

uint64_t td_wl_server_data_receive_count(const td_wl_server *srv) {
  return srv != NULL ? srv->data_receives : 0;
}

uint64_t td_wl_server_set_selection_count(const td_wl_server *srv) {
  return srv != NULL ? srv->data_set_selections : 0;
}

int td_wl_server_selection(const td_wl_server *srv, td_wl_selection_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_selection) {
    return TD_ERR_NOTFOUND;
  }
  out->has_selection = 1;
  snprintf(out->mime, sizeof(out->mime), "%s", srv->selection_mime);
  return TD_OK;
}

/* ------------------------------------------------- drag-and-drop getters */

uint64_t td_wl_server_drag_start_count(const td_wl_server *srv) {
  return srv != NULL ? srv->data_start_drags : 0;
}

uint64_t td_wl_server_drag_enter_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_enters : 0;
}

uint64_t td_wl_server_drag_motion_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_motions : 0;
}

uint64_t td_wl_server_drag_leave_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_leaves : 0;
}

uint64_t td_wl_server_drag_drop_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_drops : 0;
}

uint64_t td_wl_server_drag_finished_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_finished : 0;
}

uint64_t td_wl_server_drag_cancel_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_cancels : 0;
}

uint64_t td_wl_server_drag_action_count(const td_wl_server *srv) {
  return srv != NULL ? srv->dnd_actions : 0;
}

int td_wl_server_drag_info(const td_wl_server *srv, td_wl_drag_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->drag.active && srv->data_start_drags == 0) {
    return TD_ERR_NOTFOUND;
  }
  memset(out, 0, sizeof(*out));
  out->active = srv->drag.active;
  out->dropping = srv->drag.dropping;
  out->has_target = srv->drag.target != NULL && srv->drag.target_device != NULL;
  out->x = (int32_t)srv->drag.x;
  out->y = (int32_t)srv->drag.y;
  out->action = srv->drag.action;
  if (srv->drag.target != NULL) {
    snprintf(out->app_id, sizeof(out->app_id), "%s",
             srv->drag.target->app_id);
  }
  snprintf(out->mime, sizeof(out->mime), "%s", srv->drag.accepted);
  return TD_OK;
}
