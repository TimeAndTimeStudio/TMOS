/* td-tray-dbus.c — org.kde.StatusNotifierItem/Watcher codec (phase M7).
 *
 * Decodes the a{sv} dictionaries a tray item publishes (Properties.GetAll /
 * Get / PropertiesChanged) into a plain item struct, builds the item methods
 * the panel calls and the watcher registration calls, and decodes the
 * RegisteredStatusNotifierItems list.  Pure codec: no socket, no libdbus.
 */
#include "td-tray-dbus.h"

#include <stdio.h>
#include <string.h>

#include "td-error.h"

static int ci_eq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    char ca = *a;
    char cb = *b;
    if (ca >= 'A' && ca <= 'Z') {
      ca = (char)(ca - 'A' + 'a');
    }
    if (cb >= 'A' && cb <= 'Z') {
      cb = (char)(cb - 'A' + 'a');
    }
    if (ca != cb) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int parse_status(const char *code) {
  if (ci_eq(code, "passive")) {
    return TD_TRAY_DBUS_PASSIVE;
  }
  if (ci_eq(code, "active")) {
    return TD_TRAY_DBUS_ACTIVE;
  }
  if (ci_eq(code, "needsattention") || ci_eq(code, "needs-attention")) {
    return TD_TRAY_DBUS_NEEDS_ATTENTION;
  }
  return -1;
}

void td_tray_dbus_item_init(td_tray_dbus_item *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->status = -1;
  out->item_is_menu = -1;
}

