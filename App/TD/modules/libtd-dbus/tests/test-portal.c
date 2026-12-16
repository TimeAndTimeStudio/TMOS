/* test-portal.c — xdg-desktop-portal backend codec (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

/* Build an a{sv} with a handled token (string), a bool and a uint. */
static void build_options(td_dbus_writer *w) {
  td_dbus_array_mark mark;
  td_dbus_w_array_open(w, '{', &mark);
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, "handle_token");
  td_dbus_w_variant_header(w, "s");
  td_dbus_w_string(w, "tok1");
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, "writable");
  td_dbus_w_variant_header(w, "b");
  td_dbus_w_bool(w, 1);
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, "count");
  td_dbus_w_variant_header(w, "u");
  td_dbus_w_u32(w, 7);
  td_dbus_w_array_close(w, &mark);
}

int main(void) {
  /* --- response codes --- */
  CHECK(strcmp(td_portal_response_name(TD_PORTAL_SUCCESS), "success") == 0);
  CHECK(strcmp(td_portal_response_name(TD_PORTAL_CANCELLED), "cancelled") == 0);
  CHECK(strcmp(td_portal_response_name(TD_PORTAL_OTHER), "other") == 0);
  CHECK(td_portal_response_name(9) == NULL);
  int v = -1;
  CHECK_EQ_INT(td_portal_response_parse("Cancelled", &v), TD_OK);
  CHECK_EQ_INT(v, TD_PORTAL_CANCELLED);
  CHECK_EQ_INT(td_portal_response_parse("SUCCESS", &v), TD_OK);
  CHECK_EQ_INT(v, TD_PORTAL_SUCCESS);
  CHECK_EQ_INT(td_portal_response_parse("x", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_response_parse(NULL, &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_response_parse("success", NULL), TD_ERR_INVALID);

  /* --- OpenURI(ssa{sv}) parse --- */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_string(&w, "https://example.test/");
  build_options(&w);

  char pw[256];
  char uri[256];
  td_portal_options opts;
  CHECK_EQ_INT(td_portal_parse_open_uri(body, w.len, pw, sizeof(pw), uri,
                                        sizeof(uri), &opts),
               TD_OK);
  CHECK(strcmp(pw, "wayland:1") == 0);
  CHECK(strcmp(uri, "https://example.test/") == 0);
  CHECK_EQ_INT((int)opts.count, 3);
  char tok[64];
  CHECK_EQ_INT(td_portal_options_get_str(&opts, "handle_token", tok,
                                         sizeof(tok)),
               TD_OK);
  CHECK(strcmp(tok, "tok1") == 0);
  int wr = 0;
  CHECK_EQ_INT(td_portal_options_get_bool(&opts, "writable", &wr), TD_OK);
  CHECK_EQ_INT(wr, 1);
  uint32_t cnt = 0;
  CHECK_EQ_INT(td_portal_options_get_uint(&opts, "count", &cnt), TD_OK);
  CHECK_EQ_INT((int)cnt, 7);
  /* Wrong-kind / missing lookups. */
  CHECK_EQ_INT(td_portal_options_get_uint(&opts, "handle_token", &cnt),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_options_get_str(&opts, "writable", tok, sizeof(tok)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_options_get_str(&opts, "missing", tok, sizeof(tok)),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_portal_options_get_bool(NULL, "writable", &wr),
               TD_ERR_NOTFOUND);
  /* NULL outputs are allowed. */
  CHECK_EQ_INT(td_portal_parse_open_uri(body, w.len, NULL, 0, NULL, 0, NULL),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_open_uri(NULL, 0, pw, sizeof(pw), uri,
                                        sizeof(uri), &opts),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_open_uri(body, 3, pw, sizeof(pw), uri,
                                        sizeof(uri), &opts),
               TD_ERR_IO);

  /* --- FileChooser.OpenFile(ssa{sv}) parse --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "");
  td_dbus_w_string(&w, "Open a file");
  build_options(&w);
  char title[256];
  CHECK_EQ_INT(td_portal_parse_file_chooser(body, w.len, pw, sizeof(pw), title,
                                            sizeof(title), &opts),
               TD_OK);
  CHECK(strcmp(pw, "") == 0);
  CHECK(strcmp(title, "Open a file") == 0);
  CHECK_EQ_INT((int)opts.count, 3);
  CHECK_EQ_INT(td_portal_parse_file_chooser(NULL, 0, NULL, 0, NULL, 0, NULL),
               TD_ERR_INVALID);

  /* --- FileChooser filters option (a(sa{sv})) -> globs --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "");
  td_dbus_w_string(&w, "Filtered");
  td_dbus_array_mark om;
  td_dbus_w_array_open(&w, '{', &om);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "filters");
  td_dbus_w_variant_header(&w, "a(sa{sv})");
  td_dbus_array_mark am;
  td_dbus_w_array_open(&w, '(', &am);
  td_dbus_w_struct_begin(&w);
  td_dbus_w_string(&w, "Text files");
  td_dbus_array_mark dm;
  td_dbus_w_array_open(&w, '{', &dm);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "glob");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "*.txt");
  td_dbus_w_array_close(&w, &dm);
  td_dbus_w_array_close(&w, &am);
  td_dbus_w_array_close(&w, &om);
  CHECK_EQ_INT(td_portal_parse_file_chooser(body, w.len, pw, sizeof(pw), title,
                                            sizeof(title), &opts),
               TD_OK);
  CHECK(strcmp(td_portal_options_filters(&opts), "*.txt") == 0);
  {
    /* Second filter appends with a pipe. */
    td_dbus_writer_init(&w, body, sizeof(body));
    td_dbus_w_string(&w, "");
    td_dbus_w_string(&w, "Filtered2");
    td_dbus_w_array_open(&w, '{', &om);
    td_dbus_w_dict_entry_begin(&w);
    td_dbus_w_string(&w, "filters");
    td_dbus_w_variant_header(&w, "a(sa{sv})");
    td_dbus_w_array_open(&w, '(', &am);
    for (int fi = 0; fi < 2; fi++) {
      td_dbus_w_struct_begin(&w);
      td_dbus_w_string(&w, fi == 0 ? "Text" : "Markdown");
      td_dbus_w_array_open(&w, '{', &dm);
      td_dbus_w_dict_entry_begin(&w);
      td_dbus_w_string(&w, "glob");
      td_dbus_w_variant_header(&w, "s");
      td_dbus_w_string(&w, fi == 0 ? "*.txt" : "*.md");
      td_dbus_w_array_close(&w, &dm);
    }
    td_dbus_w_array_close(&w, &am);
    td_dbus_w_array_close(&w, &om);
    CHECK_EQ_INT(td_portal_parse_file_chooser(body, w.len, pw, sizeof(pw),
                                              title, sizeof(title), &opts),
                 TD_OK);
    CHECK(strcmp(td_portal_options_filters(&opts), "*.txt|*.md") == 0);
  }

  /* --- backend request bodies: handle first --- */
  char handle[256];
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "/org/freedesktop/portal/desktop/request/1_42/tok1");
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_string(&w, "https://example.test/open");
  build_options(&w);
  CHECK_EQ_INT(td_portal_parse_open_uri_backend(
                   body, w.len, handle, sizeof(handle), pw, sizeof(pw), uri,
                   sizeof(uri), &opts),
               TD_OK);
  CHECK(strcmp(handle,
               "/org/freedesktop/portal/desktop/request/1_42/tok1") == 0);
  CHECK(strcmp(pw, "wayland:1") == 0);
  CHECK(strcmp(uri, "https://example.test/open") == 0);
  CHECK_EQ_INT((int)opts.count, 3);
  CHECK_EQ_INT(td_portal_parse_open_uri_backend(body, w.len, NULL, 0, NULL, 0,
                                                NULL, 0, NULL),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_open_uri_backend(NULL, 0, handle,
                                                sizeof(handle), pw, sizeof(pw),
                                                uri, sizeof(uri), &opts),
               TD_ERR_INVALID);
  /* Truncated right after the handle: no parent/uri left. */
  CHECK_EQ_INT(td_portal_parse_open_uri_backend(body, 4, handle,
                                                sizeof(handle), pw, sizeof(pw),
                                                uri, sizeof(uri), &opts),
               TD_ERR_IO);

  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "/org/freedesktop/portal/desktop/request/1_42/tok2");
  td_dbus_w_string(&w, "");
  td_dbus_w_string(&w, "Open a file");
  build_options(&w);
  CHECK_EQ_INT(td_portal_parse_file_chooser_backend(
                   body, w.len, handle, sizeof(handle), pw, sizeof(pw), title,
                   sizeof(title), &opts),
               TD_OK);
  CHECK(strcmp(handle,
               "/org/freedesktop/portal/desktop/request/1_42/tok2") == 0);
  CHECK(strcmp(pw, "") == 0);
  CHECK(strcmp(title, "Open a file") == 0);
  CHECK_EQ_INT((int)opts.count, 3);
  CHECK_EQ_INT(td_portal_parse_file_chooser_backend(NULL, 0, NULL, 0, NULL, 0,
                                                    NULL, 0, NULL),
               TD_ERR_INVALID);

  /* --- OpenURI response: bare u --- */
  unsigned char rbody[64];
  size_t rn = 0;
  CHECK_EQ_INT(td_portal_build_response_u(TD_PORTAL_SUCCESS, rbody,
                                          sizeof(rbody), &rn),
               TD_OK);
  int code = -1;
  CHECK_EQ_INT(td_portal_parse_response_u(rbody, rn, &code), TD_OK);
  CHECK_EQ_INT(code, TD_PORTAL_SUCCESS);
  CHECK_EQ_INT(td_portal_build_response_u(9, rbody, sizeof(rbody), &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_response_u(0, NULL, 0, &rn), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_response_u(NULL, 0, &code), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_response_u(rbody, 1, &code), TD_ERR_IO);

  /* --- FileChooser response: (ua{sv}) results["uris"] --- */
  const char *uris_in[2] = {"/home/u/a.txt", "/home/u/b.txt"};
  unsigned char fbody[1024];
  size_t fn = 0;
  CHECK_EQ_INT(td_portal_build_file_chooser_response(
                   TD_PORTAL_SUCCESS, uris_in, 2, fbody, sizeof(fbody), &fn),
               TD_OK);
  char uris_out[4][TD_PORTAL_STR_MAX];
  size_t count = 0;
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(fbody, fn, &code, uris_out,
                                                     4, &count),
               TD_OK);
  CHECK_EQ_INT(code, TD_PORTAL_SUCCESS);
  CHECK_EQ_INT((int)count, 2);
  CHECK(strcmp(uris_out[0], "/home/u/a.txt") == 0);
  CHECK(strcmp(uris_out[1], "/home/u/b.txt") == 0);

  /* Cancelled with no uris. */
  CHECK_EQ_INT(td_portal_build_file_chooser_response(
                   TD_PORTAL_CANCELLED, NULL, 0, fbody, sizeof(fbody), &fn),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(fbody, fn, &code, uris_out,
                                                     4, &count),
               TD_OK);
  CHECK_EQ_INT(code, TD_PORTAL_CANCELLED);
  CHECK_EQ_INT((int)count, 0);

  /* A small output buffer truncates the uri list, not an error. */
  CHECK_EQ_INT(td_portal_build_file_chooser_response(
                   TD_PORTAL_SUCCESS, uris_in, 2, fbody, sizeof(fbody), &fn),
               TD_OK);
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(fbody, fn, &code, uris_out,
                                                     1, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 1);

  /* Errors. */
  CHECK_EQ_INT(td_portal_build_file_chooser_response(
                   TD_PORTAL_SUCCESS, NULL, 2, fbody, sizeof(fbody), &fn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_build_file_chooser_response(
                   9, uris_in, 2, fbody, sizeof(fbody), &fn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(NULL, 0, &code, uris_out, 4,
                                                     &count),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(fbody, 2, &code, uris_out,
                                                     4, &count),
               TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal: ok\n");
  return 0;
}
