/* test-portal-settings.c — portal Settings backend codec + store (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

#define NS_APPEARANCE "org.freedesktop.appearance"

int main(void) {
  /* --- store --- */
  td_portal_settings *s = td_portal_settings_create();
  CHECK(s != NULL);
  CHECK_EQ_INT((int)td_portal_settings_count(s), 0);
  CHECK_EQ_INT((int)td_portal_settings_count(NULL), 0);

  char val[128];
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, "color-scheme",
                                      "prefer-dark"),
               TD_OK);
  CHECK_EQ_INT((int)td_portal_settings_count(s), 1);
  CHECK_EQ_INT(td_portal_settings_get(s, NS_APPEARANCE, "color-scheme", val,
                                      sizeof(val)),
               TD_OK);
  CHECK(strcmp(val, "prefer-dark") == 0);

  /* A repeated (namespace, key) replaces in place. */
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, "color-scheme",
                                      "prefer-light"),
               TD_OK);
  CHECK_EQ_INT((int)td_portal_settings_count(s), 1);
  CHECK_EQ_INT(td_portal_settings_get(s, NS_APPEARANCE, "color-scheme", val,
                                      sizeof(val)),
               TD_OK);
  CHECK(strcmp(val, "prefer-light") == 0);

  /* A second key and an empty value are allowed. */
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, "accent-color", ""),
               TD_OK);
  CHECK_EQ_INT(td_portal_settings_set(s, "org.tmos", "scheme", "dark"), TD_OK);
  CHECK_EQ_INT((int)td_portal_settings_count(s), 3);

  /* Existence check with a NULL output. */
  CHECK_EQ_INT(td_portal_settings_get(s, NS_APPEARANCE, "color-scheme", NULL, 0),
               TD_OK);
  CHECK_EQ_INT(td_portal_settings_get(s, NS_APPEARANCE, "missing", NULL, 0),
               TD_ERR_NOTFOUND);

  /* Validation. */
  CHECK_EQ_INT(td_portal_settings_set(NULL, NS_APPEARANCE, "k", "v"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_set(s, NULL, "k", "v"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_set(s, "", "k", "v"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, NULL, "v"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, "", "v"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_set(s, NS_APPEARANCE, "k", NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_get(NULL, NS_APPEARANCE, "k", val,
                                      sizeof(val)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_get(s, NULL, "k", val, sizeof(val)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_settings_get(s, NS_APPEARANCE, NULL, val,
                                      sizeof(val)),
               TD_ERR_INVALID);

  /* A full store refuses new entries with BUSY. */
  td_portal_settings *full = td_portal_settings_create();
  CHECK(full != NULL);
  char keybuf[32];
  for (int i = 0; i < TD_PORTAL_MAX_SETTINGS; i++) {
    snprintf(keybuf, sizeof(keybuf), "k%d", i);
    CHECK_EQ_INT(td_portal_settings_set(full, "n", keybuf, "v"), TD_OK);
  }
  CHECK_EQ_INT(td_portal_settings_set(full, "n", "extra", "v"), TD_ERR_BUSY);
  td_portal_settings_destroy(full);

  /* --- wire: ReadAll(s namespace) --- */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, NS_APPEARANCE);
  char ns[TD_DBUS_NAME_MAX];
  CHECK_EQ_INT(td_portal_parse_settings_read_all(body, w.len, ns, sizeof(ns)),
               TD_OK);
  CHECK(strcmp(ns, NS_APPEARANCE) == 0);
  CHECK_EQ_INT(td_portal_parse_settings_read_all(body, w.len, NULL, 0), TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_all(NULL, 0, ns, sizeof(ns)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_settings_read_all(body, 2, ns, sizeof(ns)),
               TD_ERR_IO);

  /* --- wire: Read(ss namespace, key) --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, NS_APPEARANCE);
  td_dbus_w_string(&w, "color-scheme");
  char key[TD_DBUS_NAME_MAX];
  CHECK_EQ_INT(td_portal_parse_settings_read(body, w.len, ns, sizeof(ns), key,
                                             sizeof(key)),
               TD_OK);
  CHECK(strcmp(ns, NS_APPEARANCE) == 0);
  CHECK(strcmp(key, "color-scheme") == 0);
  CHECK_EQ_INT(td_portal_parse_settings_read(body, w.len, NULL, 0, NULL, 0),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read(NULL, 0, ns, sizeof(ns), key,
                                             sizeof(key)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_settings_read(body, 2, ns, sizeof(ns), key,
                                             sizeof(key)),
               TD_ERR_IO);
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, NS_APPEARANCE);
  CHECK_EQ_INT(td_portal_parse_settings_read(body, w.len, ns, sizeof(ns), key,
                                             sizeof(key)),
               TD_ERR_IO); /* only one string in the body */

  /* --- Read response: variant s --- */
  unsigned char rbody[512];
  size_t rn = 0;
  CHECK_EQ_INT(td_portal_build_settings_read_response("prefer-dark", rbody,
                                                      sizeof(rbody), &rn),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(rbody, rn, val,
                                                      sizeof(val)),
               TD_OK);
  CHECK(strcmp(val, "prefer-dark") == 0);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(rbody, rn, NULL, 0),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(rbody, 1, val,
                                                      sizeof(val)),
               TD_ERR_IO);

  /* A non-string variant is rejected. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_variant_header(&w, "u");
  td_dbus_w_u32(&w, 7);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(body, w.len, val,
                                                      sizeof(val)),
               TD_ERR_IO);

  CHECK_EQ_INT(td_portal_build_settings_read_response(NULL, rbody, sizeof(rbody),
                                                      &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_response("x", NULL, 0, &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_response("x", rbody, sizeof(rbody),
                                                      NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(NULL, 0, val,
                                                      sizeof(val)),
               TD_ERR_INVALID);

  /* --- ReadAll response: a{sv} with string values --- */
  unsigned char abody[1024];
  size_t an = 0;
  char keys[8][TD_DBUS_NAME_MAX];
  char vals[8][TD_PORTAL_SETTINGS_VALUE_MAX];
  size_t count = 0;
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(
                   s, NS_APPEARANCE, abody, sizeof(abody), &an),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(abody, an, keys, vals,
                                                          8, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 2);
  CHECK(strcmp(keys[0], "color-scheme") == 0);
  CHECK(strcmp(vals[0], "prefer-light") == 0);
  CHECK(strcmp(keys[1], "accent-color") == 0);
  CHECK(strcmp(vals[1], "") == 0);

  /* A small output array truncates the list, not an error. */
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(
                   s, NS_APPEARANCE, abody, sizeof(abody), &an),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(abody, an, keys, vals,
                                                          1, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 1);

  /* An unknown namespace yields an empty dictionary. */
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(s, "org.unknown",
                                                          abody, sizeof(abody),
                                                          &an),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(abody, an, keys, vals,
                                                          8, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 0);

  /* Errors. */
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(
                   NULL, NS_APPEARANCE, abody, sizeof(abody), &an),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(s, NULL, abody,
                                                          sizeof(abody), &an),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(s, NS_APPEARANCE,
                                                          NULL, 0, &an),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(s, NS_APPEARANCE,
                                                          abody, sizeof(abody),
                                                          NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(NULL, 0, keys, vals, 8,
                                                          &count),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(abody, an, keys, vals,
                                                          8, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_settings_read_all_response(
                   s, NS_APPEARANCE, abody, sizeof(abody), &an),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(abody, 1, keys, vals,
                                                          8, &count),
               TD_ERR_IO);

  /* SettingChanged(s namespace, s key, v value) builder. */
  unsigned char chbody[256];
  size_t chn = 0;
  CHECK_EQ_INT(td_portal_build_setting_changed(NS_APPEARANCE, "color-scheme",
                                               "prefer-dark", chbody,
                                               sizeof(chbody), &chn),
               TD_OK);
  td_dbus_reader cr;
  td_dbus_reader_init(&cr, chbody, chn);
  char cns[TD_DBUS_NAME_MAX];
  char ckey[TD_DBUS_NAME_MAX];
  char csig[8];
  char cval[TD_PORTAL_SETTINGS_VALUE_MAX];
  CHECK_EQ_INT(td_dbus_r_string(&cr, cns, sizeof(cns)), TD_OK);
  CHECK(strcmp(cns, NS_APPEARANCE) == 0);
  CHECK_EQ_INT(td_dbus_r_string(&cr, ckey, sizeof(ckey)), TD_OK);
  CHECK(strcmp(ckey, "color-scheme") == 0);
  CHECK_EQ_INT(td_dbus_r_variant_header(&cr, csig, sizeof(csig)), TD_OK);
  CHECK(strcmp(csig, "s") == 0);
  CHECK_EQ_INT(td_dbus_r_string(&cr, cval, sizeof(cval)), TD_OK);
  CHECK(strcmp(cval, "prefer-dark") == 0);
  CHECK_EQ_INT(td_portal_build_setting_changed(NULL, "k", "v", chbody,
                                               sizeof(chbody), &chn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_setting_changed(NS_APPEARANCE, NULL, "v", chbody,
                                               sizeof(chbody), &chn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_setting_changed(NS_APPEARANCE, "k", NULL, chbody,
                                               sizeof(chbody), &chn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_setting_changed(NS_APPEARANCE, "k", "v", NULL, 0,
                                               &chn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_setting_changed(NS_APPEARANCE, "k", "v", chbody,
                                               sizeof(chbody), NULL),
               TD_ERR_INVALID);

  td_portal_settings_destroy(s);
  td_portal_settings_destroy(NULL); /* NULL-safe */

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-settings: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-settings: ok\n");
  return 0;
}
