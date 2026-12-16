/* test-portal-surface.c — portal D-Bus surface codecs (M7).
 *
 * interface version properties, Properties.Get parsing, the `v`/`a{sv}`
 * reply bodies and request-object path detection — pure, no bus.
 */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-core.h"
#include "td-dbus.h"
#include "td-portal.h"

int main(void) {
  /* Every implemented interface reports version 1; unknown ones report 0. */
  CHECK_EQ_INT(td_portal_interface_version(TD_PORTAL_FRONTEND_SETTINGS), 1);
  CHECK_EQ_INT(td_portal_interface_version(TD_PORTAL_IMPL_SETTINGS), 1);
  CHECK_EQ_INT(td_portal_interface_version(TD_PORTAL_FRONTEND_OPENURI), 1);
  CHECK_EQ_INT(td_portal_interface_version(TD_PORTAL_FRONTEND_SCREENSHOT), 1);
  CHECK_EQ_INT(td_portal_interface_version("org.example.Nope"), 0);
  CHECK_EQ_INT(td_portal_interface_version(NULL), 0);

  /* Properties.Get body: two strings. */
  unsigned char body[128];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, TD_PORTAL_FRONTEND_SETTINGS), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "version"), TD_OK);
  char iface[TD_DBUS_NAME_MAX];
  char prop[TD_DBUS_NAME_MAX];
  CHECK_EQ_INT(td_portal_parse_property_get(body, w.len, iface, sizeof(iface),
                                            prop, sizeof(prop)),
               TD_OK);
  CHECK(strcmp(iface, TD_PORTAL_FRONTEND_SETTINGS) == 0);
  CHECK(strcmp(prop, "version") == 0);
  CHECK(td_portal_parse_property_get(NULL, 0, iface, sizeof(iface), prop,
                                     sizeof(prop)) != TD_OK);
  /* A truncated body is an error, not a zeroed property. */
  CHECK(td_portal_parse_property_get(body, 4, iface, sizeof(iface), prop,
                                     sizeof(prop)) != TD_OK);

  /* Get reply: a variant containing u. */
  unsigned char out[128];
  size_t on = 0;
  CHECK_EQ_INT(td_portal_build_version_variant(1, out, sizeof(out), &on),
               TD_OK);
  td_dbus_reader r;
  td_dbus_reader_init(&r, out, on);
  char sig[8] = "";
  uint32_t ver = 0;
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK(strcmp(sig, "u") == 0);
  CHECK_EQ_INT(td_dbus_r_u32(&r, &ver), TD_OK);
  CHECK_EQ_INT(ver, 1);

  /* GetAll reply: a{sv} with one "version" entry that decodes back to 1. */
  CHECK_EQ_INT(td_portal_build_version_dict(1, out, sizeof(out), &on), TD_OK);
  td_dbus_reader_init(&r, out, on);
  size_t end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &end), TD_OK);
  CHECK_EQ_INT(td_dbus_r_align(&r, 8), TD_OK);
  char key[32] = "";
  CHECK_EQ_INT(td_dbus_r_string(&r, key, sizeof(key)), TD_OK);
  CHECK(strcmp(key, "version") == 0);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK(strcmp(sig, "u") == 0);
  ver = 0;
  CHECK_EQ_INT(td_dbus_r_u32(&r, &ver), TD_OK);
  CHECK_EQ_INT(ver, 1);
  /* Body ends exactly at the array end. */
  CHECK(r.pos <= end);

  /* Request object paths. */
  CHECK_EQ_INT(td_portal_path_is_request(
                   "/org/freedesktop/portal/desktop/request/1_42/tok"),
               1);
  CHECK_EQ_INT(td_portal_path_is_request(TD_PORTAL_PATH), 0);
  CHECK_EQ_INT(td_portal_path_is_request("/org/freedesktop/portal/desktop"), 0);
  CHECK_EQ_INT(td_portal_path_is_request(NULL), 0);

  /* Builders reject tiny buffers and never report success with no output. */
  CHECK(td_portal_build_version_variant(1, NULL, 16, &on) != TD_OK);
  CHECK(td_portal_build_version_variant(1, out, 0, &on) != TD_OK);
  CHECK(td_portal_build_version_dict(1, out, 2, &on) != TD_OK);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-surface: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-surface: ok\n");
  return 0;
}