static int skip_value(td_dbus_reader *r, const char *sig) {
  if (sig[0] == 's' || sig[0] == 'o') {
    char scratch[TD_TRAY_DBUS_STR_MAX];
    return td_dbus_r_string(r, scratch, sizeof(scratch)) == TD_OK
               ? TD_OK
               : TD_ERR_IO;
  }
  if (sig[0] == 'b') {
    int v = 0;
    return td_dbus_r_bool(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'y') {
    uint8_t v = 0;
    return td_dbus_r_byte(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'q') {
    uint16_t v = 0;
    return td_dbus_r_u16(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'u' || sig[0] == 'i' || sig[0] == 'h') {
    uint32_t v = 0;
    return td_dbus_r_u32(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'x' || sig[0] == 't') {
    uint64_t v = 0;
    return td_dbus_r_u64(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'd') {
    double v = 0;
    return td_dbus_r_double(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'a' && sig[1] == 's' && sig[2] == '\0') {
    size_t end = 0;
    if (td_dbus_r_array_open(r, 's', &end) != TD_OK) {
      return TD_ERR_IO;
    }
    while (r->pos < end) {
      char scratch[TD_TRAY_DBUS_STR_MAX];
      if (td_dbus_r_string(r, scratch, sizeof(scratch)) != TD_OK) {
        return TD_ERR_IO;
      }
    }
    return r->pos == end ? TD_OK : TD_ERR_IO;
  }
  return TD_ERR_IO; /* unsupported variant type */
}

int td_tray_dbus_parse_item_properties(const void *body, size_t body_len,
                                       td_tray_dbus_item *out) {
  if (body == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  size_t end = 0;
  if (td_dbus_r_array_open(&r, '{', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_TRAY_DBUS_STR_MAX];
    char sig[8];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "Id") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(&r, out->id, sizeof(out->id)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Title") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(&r, out->title, sizeof(out->title)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "IconName") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(&r, out->icon, sizeof(out->icon)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Category") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(&r, out->category, sizeof(out->category)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Menu") == 0 && sig[0] == 'o') {
      if (td_dbus_r_string(&r, out->menu, sizeof(out->menu)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Status") == 0 && strcmp(sig, "s") == 0) {
      char status[TD_TRAY_DBUS_STR_MAX];
      if (td_dbus_r_string(&r, status, sizeof(status)) != TD_OK) {
        return TD_ERR_IO;
      }
      out->status = parse_status(status);
    } else if (strcmp(key, "ItemIsMenu") == 0 && strcmp(sig, "b") == 0) {
      if (td_dbus_r_bool(&r, &out->item_is_menu) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (skip_value(&r, sig) != TD_OK) {
      return TD_ERR_IO;
    }
  }
  if (r.pos != end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tray_dbus_build_item_get_all(void *out, size_t cap, size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, TD_TRAY_DBUS_ITEM_IFACE);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

static int build_xy(int32_t x, int32_t y, void *out, size_t cap,
                    size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_u32(&w, (uint32_t)x);
  if (rc == TD_OK) {
    rc = td_dbus_w_u32(&w, (uint32_t)y);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_tray_dbus_build_activate(int32_t x, int32_t y, void *out, size_t cap,
                                size_t *out_len) {
  return build_xy(x, y, out, cap, out_len);
}

int td_tray_dbus_build_secondary_activate(int32_t x, int32_t y, void *out,
                                          size_t cap, size_t *out_len) {
  return build_xy(x, y, out, cap, out_len);
}

int td_tray_dbus_build_context_menu(int32_t x, int32_t y, void *out,
                                    size_t cap, size_t *out_len) {
  return build_xy(x, y, out, cap, out_len);
}

int td_tray_dbus_build_scroll(int32_t delta, const char *orientation, void *out,
                              size_t cap, size_t *out_len) {
  if (orientation == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  if (strcmp(orientation, "horizontal") != 0 &&
      strcmp(orientation, "vertical") != 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_u32(&w, (uint32_t)delta);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, orientation);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

static int build_register(const char *service, void *out, size_t cap,
                          size_t *out_len) {
  if (service == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, service);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_tray_dbus_build_register_item(const char *service, void *out,
                                     size_t cap, size_t *out_len) {
  return build_register(service, out, cap, out_len);
}

int td_tray_dbus_build_register_host(const char *service, void *out,
                                     size_t cap, size_t *out_len) {
  return build_register(service, out, cap, out_len);
}

int td_tray_dbus_build_item_registered_signal(const char *service, void *out,
                                              size_t cap, size_t *out_len) {
  return build_register(service, out, cap, out_len);
}

int td_tray_dbus_build_item_unregistered_signal(const char *service, void *out,
                                                size_t cap, size_t *out_len) {
  return build_register(service, out, cap, out_len);
}

int td_tray_dbus_parse_name_owner_changed(const void *body, size_t body_len,
                                          char *name, size_t ncap,
                                          char *old_owner, size_t ocap,
                                          char *new_owner, size_t wcap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char n[TD_TRAY_DBUS_STR_MAX];
  char o[TD_TRAY_DBUS_STR_MAX];
  char w[TD_TRAY_DBUS_STR_MAX];
  if (td_dbus_r_string(&r, n, sizeof(n)) != TD_OK ||
      td_dbus_r_string(&r, o, sizeof(o)) != TD_OK ||
      td_dbus_r_string(&r, w, sizeof(w)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (name != NULL) {
    snprintf(name, ncap, "%s", n);
  }
  if (old_owner != NULL) {
    snprintf(old_owner, ocap, "%s", o);
  }
  if (new_owner != NULL) {
    snprintf(new_owner, wcap, "%s", w);
  }
  return TD_OK;
}

int td_tray_dbus_parse_properties_get(const void *body, size_t body_len,
                                      char *interface, size_t icap,
                                      char *property, size_t pcap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char iface[TD_TRAY_DBUS_STR_MAX];
  char prop[TD_TRAY_DBUS_STR_MAX];
  if (td_dbus_r_string(&r, iface, sizeof(iface)) != TD_OK ||
      td_dbus_r_string(&r, prop, sizeof(prop)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (interface != NULL) {
    snprintf(interface, icap, "%s", iface);
  }
  if (property != NULL) {
    snprintf(property, pcap, "%s", prop);
  }
  return TD_OK;
}

int td_tray_dbus_build_registered_items_variant(const char *const *items,
                                                size_t n, void *out,
                                                size_t cap, size_t *out_len) {
  if (out == NULL || out_len == NULL || (n > 0 && items == NULL)) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_variant_header(&w, "as");
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, 's', &mark);
  }
  for (size_t i = 0; rc == TD_OK && i < n; i++) {
    rc = td_dbus_w_string(&w, items[i]);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_close(&w, &mark);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_tray_dbus_build_host_registered_variant(int registered, void *out,
                                               size_t cap, size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_variant_header(&w, "b");
  if (rc == TD_OK) {
    rc = td_dbus_w_bool(&w, registered != 0);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_tray_dbus_parse_registered_items(const void *body, size_t body_len,
                                        char items[][TD_TRAY_DBUS_STR_MAX],
                                        size_t cap, size_t *count) {
  if (body == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  size_t end = 0;
  if (td_dbus_r_array_open(&r, 's', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < end) {
    char tmp[TD_TRAY_DBUS_STR_MAX];
    if (td_dbus_r_string(&r, tmp, sizeof(tmp)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (items != NULL && *count < cap) {
      snprintf(items[*count], TD_TRAY_DBUS_STR_MAX, "%s", tmp);
    }
    (*count)++;
  }
  if (r.pos != end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}
