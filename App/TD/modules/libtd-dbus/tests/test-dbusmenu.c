/* test-dbusmenu.c — com.canonical.dbusmenu codec (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-dbusmenu.h"
#include "td-error.h"

/* Append a property dict {label/type/enabled} to the current struct. */
static void write_props(td_dbus_writer *w, const char *label, const char *type,
                        int have_enabled, int enabled) {
  td_dbus_array_mark mark;
  CHECK_EQ_INT(td_dbus_w_array_open(w, '{', &mark), TD_OK);
  if (label != NULL) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, label), TD_OK);
  }
  if (type != NULL) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "type"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, type), TD_OK);
  }
  if (have_enabled) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "enabled"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "b"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_bool(w, enabled), TD_OK);
  }
  CHECK_EQ_INT(td_dbus_w_array_close(w, &mark), TD_OK);
}

/* Append a property dict with checkbox/radio state.  `toggle_state` < 0 omits
 * the property. */
static void write_toggle_props(td_dbus_writer *w, const char *label,
                               const char *toggle_type, int toggle_state) {
  td_dbus_array_mark mark;
  CHECK_EQ_INT(td_dbus_w_array_open(w, '{', &mark), TD_OK);
  if (label != NULL) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, label), TD_OK);
  }
  if (toggle_type != NULL) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "toggle-type"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, toggle_type), TD_OK);
  }
  if (toggle_state >= 0) {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(w, "toggle-state"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(w, "i"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(w, (uint32_t)toggle_state), TD_OK);
  }
  CHECK_EQ_INT(td_dbus_w_array_close(w, &mark), TD_OK);
}

