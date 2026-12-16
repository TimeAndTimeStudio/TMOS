/* test-polkit-authority.c — polkit Authority check path + agent response codec
 * (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-polkit.h"

/* Decode a CheckAuthorization request built by the library and check every
 * field.  Kept independent of the builder helpers on purpose. */
static void check_request(const unsigned char *body, size_t len,
                          const char *sid, const char *action,
                          size_t detail_count, const char *k0, const char *v0,
                          uint32_t flags, const char *cancel) {
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, len);

  char kind[64];
  CHECK_EQ_INT(td_dbus_r_struct_begin(&r), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, kind, sizeof(kind)), TD_OK);
  CHECK(strcmp(kind, "unix-session") == 0);

  size_t subj_end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &subj_end), TD_OK);
  CHECK_EQ_INT(td_dbus_r_dict_entry_begin(&r), TD_OK);
  char key[128];
  CHECK_EQ_INT(td_dbus_r_string(&r, key, sizeof(key)), TD_OK);
  CHECK(strcmp(key, "session-id") == 0);
  char sig[8];
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK(strcmp(sig, "s") == 0);
  char val[256];
  CHECK_EQ_INT(td_dbus_r_string(&r, val, sizeof(val)), TD_OK);
  CHECK(strcmp(val, sid) == 0);
  CHECK_EQ_INT((int)r.pos, (int)subj_end);

  char got_action[256];
  CHECK_EQ_INT(td_dbus_r_string(&r, got_action, sizeof(got_action)), TD_OK);
  CHECK(strcmp(got_action, action) == 0);

  size_t det_end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &det_end), TD_OK);
  for (size_t i = 0; i < detail_count; i++) {
    CHECK_EQ_INT(td_dbus_r_dict_entry_begin(&r), TD_OK);
    CHECK_EQ_INT(td_dbus_r_string(&r, key, sizeof(key)), TD_OK);
    CHECK_EQ_INT(td_dbus_r_string(&r, val, sizeof(val)), TD_OK);
    if (i == 0) {
      CHECK(strcmp(key, k0) == 0);
      CHECK(strcmp(val, v0) == 0);
    }
  }
  CHECK_EQ_INT((int)r.pos, (int)det_end);

  uint32_t got_flags = 0;
  CHECK_EQ_INT(td_dbus_r_u32(&r, &got_flags), TD_OK);
  CHECK_EQ_INT((int)got_flags, (int)flags);
  char got_cancel[256];
  CHECK_EQ_INT(td_dbus_r_string(&r, got_cancel, sizeof(got_cancel)), TD_OK);
  CHECK(strcmp(got_cancel, cancel) == 0);
}

