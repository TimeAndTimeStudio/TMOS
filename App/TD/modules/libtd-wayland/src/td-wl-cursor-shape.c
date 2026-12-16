/* td-wl-cursor-shape.c — cursor-shape-v1 (wp_cursor_shape_manager_v1).
 *
 *   wp_cursor_shape_manager_v1.get_pointer(wl_pointer)
 *       -> wp_cursor_shape_device_v1
 *             set_shape(serial, shape)
 *
 * `get_pointer` builds a shape device for a wl_pointer.  `set_shape` must use a
 * valid shape value (else `invalid_shape`); we only record it, since there is
 * no rendered cursor or pointer focus yet.  The tablet-tool variant is accepted
 * but not advertised by the seat, so clients do not use it in practice.
 */
#include "td-wl-internal.h"

#include <stdlib.h>

#include "cursor-shape-v1-server-protocol.h"
#include "td-error.h"

/* wp_cursor_shape_device_v1 belongs to the manager resource's client. */
struct td_cursor_shape_device {
  struct td_wl_server *srv;
  struct wl_resource *resource;
};

static void device_resource_destroy(struct wl_resource *res) {
  struct td_cursor_shape_device *dev = wl_resource_get_user_data(res);
  free(dev);
}

static void device_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void device_set_shape(struct wl_client *client, struct wl_resource *res,
                             uint32_t serial, uint32_t shape) {
  (void)client;
  (void)serial; /* no pointer focus yet, so the serial is not checked */
  struct td_cursor_shape_device *dev = wl_resource_get_user_data(res);
  if (!WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ENUM_IS_VALID(shape)) {
    wl_resource_post_error(res, WP_CURSOR_SHAPE_DEVICE_V1_ERROR_INVALID_SHAPE,
                           "invalid cursor shape %u", shape);
    return;
  }
  dev->srv->last_cursor_shape = shape;
  td_wl_cursor_sprite_set_shape(dev->srv, shape);
  dev->srv->cursor_shape_sets++;
}

static const struct wp_cursor_shape_device_v1_interface device_impl = {
    .destroy = device_destroy,
    .set_shape = device_set_shape,
};

static struct wl_resource *make_device(struct wl_client *client,
                                       struct wl_resource *manager,
                                       struct td_wl_server *srv, uint32_t id) {
  struct wl_resource *dres = wl_resource_create(
      client, &wp_cursor_shape_device_v1_interface,
      wl_resource_get_version(manager), id);
  if (dres == NULL) {
    wl_client_post_no_memory(client);
    return NULL;
  }
  struct td_cursor_shape_device *dev = calloc(1, sizeof(*dev));
  if (dev == NULL) {
    wl_resource_destroy(dres);
    wl_client_post_no_memory(client);
    return NULL;
  }
  dev->srv = srv;
  dev->resource = dres;
  wl_resource_set_implementation(dres, &device_impl, dev,
                                 device_resource_destroy);
  srv->cursor_shape_devices++;
  return dres;
}

static void manager_destroy(struct wl_client *client,
                            struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void manager_get_pointer(struct wl_client *client,
                                struct wl_resource *res, uint32_t id,
                                struct wl_resource *pointer) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  if (pointer == NULL ||
      wl_resource_get_interface(pointer) != &wl_pointer_interface) {
    wl_client_post_implementation_error(client, "not a wl_pointer");
    return;
  }
  make_device(client, res, srv, id);
}

static void manager_get_tablet_tool_v2(struct wl_client *client,
                                       struct wl_resource *res, uint32_t id,
                                       struct wl_resource *tablet_tool) {
  (void)tablet_tool;
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  /* The seat never advertises zwp_tablet_tool_v2, so accept and build a device
   * without validating the (unvendored) interface. */
  make_device(client, res, srv, id);
}

static const struct wp_cursor_shape_manager_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .get_pointer = manager_get_pointer,
    .get_tablet_tool_v2 = manager_get_tablet_tool_v2,
};

static void bind_cursor_shape(struct wl_client *client, void *data,
                              uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res = wl_resource_create(
      client, &wp_cursor_shape_manager_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &manager_impl, srv, NULL);
}

int td_wl_server_install_cursor_shape(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->cursor_shape_installed) {
    return TD_ERR_BUSY;
  }
  srv->cursor_shape_global = wl_global_create(
      srv->display, &wp_cursor_shape_manager_v1_interface, 1, srv,
      bind_cursor_shape);
  if (srv->cursor_shape_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->cursor_shape_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_cursor_shape_device_count(const td_wl_server *srv) {
  return srv != NULL ? srv->cursor_shape_devices : 0;
}

uint64_t td_wl_server_cursor_shape_count(const td_wl_server *srv) {
  return srv != NULL ? srv->cursor_shape_sets : 0;
}

uint32_t td_wl_server_last_cursor_shape(const td_wl_server *srv) {
  return srv != NULL ? srv->last_cursor_shape : 0;
}
