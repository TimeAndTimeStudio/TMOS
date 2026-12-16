/* test-portal-screenshot.c — portal Screenshot backend codec (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

int main(void) {
  /* --- Screenshot(sa{sv}) request --- */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "wayland:7");
  td_dbus_array_mark mark;
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "handle_token");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "shot1");
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "interactive");
  td_dbus_w_variant_header(&w, "b");
  td_dbus_w_bool(&w, 1);
  td_dbus_w_array_close(&w, &mark);

  char parent[256];
  td_portal_options opts;
  CHECK_EQ_INT(td_portal_parse_screenshot(body, w.len, parent, sizeof(parent),
                                          &opts),
               TD_OK);
  CHECK(strcmp(parent, "wayland:7") == 0);
  CHECK_EQ_INT((int)opts.count, 2);
  char tok[64];
  CHECK_EQ_INT(td_portal_options_get_str(&opts, "handle_token", tok, sizeof(tok)),
               TD_OK);
  CHECK(strcmp(tok, "shot1") == 0);
  int interactive = 0;
  CHECK_EQ_INT(td_portal_options_get_bool(&opts, "interactive", &interactive),
               TD_OK);
  CHECK_EQ_INT(interactive, 1);

  /* Optional outputs may be NULL. */
  CHECK_EQ_INT(td_portal_parse_screenshot(body, w.len, NULL, 0, NULL), TD_OK);
  CHECK_EQ_INT(td_portal_parse_screenshot(NULL, 0, parent, sizeof(parent), &opts),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_screenshot(body, 2, parent, sizeof(parent), &opts),
               TD_ERR_IO);

  /* --- Backend form: Screenshot(o handle, s parent_window, a{sv}) --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "/org/freedesktop/portal/desktop/request/1_42/tok");
  td_dbus_w_string(&w, "wayland:7");
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "handle_token");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "shot1");
  td_dbus_w_array_close(&w, &mark);

  char handle[256];
  CHECK_EQ_INT(td_portal_parse_screenshot_backend(
                   body, w.len, handle, sizeof(handle), parent,
                   sizeof(parent), &opts),
               TD_OK);
  CHECK(strcmp(handle, "/org/freedesktop/portal/desktop/request/1_42/tok") ==
        0);
  CHECK(strcmp(parent, "wayland:7") == 0);
  CHECK_EQ_INT((int)opts.count, 1);
  CHECK_EQ_INT(td_portal_parse_screenshot_backend(body, w.len, NULL, 0, NULL, 0,
                                                  NULL),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_screenshot_backend(NULL, 0, handle,
                                                  sizeof(handle), parent,
                                                  sizeof(parent), &opts),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_screenshot_backend(body, 3, handle,
                                                  sizeof(handle), parent,
                                                  sizeof(parent), &opts),
               TD_ERR_IO);

  /* --- Screenshot response: (u a{sv}) results["uri"] --- */
  unsigned char rbody[1024];
  size_t rn = 0;
  int code = -1;
  char uri[256];

  CHECK_EQ_INT(td_portal_build_screenshot_response(
                   TD_PORTAL_SUCCESS, "file:///home/u/shot.png", rbody,
                   sizeof(rbody), &rn),
               TD_OK);
  CHECK_EQ_INT(
      td_portal_parse_screenshot_response(rbody, rn, &code, uri, sizeof(uri)),
      TD_OK);
  CHECK_EQ_INT(code, TD_PORTAL_SUCCESS);
  CHECK(strcmp(uri, "file:///home/u/shot.png") == 0);

  /* Cancelled: empty results, uri cleared. */
  CHECK_EQ_INT(td_portal_build_screenshot_response(
                   TD_PORTAL_CANCELLED, NULL, rbody, sizeof(rbody), &rn),
               TD_OK);
  CHECK_EQ_INT(
      td_portal_parse_screenshot_response(rbody, rn, &code, uri, sizeof(uri)),
      TD_OK);
  CHECK_EQ_INT(code, TD_PORTAL_CANCELLED);
  CHECK(strcmp(uri, "") == 0);

  /* uri output may be NULL. */
  CHECK_EQ_INT(td_portal_build_screenshot_response(
                   TD_PORTAL_SUCCESS, "file:///x.png", rbody, sizeof(rbody), &rn),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_screenshot_response(rbody, rn, &code, NULL, 0),
               TD_OK);

  /* Errors. */
  CHECK_EQ_INT(td_portal_build_screenshot_response(9, "file:///x.png", rbody,
                                                   sizeof(rbody), &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_screenshot_response(TD_PORTAL_SUCCESS,
                                                   "file:///x.png", NULL, 0, &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_screenshot_response(TD_PORTAL_SUCCESS,
                                                   "file:///x.png", rbody,
                                                   sizeof(rbody), NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_screenshot_response(TD_PORTAL_SUCCESS,
                                                   "file:///x.png", rbody, 8,
                                                   &rn),
               TD_ERR_IO);
  CHECK_EQ_INT(td_portal_parse_screenshot_response(NULL, 0, &code, uri,
                                                   sizeof(uri)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_screenshot_response(rbody, 2, &code, uri,
                                                   sizeof(uri)),
               TD_ERR_IO);

  /* A response with a different results key is rejected. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_struct_begin(&w);
  td_dbus_w_u32(&w, TD_PORTAL_SUCCESS);
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "uris");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "file:///x.png");
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_portal_parse_screenshot_response(body, w.len, &code, uri,
                                                   sizeof(uri)),
               TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-screenshot: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-screenshot: ok\n");
  return 0;
}