/* Append a leaf node with toggle properties (as a variant inside `av`). */
static void write_toggle_node(td_dbus_writer *w, int32_t id, const char *label,
                              const char *toggle_type, int toggle_state) {
  td_dbus_array_mark kids;
  CHECK_EQ_INT(td_dbus_w_variant_header(w, "(ia{sv}av)"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_struct_begin(w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(w, (uint32_t)id), TD_OK);
  write_toggle_props(w, label, toggle_type, toggle_state);
  CHECK_EQ_INT(td_dbus_w_array_open(w, 'v', &kids), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(w, &kids), TD_OK);
}

/* Append a node struct (id, props, children count).  Children are appended by
 * the caller between the matching open/close helper calls. */
static void write_node_head(td_dbus_writer *w, int32_t id, const char *label,
                            const char *type, int have_enabled, int enabled,
                            td_dbus_array_mark *children) {
  CHECK_EQ_INT(td_dbus_w_struct_begin(w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(w, (uint32_t)id), TD_OK);
  write_props(w, label, type, have_enabled, enabled);
  CHECK_EQ_INT(td_dbus_w_array_open(w, 'v', children), TD_OK);
}

static void write_node_child(td_dbus_writer *w, int32_t id, const char *label) {
  CHECK_EQ_INT(td_dbus_w_variant_header(w, "(ia{sv}av)"), TD_OK);
  td_dbus_array_mark kids;
  write_node_head(w, id, label, NULL, -1, 0, &kids);
  CHECK_EQ_INT(td_dbus_w_array_close(w, &kids), TD_OK);
  /* struct end for the child. */
  /* tb_dbus has no explicit struct-end; the next 8-aligned value follows. */
}

static void write_node_tail(td_dbus_writer *w, td_dbus_array_mark *children) {
  CHECK_EQ_INT(td_dbus_w_array_close(w, children), TD_OK);
}

int main(void) {
  /* --- entry init --- */
  td_dbusmenu_entry e;
  td_dbusmenu_entry_init(&e);
  CHECK_EQ_INT((int)e.id, 0);
  CHECK(strcmp(e.label, "") == 0);
  CHECK_EQ_INT(e.enabled, -1);
  CHECK_EQ_INT(e.visible, -1);
  CHECK_EQ_INT(e.toggle_type, 0);
  CHECK_EQ_INT(e.toggle_state, -1);
  td_dbusmenu_entry_init(NULL); /* no crash */

  /* --- GetLayout(i i as) build + parse --- */
  unsigned char gl[256];
  size_t gln = 0;
  {
    const char *props[] = {"label", "enabled"};
    CHECK_EQ_INT(td_dbusmenu_build_get_layout(0, -1, props, 2, gl, sizeof(gl),
                                              &gln),
                 TD_OK);
    td_dbus_reader r;
    td_dbus_reader_init(&r, gl, gln);
    uint32_t parent = 99, depth = 99;
    CHECK_EQ_INT(td_dbus_r_u32(&r, &parent), TD_OK);
    CHECK_EQ_INT(td_dbus_r_u32(&r, &depth), TD_OK);
    CHECK_EQ_INT((int)parent, 0);
    CHECK_EQ_INT((int)depth, -1);
    size_t end = 0;
    CHECK_EQ_INT(td_dbus_r_array_open(&r, 's', &end), TD_OK);
    char k0[32], k1[32];
    CHECK_EQ_INT(td_dbus_r_string(&r, k0, sizeof(k0)), TD_OK);
    CHECK_EQ_INT(td_dbus_r_string(&r, k1, sizeof(k1)), TD_OK);
    CHECK(strcmp(k0, "label") == 0);
    CHECK(strcmp(k1, "enabled") == 0);
  }
  /* empty property list is valid */
  CHECK_EQ_INT(td_dbusmenu_build_get_layout(0, -1, NULL, 0, gl, sizeof(gl), &gln),
               TD_OK);
  CHECK_EQ_INT(td_dbusmenu_build_get_layout(0, -1, NULL, 0, NULL, 0, &gln),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_dbusmenu_build_get_layout(0, -1, NULL, 0, gl, sizeof(gl), NULL),
               TD_ERR_INVALID);

  /* --- Event(i s v u) build --- */
  {
    unsigned char ev[256];
    size_t evn = 0;
    CHECK_EQ_INT(td_dbusmenu_build_event(7, "clicked", 12345, ev, sizeof(ev),
                                         &evn),
                 TD_OK);
    td_dbus_reader r;
    td_dbus_reader_init(&r, ev, evn);
    uint32_t id = 0, ts = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&r, &id), TD_OK);
    char name[32];
    CHECK_EQ_INT(td_dbus_r_string(&r, name, sizeof(name)), TD_OK);
    char sig[16];
    CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
    CHECK(strcmp(sig, "a{sv}") == 0);
    size_t end = 0;
    CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &end), TD_OK);
    CHECK_EQ_INT((int)r.pos, (int)end); /* empty data */
    CHECK_EQ_INT(td_dbus_r_u32(&r, &ts), TD_OK);
    CHECK_EQ_INT((int)id, 7);
    CHECK(strcmp(name, "clicked") == 0);
    CHECK_EQ_INT((int)ts, 12345);
    CHECK_EQ_INT(td_dbusmenu_build_event(1, NULL, 0, ev, sizeof(ev), &evn),
                 TD_ERR_INVALID);
  }

  /* --- AboutToShow(i) build --- */
  {
    unsigned char ats[64];
    size_t n = 0;
    CHECK_EQ_INT(td_dbusmenu_build_about_to_show(3, ats, sizeof(ats), &n), TD_OK);
    td_dbus_reader r;
    td_dbus_reader_init(&r, ats, n);
    uint32_t id = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&r, &id), TD_OK);
    CHECK_EQ_INT((int)id, 3);
    CHECK_EQ_INT(td_dbusmenu_build_about_to_show(1, NULL, 0, &n),
                 TD_ERR_INVALID);
  }

  /* --- GetLayout reply u(ia{sv}av) decode --- */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark root_kids;
  CHECK_EQ_INT(td_dbus_w_u32(&w, 1), TD_OK); /* revision */
  write_node_head(&w, 0, "Root", NULL, 1, 1, &root_kids);
  write_node_child(&w, 1, "Open");
  write_node_child(&w, 2, "Quit");
  write_node_tail(&w, &root_kids);

  td_dbusmenu_entry entries[TD_DBUSMENU_MAX_ENTRIES];
  size_t count = 0;
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, w.len, entries,
                                        TD_DBUSMENU_MAX_ENTRIES, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 3);
  CHECK_EQ_INT((int)entries[0].id, 0);
  CHECK(strcmp(entries[0].label, "Root") == 0);
  CHECK_EQ_INT(entries[0].enabled, 1);
  CHECK_EQ_INT(entries[0].depth, 0);
  CHECK_EQ_INT(entries[0].has_children, 1);
  CHECK_EQ_INT((int)entries[1].id, 1);
  CHECK(strcmp(entries[1].label, "Open") == 0);
  CHECK_EQ_INT(entries[1].depth, 1);
  CHECK_EQ_INT(entries[1].has_children, 0);
  CHECK_EQ_INT((int)entries[2].id, 2);
  CHECK(strcmp(entries[2].label, "Quit") == 0);
  CHECK_EQ_INT(entries[2].depth, 1);

  /* A separator + disabled entry. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_u32(&w, 1), TD_OK);
  write_node_head(&w, 0, NULL, NULL, -1, 0, &root_kids);
  write_node_child(&w, 5, "Divider");
  write_node_tail(&w, &root_kids);
  count = 0;
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, w.len, entries,
                                        TD_DBUSMENU_MAX_ENTRIES, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 2);

  /* Checkbox + radio toggle state. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_u32(&w, 1), TD_OK);
  write_node_head(&w, 0, "Root", NULL, -1, 0, &root_kids);
  write_toggle_node(&w, 1, "Mute", "checkmark", 1);
  write_toggle_node(&w, 2, "Choice A", "radio", 0);
  write_toggle_node(&w, 3, "Plain", NULL, -1);
  write_node_tail(&w, &root_kids);
  count = 0;
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, w.len, entries,
                                        TD_DBUSMENU_MAX_ENTRIES, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 4);
  CHECK_EQ_INT(entries[0].toggle_type, 0); /* root: no toggle */
  CHECK_EQ_INT(entries[0].toggle_state, -1);
  CHECK_EQ_INT(entries[1].toggle_type, 1);
  CHECK_EQ_INT(entries[1].toggle_state, 1);
  CHECK_EQ_INT(entries[2].toggle_type, 2);
  CHECK_EQ_INT(entries[2].toggle_state, 0);
  CHECK_EQ_INT(entries[3].toggle_type, 0);
  CHECK_EQ_INT(entries[3].toggle_state, -1);

  /* Too-small cap -> TD_ERR_BUSY. */
  count = 0;
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, w.len, entries, 1, &count),
               TD_ERR_BUSY);

  /* Validation. */
  CHECK_EQ_INT(td_dbusmenu_parse_layout(NULL, 0, entries, 4, &count),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, w.len, NULL, 4, &count),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_dbusmenu_parse_layout(body, 0, entries, 4, &count), TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-dbusmenu: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-dbusmenu: ok\n");
  return 0;
}
