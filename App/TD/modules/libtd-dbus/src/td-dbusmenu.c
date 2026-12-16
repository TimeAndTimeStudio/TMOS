/* td-dbusmenu.c — com.canonical.dbusmenu codec (phase M7).
 *
 * Builds GetLayout/Event/AboutToShow and decodes the GetLayout reply
 * (u(ia{sv}av)) into a flat pre-order list of menu nodes.  Pure codec: no
 * socket, no libdbus.
 */
#include "td-dbusmenu.h"

#include <stdio.h>
#include <string.h>

#include "td-error.h"
#include "td-msg.h"

void td_dbusmenu_entry_init(td_dbusmenu_entry *e) {
  if (e == NULL) {
    return;
  }
  memset(e, 0, sizeof(*e));
  e->enabled = -1;
  e->visible = -1;
  e->toggle_state = -1;
}

int td_dbusmenu_build_get_layout(int32_t parent_id, int32_t depth,
                                 const char *const *props, size_t nprops,
                                 void *out, size_t cap, size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_u32(&w, (uint32_t)parent_id);
  if (rc == TD_OK) {
    rc = td_dbus_w_u32(&w, (uint32_t)depth);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, 's', &mark);
  }
  if (rc == TD_OK) {
    for (size_t i = 0; i < nprops; i++) {
      rc = td_dbus_w_string(&w, props[i]);
      if (rc != TD_OK) {
        break;
      }
    }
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

int td_dbusmenu_build_event(int32_t id, const char *event_id,
                            uint32_t timestamp, void *out, size_t cap,
                            size_t *out_len) {
  if (out == NULL || out_len == NULL || event_id == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_u32(&w, (uint32_t)id);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, event_id);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "a{sv}");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, '{', &mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_close(&w, &mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_u32(&w, timestamp);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_dbusmenu_build_about_to_show(int32_t id, void *out, size_t cap,
                                    size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_u32(&w, (uint32_t)id);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

/* Skip one variant value by type signature. */
static int skip_value(td_dbus_reader *r, const char *sig) {
  if (sig[0] == 's' || sig[0] == 'o') {
    char scratch[TD_DBUSMENU_STR_MAX];
    return td_dbus_r_string(r, scratch, sizeof(scratch)) == TD_OK ? TD_OK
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
  if (sig[0] == 'n' || sig[0] == 'q') {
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
      char scratch[TD_DBUSMENU_STR_MAX];
      if (td_dbus_r_string(r, scratch, sizeof(scratch)) != TD_OK) {
        return TD_ERR_IO;
      }
    }
    return r->pos == end ? TD_OK : TD_ERR_IO;
  }
  return TD_ERR_IO; /* unsupported variant type */
}

/* Properties a{sv}: label/type/enabled/visible/toggle-*, others skipped. */
static int parse_props(td_dbus_reader *r, td_dbusmenu_entry *e) {
  size_t end = 0;
  if (td_dbus_r_array_open(r, '{', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r->pos < end) {
    if (td_dbus_r_dict_entry_begin(r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_DBUSMENU_STR_MAX];
    char sig[16];
    if (td_dbus_r_string(r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "label") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(r, e->label, sizeof(e->label)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "type") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(r, e->type, sizeof(e->type)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "enabled") == 0 && strcmp(sig, "b") == 0) {
      int v = 0;
      if (td_dbus_r_bool(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      e->enabled = v;
    } else if (strcmp(key, "visible") == 0 && strcmp(sig, "b") == 0) {
      int v = 0;
      if (td_dbus_r_bool(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      e->visible = v;
    } else if (strcmp(key, "toggle-type") == 0 && strcmp(sig, "s") == 0) {
      char t[TD_DBUSMENU_STR_MAX];
      if (td_dbus_r_string(r, t, sizeof(t)) != TD_OK) {
        return TD_ERR_IO;
      }
      if (strcmp(t, "checkmark") == 0) {
        e->toggle_type = 1;
      } else if (strcmp(t, "radio") == 0) {
        e->toggle_type = 2;
      } else {
        e->toggle_type = 0;
      }
    } else if (strcmp(key, "toggle-state") == 0 && strcmp(sig, "i") == 0) {
      uint32_t v = 0;
      if (td_dbus_r_u32(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      e->toggle_state = v != 0 ? 1 : 0;
    } else if (skip_value(r, sig) != TD_OK) {
      return TD_ERR_IO;
    }
  }
  return TD_OK;
}

/* A node struct (ia{sv}av), flattened recursively. */
static int parse_node(td_dbus_reader *r, int depth,
                      td_dbusmenu_entry *entries, size_t cap, size_t *count) {
  if (td_dbus_r_struct_begin(r) != TD_OK) {
    return TD_ERR_IO;
  }
  uint32_t id = 0;
  if (td_dbus_r_u32(r, &id) != TD_OK) {
    return TD_ERR_IO;
  }
  if (*count >= cap) {
    return TD_ERR_BUSY;
  }
  td_dbusmenu_entry *e = &entries[*count];
  td_dbusmenu_entry_init(e);
  e->id = (int32_t)id;
  e->depth = depth;
  (*count)++;

  if (parse_props(r, e) != TD_OK) {
    return TD_ERR_IO;
  }

  /* children: av, each a variant holding a node struct. */
  size_t end = 0;
  if (td_dbus_r_array_open(r, 'v', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r->pos < end) {
    char sig[16];
    if (td_dbus_r_variant_header(r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(sig, "(ia{sv}av)") != 0) {
      return TD_ERR_IO;
    }
    e->has_children = 1;
    int crc = parse_node(r, depth + 1, entries, cap, count);
    if (crc != TD_OK) {
      return crc;
    }
  }
  return TD_OK;
}

int td_dbusmenu_parse_layout(const void *body, size_t body_len,
                             td_dbusmenu_entry *entries, size_t cap,
                             size_t *count) {
  if (body == NULL || entries == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  uint32_t revision = 0;
  if (td_dbus_r_u32(&r, &revision) != TD_OK) {
    return TD_ERR_IO;
  }
  int rc = parse_node(&r, 0, entries, cap, count);
  if (rc == TD_ERR_BUSY) {
    return TD_ERR_BUSY;
  }
  return rc;
}
