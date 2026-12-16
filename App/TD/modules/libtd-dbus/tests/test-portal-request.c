/* test-portal-request.c — portal request handles + method dispatch (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

int main(void) {
  /* --- method names / members / interfaces --- */
  CHECK(strcmp(td_portal_method_name(TD_PORTAL_METHOD_OPEN_URI), "OpenURI") ==
        0);
  CHECK(strcmp(td_portal_method_name(TD_PORTAL_METHOD_FILE_CHOOSER),
               "OpenFile") == 0);
  CHECK(strcmp(td_portal_method_name(TD_PORTAL_METHOD_SETTINGS_READ_ALL),
               "ReadAll") == 0);
  CHECK(strcmp(td_portal_method_name(TD_PORTAL_METHOD_SETTINGS_READ), "Read") ==
        0);
  CHECK(strcmp(td_portal_method_name(TD_PORTAL_METHOD_SCREENSHOT),
               "Screenshot") == 0);
  CHECK(td_portal_method_name(TD_PORTAL_METHOD_UNKNOWN) == NULL);

  CHECK_EQ_INT(td_portal_method_from_member("OpenURI"),
               TD_PORTAL_METHOD_OPEN_URI);
  CHECK_EQ_INT(td_portal_method_from_member("OpenFile"),
               TD_PORTAL_METHOD_FILE_CHOOSER);
  CHECK_EQ_INT(td_portal_method_from_member("ReadAll"),
               TD_PORTAL_METHOD_SETTINGS_READ_ALL);
  CHECK_EQ_INT(td_portal_method_from_member("Read"),
               TD_PORTAL_METHOD_SETTINGS_READ);
  CHECK_EQ_INT(td_portal_method_from_member("Screenshot"),
               TD_PORTAL_METHOD_SCREENSHOT);
  CHECK_EQ_INT(td_portal_method_from_member("openuri"),
               TD_PORTAL_METHOD_UNKNOWN); /* members are case-sensitive */
  CHECK_EQ_INT(td_portal_method_from_member("Bogus"),
               TD_PORTAL_METHOD_UNKNOWN);
  CHECK_EQ_INT(td_portal_method_from_member(NULL), TD_PORTAL_METHOD_UNKNOWN);

  CHECK(strcmp(td_portal_method_interface(TD_PORTAL_METHOD_OPEN_URI),
               TD_PORTAL_IMPL_OPENURI) == 0);
  CHECK(strcmp(td_portal_method_interface(TD_PORTAL_METHOD_FILE_CHOOSER),
               TD_PORTAL_IMPL_FILECHOOSER) == 0);
  CHECK(strcmp(td_portal_method_interface(TD_PORTAL_METHOD_SETTINGS_READ_ALL),
               TD_PORTAL_IMPL_SETTINGS) == 0);
  CHECK(strcmp(td_portal_method_interface(TD_PORTAL_METHOD_SETTINGS_READ),
               TD_PORTAL_IMPL_SETTINGS) == 0);
  CHECK(strcmp(td_portal_method_interface(TD_PORTAL_METHOD_SCREENSHOT),
               TD_PORTAL_IMPL_SCREENSHOT) == 0);
  CHECK(td_portal_method_interface(TD_PORTAL_METHOD_UNKNOWN) == NULL);

  /* --- token validation --- */
  CHECK_EQ_INT(td_portal_token_valid("tok"), 1);
  CHECK_EQ_INT(td_portal_token_valid("a_1"), 1);
  CHECK_EQ_INT(td_portal_token_valid("t"), 1);
  CHECK_EQ_INT(td_portal_token_valid(""), 0);
  CHECK_EQ_INT(td_portal_token_valid(NULL), 0);
  CHECK_EQ_INT(td_portal_token_valid("a.b"), 0);
  CHECK_EQ_INT(td_portal_token_valid("a-b"), 0);
  CHECK_EQ_INT(td_portal_token_valid("a b"), 0);
  CHECK_EQ_INT(td_portal_token_valid(":1"), 0);

  /* --- request object path --- */
  char path[256];
  CHECK_EQ_INT(td_portal_request_path(":1.42", "tok", path, sizeof(path)),
               TD_OK);
  CHECK(strcmp(path, "/org/freedesktop/portal/desktop/request/1_42/tok") == 0);

  CHECK_EQ_INT(td_portal_request_path("org.freedesktop.portal.Desktop", "t",
                                      path, sizeof(path)),
               TD_OK);
  CHECK(strcmp(path,
               "/org/freedesktop/portal/desktop/request/"
               "org_freedesktop_portal_Desktop/t") == 0);

  /* Errors. */
  CHECK_EQ_INT(td_portal_request_path(":1.42", "tok", path, 10), TD_ERR_IO);
  CHECK_EQ_INT(td_portal_request_path(NULL, "tok", path, sizeof(path)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_request_path(":1.42", NULL, path, sizeof(path)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_request_path(":1.42", "tok", NULL, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_request_path(":", "tok", path, sizeof(path)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_request_path(":1.42", "bad.token", path, sizeof(path)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_request_path(":1 42", "tok", path, sizeof(path)),
               TD_ERR_INVALID);

  /* --- handle token (option or default) --- */
  char token[64];
  td_portal_options opts;
  memset(&opts, 0, sizeof(opts));
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, sizeof(token)),
               TD_OK);
  CHECK(strcmp(token, TD_PORTAL_DEFAULT_HANDLE_TOKEN) == 0);
  CHECK(strcmp(token, "t") == 0);

  opts.count = 1;
  snprintf(opts.items[0].key, sizeof(opts.items[0].key), "%s", "handle_token");
  opts.items[0].kind = TD_PORTAL_OPT_STRING;
  snprintf(opts.items[0].str, sizeof(opts.items[0].str), "%s", "tok2");
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, sizeof(token)),
               TD_OK);
  CHECK(strcmp(token, "tok2") == 0);

  /* Wrong kind / invalid token. */
  opts.items[0].kind = TD_PORTAL_OPT_BOOL;
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, sizeof(token)),
               TD_ERR_INVALID);
  opts.items[0].kind = TD_PORTAL_OPT_STRING;
  snprintf(opts.items[0].str, sizeof(opts.items[0].str), "%s", "bad.token");
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, sizeof(token)),
               TD_ERR_INVALID);

  /* Bad arguments / small buffer. */
  CHECK_EQ_INT(td_portal_options_handle_token(NULL, token, sizeof(token)),
               TD_OK); /* NULL options = no option = default */
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, 0), TD_ERR_INVALID);
  memset(&opts, 0, sizeof(opts));
  CHECK_EQ_INT(td_portal_options_handle_token(&opts, token, 1), TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-request: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-request: ok\n");
  return 0;
}
