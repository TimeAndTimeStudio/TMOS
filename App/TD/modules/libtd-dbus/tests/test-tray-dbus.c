/* test-tray-dbus.c — org.kde.StatusNotifierItem/Watcher codec (phase M7,
 * pure fixture). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-tray-dbus.h"

static void dict_str(td_dbus_writer *w, const char *key, const char *sig,
                     const char *value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, sig);
  td_dbus_w_string(w, value);
}

static void dict_bool(td_dbus_writer *w, const char *key, int value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "b");
  td_dbus_w_bool(w, value);
}

static void dict_u32(td_dbus_writer *w, const char *key, uint32_t value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "u");
  td_dbus_w_u32(w, value);
}

static void dict_str_array(td_dbus_writer *w, const char *key, const char *a,
                           const char *b) {
  td_dbus_array_mark mark;
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "as");
  td_dbus_w_array_open(w, 's', &mark);
  td_dbus_w_string(w, a);
  td_dbus_w_string(w, b);
  td_dbus_w_array_close(w, &mark);
}

int main(void) {
  /* --- defaults --- */
  td_tray_dbus_item item;
  td_tray_dbus_item_init(&item);
  CHECK_EQ_INT(item.status, -1);
  CHECK_EQ_INT(item.item_is_menu, -1);
  CHECK(item.id[0] == '\0');
  td_tray_dbus_item_init(NULL); /* tolerated */

  /* --- full item dictionary --- */
  unsigned char body[2048];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  dict_str(&w, "Id", "s", "nm-applet");
  dict_str(&w, "Title", "s", "Network");
  dict_str(&w, "IconName", "s", "network-wireless");
  dict_str(&w, "Category", "s", "Communications");
  dict_str(&w, "Menu", "o", "/MenuBar");
  dict_str(&w, "Status", "s", "NeedsAttention");
  dict_bool(&w, "ItemIsMenu", 1);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, &item), TD_OK);
  CHECK(strcmp(item.id, "nm-applet") == 0);
  CHECK(strcmp(item.title, "Network") == 0);
  CHECK(strcmp(item.icon, "network-wireless") == 0);
  CHECK(strcmp(item.category, "Communications") == 0);
  CHECK(strcmp(item.menu, "/MenuBar") == 0);
  CHECK_EQ_INT(item.status, TD_TRAY_DBUS_NEEDS_ATTENTION);
  CHECK_EQ_INT(item.item_is_menu, 1);

  /* --- status mapping --- */
  static const struct {
    const char *name;
    int want;
  } cases[] = {
      {"Passive", TD_TRAY_DBUS_PASSIVE},
      {"Active", TD_TRAY_DBUS_ACTIVE},
      {"needs-attention", TD_TRAY_DBUS_NEEDS_ATTENTION},
      {"needsattention", TD_TRAY_DBUS_NEEDS_ATTENTION},
      {"bogus", -1},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    td_dbus_writer_init(&w, body, sizeof(body));
    CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
    dict_str(&w, "Status", "s", cases[i].name);
    CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
    td_tray_dbus_item tmp;
    td_tray_dbus_item_init(&tmp);
    CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, &tmp), TD_OK);
    CHECK_EQ_INT(tmp.status, cases[i].want);
  }

  /* --- partial dictionaries merge --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  dict_str(&w, "Title", "s", "Second title");
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, &item), TD_OK);
  CHECK(strcmp(item.title, "Second title") == 0);
  CHECK(strcmp(item.id, "nm-applet") == 0); /* kept from the previous parse */

  /* --- unknown keys are skipped by type --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  dict_u32(&w, "ToolTipCount", 3);
  dict_str_array(&w, "SomethingElse", "a", "b");
  dict_str(&w, "IconName", "s", "icon-2");
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, &item), TD_OK);
  CHECK(strcmp(item.icon, "icon-2") == 0);

  /* --- error cases --- */
  {
    td_tray_dbus_item tmp;
    td_tray_dbus_item_init(&tmp);
    /* Unsupported variant type under an unknown key. */
    td_dbus_writer_init(&w, body, sizeof(body));
    CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
    td_dbus_w_dict_entry_begin(&w);
    td_dbus_w_string(&w, "Nested");
    td_dbus_w_variant_header(&w, "a{sv}");
    td_dbus_array_mark inner;
    td_dbus_w_array_open(&w, '{', &inner);
    td_dbus_w_array_close(&w, &inner);
    CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
    CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, &tmp),
                 TD_ERR_IO);
    CHECK_EQ_INT(td_tray_dbus_parse_item_properties(NULL, 0, &tmp),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, w.len, NULL),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_tray_dbus_parse_item_properties(body, 3, &tmp), TD_ERR_IO);
  }

  /* --- method bodies --- */
  unsigned char out[256];
  size_t n = 0;
  CHECK_EQ_INT(td_tray_dbus_build_item_get_all(out, sizeof(out), &n), TD_OK);
  {
    td_dbus_reader r;
    td_dbus_reader_init(&r, out, n);
    char iface[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&r, iface, sizeof(iface)), TD_OK);
    CHECK(strcmp(iface, TD_TRAY_DBUS_ITEM_IFACE) == 0);
  }
  CHECK_EQ_INT(td_tray_dbus_build_item_get_all(NULL, sizeof(out), &n),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_tray_dbus_build_activate(-1, 40, out, sizeof(out), &n),
               TD_OK);
  {
    td_dbus_reader r;
    td_dbus_reader_init(&r, out, n);
    uint32_t x = 0;
    uint32_t y = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&r, &x), TD_OK);
    CHECK_EQ_INT(td_dbus_r_u32(&r, &y), TD_OK);
    CHECK_EQ_INT((int32_t)x, -1);
    CHECK_EQ_INT((int32_t)y, 40);
  }
  CHECK_EQ_INT(td_tray_dbus_build_secondary_activate(1, 2, out, sizeof(out),
                                                     &n),
               TD_OK);
  CHECK_EQ_INT(td_tray_dbus_build_context_menu(3, 4, out, sizeof(out), &n),
               TD_OK);

  CHECK_EQ_INT(td_tray_dbus_build_scroll(-2, "vertical", out, sizeof(out), &n),
               TD_OK);
  {
    td_dbus_reader r;
    td_dbus_reader_init(&r, out, n);
    uint32_t delta = 0;
    char orientation[16];
    CHECK_EQ_INT(td_dbus_r_u32(&r, &delta), TD_OK);
    CHECK_EQ_INT((int32_t)delta, -2);
    CHECK_EQ_INT(td_dbus_r_string(&r, orientation, sizeof(orientation)),
                 TD_OK);
    CHECK(strcmp(orientation, "vertical") == 0);
  }
  CHECK_EQ_INT(td_tray_dbus_build_scroll(1, "diagonal", out, sizeof(out), &n),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_dbus_build_scroll(1, NULL, out, sizeof(out), &n),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_tray_dbus_build_register_item(":1.7", out, sizeof(out), &n),
               TD_OK);
  {
    td_dbus_reader r;
    td_dbus_reader_init(&r, out, n);
    char service[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&r, service, sizeof(service)), TD_OK);
    CHECK(strcmp(service, ":1.7") == 0);
  }
  CHECK_EQ_INT(td_tray_dbus_build_register_host(":1.8", out, sizeof(out), &n),
               TD_OK);
  CHECK_EQ_INT(td_tray_dbus_build_register_item(NULL, out, sizeof(out), &n),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_tray_dbus_build_item_unregistered_signal(
                   ":1.9/StatusNotifierItem", out, sizeof(out), &n),
               TD_OK);
  {
    td_dbus_reader r;
    td_dbus_reader_init(&r, out, n);
    char service[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&r, service, sizeof(service)), TD_OK);
    CHECK(strcmp(service, ":1.9/StatusNotifierItem") == 0);
  }

  /* --- NameOwnerChanged(sss) --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.7"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.7"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ""), TD_OK);
  {
    char name[TD_TRAY_DBUS_STR_MAX];
    char old_owner[TD_TRAY_DBUS_STR_MAX];
    char new_owner[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_tray_dbus_parse_name_owner_changed(
                     body, w.len, name, sizeof(name), old_owner,
                     sizeof(old_owner), new_owner, sizeof(new_owner)),
                 TD_OK);
    CHECK(strcmp(name, ":1.7") == 0);
    CHECK(strcmp(old_owner, ":1.7") == 0);
    CHECK(strcmp(new_owner, "") == 0);
    CHECK_EQ_INT(td_tray_dbus_parse_name_owner_changed(
                     body, w.len, NULL, 0, NULL, 0, NULL, 0),
                 TD_OK);
    CHECK_EQ_INT(td_tray_dbus_parse_name_owner_changed(
                     NULL, 0, name, sizeof(name), NULL, 0, NULL, 0),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_tray_dbus_parse_name_owner_changed(
                     body, 3, name, sizeof(name), NULL, 0, NULL, 0),
                 TD_ERR_IO);
  }

  /* --- RegisteredStatusNotifierItems (as) --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_array_open(&w, 's', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.7/StatusNotifierItem"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.8/StatusNotifierItem"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  char items[4][TD_TRAY_DBUS_STR_MAX];
  size_t count = 0;
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, w.len, items, 4,
                                                   &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 2);
  CHECK(strcmp(items[0], ":1.7/StatusNotifierItem") == 0);
  CHECK(strcmp(items[1], ":1.8/StatusNotifierItem") == 0);
  /* A small output cap still reports the stored count. */
  size_t small = 0;
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, w.len, items, 1,
                                                   &small),
               TD_OK);
  CHECK_EQ_INT((int)small, 2);
  /* NULL slots: count only. */
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, w.len, NULL, 0,
                                                   &small),
               TD_OK);
  CHECK_EQ_INT((int)small, 2);

  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_array_open(&w, 's', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, w.len, items, 4,
                                                   &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 0);
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(NULL, 0, items, 4, &count),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, w.len, items, 4, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_dbus_parse_registered_items(body, 2, items, 4, &count),
               TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-tray-dbus: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tray-dbus: ok\n");
  return 0;
}