int main(void) {
  unsigned char body[1024];
  size_t len = 0;

  /* --- CheckAuthorization request --- */
  td_polkit_detail details[2];
  snprintf(details[0].key, sizeof(details[0].key), "polkit.message");
  snprintf(details[0].value, sizeof(details[0].value), "Allow?");
  snprintf(details[1].key, sizeof(details[1].key), "polkit.gettext_domain");
  snprintf(details[1].value, sizeof(details[1].value), "td");

  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "session-7", "org.td.test.action", details, 2, 1, "cancel-1",
                   body, sizeof(body), &len),
               TD_OK);
  check_request(body, len, "session-7", "org.td.test.action", 2,
                "polkit.message", "Allow?", 1, "cancel-1");

  /* No details is allowed. */
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "session-8", "org.td.test.action", NULL, 0, 0, "cancel-2",
                   body, sizeof(body), &len),
               TD_OK);
  check_request(body, len, "session-8", "org.td.test.action", 0, NULL, NULL, 0,
                "cancel-2");

  /* Errors. */
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   NULL, "a", NULL, 0, 0, "c", body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", NULL, NULL, 0, 0, "c", body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", "a", NULL, 0, 0, NULL, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", "a", NULL, 1, 0, "c", body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", "a", NULL, 0, 0, "c", NULL, 0, &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", "a", NULL, 0, 0, "c", body, sizeof(body), NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_check_authorization(
                   "s", "a", NULL, 0, 0, "c", body, 4, &len),
               TD_ERR_IO);

  /* --- CheckAuthorization response (bba{ss}) --- */
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  td_dbus_w_struct_begin(&w);
  td_dbus_w_bool(&w, 1);
  td_dbus_w_bool(&w, 0);
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "polkit.dismissed");
  td_dbus_w_string(&w, "false");
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "polkit.temporary_authorization_id");
  td_dbus_w_string(&w, "auth-1");
  td_dbus_w_array_close(&w, &mark);

  int authorized = -1;
  int challenge = -1;
  td_polkit_detail out_details[2];
  size_t out_count = 99;
  CHECK_EQ_INT(td_polkit_parse_check_authorization_response(
                   body, w.len, &authorized, &challenge, out_details, 2,
                   &out_count),
               TD_OK);
  CHECK_EQ_INT(authorized, 1);
  CHECK_EQ_INT(challenge, 0);
  CHECK_EQ_INT((int)out_count, 2);
  CHECK(strcmp(out_details[0].key, "polkit.dismissed") == 0);
  CHECK(strcmp(out_details[0].value, "false") == 0);
  CHECK(strcmp(out_details[1].key, "polkit.temporary_authorization_id") == 0);
  CHECK(strcmp(out_details[1].value, "auth-1") == 0);

  /* Outputs are optional; a smaller store drops extra details. */
  CHECK_EQ_INT(td_polkit_parse_check_authorization_response(body, w.len, NULL,
                                                            NULL, NULL, 0, NULL),
               TD_OK);
  CHECK_EQ_INT(td_polkit_parse_check_authorization_response(
                   body, w.len, NULL, NULL, out_details, 1, &out_count),
               TD_OK);
  CHECK_EQ_INT((int)out_count, 1);
  CHECK_EQ_INT(td_polkit_parse_check_authorization_response(NULL, 0, NULL, NULL,
                                                            NULL, 0, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_check_authorization_response(body, 2, NULL,
                                                            NULL, NULL, 0, NULL),
               TD_ERR_IO);

  /* --- CancelCheckAuthorization (s) --- */
  CHECK_EQ_INT(td_polkit_build_cancel_check("cancel-9", body, sizeof(body), &len),
               TD_OK);
  char cancel_out[128];
  CHECK_EQ_INT(td_polkit_parse_cancel(body, len, cancel_out,
                                      sizeof(cancel_out)),
               TD_OK);
  CHECK(strcmp(cancel_out, "cancel-9") == 0);
  CHECK_EQ_INT(td_polkit_build_cancel_check(NULL, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_cancel_check("c", body, 2, &len), TD_ERR_IO);

  /* --- AuthenticationAgentResponse2 (ua{sv}s) --- */
  CHECK_EQ_INT(td_polkit_build_agent_response(1000, "cookie-1", body,
                                              sizeof(body), &len),
               TD_OK);
  uint32_t uid = 0;
  char cookie[128];
  CHECK_EQ_INT(td_polkit_parse_agent_response(body, len, &uid, cookie,
                                              sizeof(cookie)),
               TD_OK);
  CHECK_EQ_INT((int)uid, 1000);
  CHECK(strcmp(cookie, "cookie-1") == 0);
  /* Optional outputs. */
  CHECK_EQ_INT(td_polkit_parse_agent_response(body, len, NULL, NULL, 0), TD_OK);

  /* Agent response carrying boolean details. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_u32(&w, 1001);
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "polkit.dismissed");
  td_dbus_w_variant_header(&w, "b");
  td_dbus_w_bool(&w, 1);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "polkit.retains_authorization_after_challenge");
  td_dbus_w_variant_header(&w, "b");
  td_dbus_w_bool(&w, 0);
  td_dbus_w_array_close(&w, &mark);
  td_dbus_w_string(&w, "cookie-2");
  CHECK_EQ_INT(td_polkit_parse_agent_response(body, w.len, &uid, cookie,
                                              sizeof(cookie)),
               TD_OK);
  CHECK_EQ_INT((int)uid, 1001);
  CHECK(strcmp(cookie, "cookie-2") == 0);

  /* Unsupported detail type is rejected. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_u32(&w, 1);
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "x");
  td_dbus_w_variant_header(&w, "i");
  td_dbus_w_u32(&w, 5);
  td_dbus_w_array_close(&w, &mark);
  td_dbus_w_string(&w, "c");
  CHECK_EQ_INT(td_polkit_parse_agent_response(body, w.len, &uid, cookie,
                                              sizeof(cookie)),
               TD_ERR_IO);

  /* Errors. */
  CHECK_EQ_INT(td_polkit_build_agent_response(1, NULL, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_agent_response(1, "c", NULL, 0, &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_agent_response(1, "c", body, sizeof(body), NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_agent_response(1, "c", body, 2, &len),
               TD_ERR_IO);
  CHECK_EQ_INT(td_polkit_parse_agent_response(NULL, 0, &uid, cookie,
                                              sizeof(cookie)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_agent_response(body, 2, &uid, cookie,
                                              sizeof(cookie)),
               TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-polkit-authority: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-polkit-authority: ok\n");
  return 0;
}
