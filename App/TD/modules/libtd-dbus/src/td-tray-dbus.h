/* td-tray-dbus.h — org.kde.StatusNotifierItem/Watcher codec (phase M7).
 *
 * The panel learns a tray item's properties from
 * org.freedesktop.DBus.Properties (GetAll / Get on
 * org.kde.StatusNotifierItem) and from PropertiesChanged, and it drives the
 * item with the Activate/SecondaryActivate/ContextMenu/Scroll methods.  The
 * watcher side has RegisterStatusNotifierItem/Host calls and a
 * RegisteredStatusNotifierItems (as) property.  This file decodes/builds those
 * bodies with the shared marshaller; it is pure (no bus I/O) and keeps no
 * libtd-widget types.
 */
#ifndef TD_TRAY_DBUS_H
#define TD_TRAY_DBUS_H

#include <stddef.h>
#include <stdint.h>

#include "td-msg.h"

#define TD_TRAY_DBUS_WATCHER_SERVICE "org.kde.StatusNotifierWatcher"
#define TD_TRAY_DBUS_WATCHER_PATH "/StatusNotifierWatcher"
#define TD_TRAY_DBUS_WATCHER_IFACE "org.kde.StatusNotifierWatcher"
#define TD_TRAY_DBUS_ITEM_IFACE "org.kde.StatusNotifierItem"
#define TD_TRAY_DBUS_PROPS_IFACE "org.freedesktop.DBus.Properties"

#define TD_TRAY_DBUS_STR_MAX 256

/* Item status values (the same numbering as td_tray_status). */
typedef enum {
  TD_TRAY_DBUS_PASSIVE = 0,
  TD_TRAY_DBUS_ACTIVE = 1,
  TD_TRAY_DBUS_NEEDS_ATTENTION = 2,
} td_tray_dbus_status;

typedef struct {
  char id[TD_TRAY_DBUS_STR_MAX];
  char title[TD_TRAY_DBUS_STR_MAX];
  char icon[TD_TRAY_DBUS_STR_MAX];
  char category[TD_TRAY_DBUS_STR_MAX];
  char menu[TD_TRAY_DBUS_STR_MAX]; /* object path; "" when absent */
  int status;                      /* -1 unknown, else td_tray_dbus_status */
  int item_is_menu;                /* -1 unknown, else 0/1 */
} td_tray_dbus_item;

/* Reset every field to "unknown" / empty.  `out` may be NULL. */
void td_tray_dbus_item_init(td_tray_dbus_item *out);

/* Decode an a{sv} of item properties (the GetAll return body or the
 * PropertiesChanged `changed` dictionary).  Keys understood: Id, Title,
 * IconName, Status, Category, Menu, ItemIsMenu.  Unknown keys are skipped by
 * type and absent fields keep their previous value (partial merge).
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO (malformed or unsupported variant). */
int td_tray_dbus_parse_item_properties(const void *body, size_t body_len,
                                       td_tray_dbus_item *out);

/* Properties.GetAll("org.kde.StatusNotifierItem"): body is a bare s. */
int td_tray_dbus_build_item_get_all(void *out, size_t cap, size_t *out_len);

/* Item methods.  Activate/SecondaryActivate/ContextMenu take (ii); Scroll takes
 * (i s) with an orientation of "horizontal" or "vertical". */
int td_tray_dbus_build_activate(int32_t x, int32_t y, void *out, size_t cap,
                                size_t *out_len);
int td_tray_dbus_build_secondary_activate(int32_t x, int32_t y, void *out,
                                          size_t cap, size_t *out_len);
int td_tray_dbus_build_context_menu(int32_t x, int32_t y, void *out,
                                    size_t cap, size_t *out_len);
int td_tray_dbus_build_scroll(int32_t delta, const char *orientation, void *out,
                              size_t cap, size_t *out_len);

/* Watcher calls: RegisterStatusNotifierItem(s service) and
 * RegisterStatusNotifierHost(s service). */
int td_tray_dbus_build_register_item(const char *service, void *out,
                                     size_t cap, size_t *out_len);
int td_tray_dbus_build_register_host(const char *service, void *out,
                                     size_t cap, size_t *out_len);

/* StatusNotifierItemRegistered(s) signal body (the watcher emits it when an
 * item registers). */
int td_tray_dbus_build_item_registered_signal(const char *service, void *out,
                                              size_t cap, size_t *out_len);

/* StatusNotifierItemUnregistered(s) signal body. */
int td_tray_dbus_build_item_unregistered_signal(const char *service, void *out,
                                                size_t cap, size_t *out_len);

/* org.freedesktop.DBus.NameOwnerChanged(sss): name, old owner, new owner.
 * Each output may be NULL.  An empty new owner means the name lost its
 * owner. */
int td_tray_dbus_parse_name_owner_changed(const void *body, size_t body_len,
                                          char *name, size_t ncap,
                                          char *old_owner, size_t ocap,
                                          char *new_owner, size_t wcap);

#define TD_TRAY_DBUS_MAX_ITEMS 32

/* Properties.Get(ss) request body: interface + property name.  Each output may
 * be NULL.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_tray_dbus_parse_properties_get(const void *body, size_t body_len,
                                      char *interface, size_t icap,
                                      char *property, size_t pcap);

/* Watcher property responses: a `v` holding `as` (RegisteredStatusNotifier
 * Items) or `b` (IsStatusNotifierHostRegistered). */
int td_tray_dbus_build_registered_items_variant(const char *const *items,
                                                size_t n, void *out,
                                                size_t cap, size_t *out_len);
int td_tray_dbus_build_host_registered_variant(int registered, void *out,
                                               size_t cap, size_t *out_len);

/* RegisteredStatusNotifierItems: an `as` of item bus names / object paths.
 * Fills up to `cap` slots and writes the number stored. */
int td_tray_dbus_parse_registered_items(const void *body, size_t body_len,
                                        char items[][TD_TRAY_DBUS_STR_MAX],
                                        size_t cap, size_t *count);

#endif /* TD_TRAY_DBUS_H */
