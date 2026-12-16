/* test-polkit.c — org.freedesktop.PolicyKit1 authentication-agent codec. */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

int main(void) {
  /* BeginAuthentication(ssa{ss}s) round-trip. */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.td.mount"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "Authentication is required to mount"),
               TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "dialog-password"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "uid"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "1000"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "reason"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "mount"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "cookie-42"), TD_OK);

  td_polkit_auth_request req;
  CHECK_EQ_INT(td_polkit_parse_begin(body, w.len, &req), TD_OK);
  CHECK(strcmp(req.action_id, "org.td.mount") == 0);
  CHECK(strcmp(req.message, "Authentication is required to mount") == 0);
  CHECK(strcmp(req.icon_name, "dialog-password") == 0);
  CHECK(strcmp(req.cookie, "cookie-42") == 0);
  CHECK_EQ_INT((int)req.details_count, 2);
  CHECK(strcmp(req.details[0].key, "uid") == 0);
  CHECK(strcmp(req.details[0].value, "1000") == 0);
  CHECK(strcmp(req.details[1].key, "reason") == 0);
  CHECK(strcmp(req.details[1].value, "mount") == 0);

  /* Empty details dict is valid. */
  td_dbus_writer w2;
  td_dbus_writer_init(&w2, body, sizeof(body));
  td_dbus_w_string(&w2, "org.td.x");
  td_dbus_w_string(&w2, "msg");
  td_dbus_w_string(&w2, "");
  td_dbus_w_array_open(&w2, '{', &mark);
  td_dbus_w_array_close(&w2, &mark);
  td_dbus_w_string(&w2, "c0");
  CHECK_EQ_INT(td_polkit_parse_begin(body, w2.len, &req), TD_OK);
  CHECK(strcmp(req.action_id, "org.td.x") == 0);
  CHECK_EQ_INT((int)req.details_count, 0);
  CHECK(strcmp(req.cookie, "c0") == 0);

  /* Malformed / NULL. */
  CHECK_EQ_INT(td_polkit_parse_begin(body, 2, &req), TD_ERR_IO);
  CHECK_EQ_INT(td_polkit_parse_begin(NULL, 0, &req), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_begin(body, w.len, NULL), TD_ERR_INVALID);

  /* CancelAuthentication(s). */
  unsigned char cbody[256];
  td_dbus_writer cw;
  td_dbus_writer_init(&cw, cbody, sizeof(cbody));
  CHECK_EQ_INT(td_dbus_w_string(&cw, "cookie-42"), TD_OK);
  char cookie[TD_DBUS_NAME_MAX];
  CHECK_EQ_INT(td_polkit_parse_cancel(cbody, cw.len, cookie, sizeof(cookie)),
               TD_OK);
  CHECK(strcmp(cookie, "cookie-42") == 0);
  CHECK_EQ_INT(td_polkit_parse_cancel(NULL, 0, cookie, sizeof(cookie)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_cancel(cbody, cw.len, NULL, 0), TD_ERR_INVALID);

  /* RegisterAuthenticationAgent((sa{sv})ss) build + parse round-trip. */
  unsigned char rbody[512];
  size_t rn = 0;
  CHECK_EQ_INT(td_polkit_build_register("c1", "en_US.UTF-8",
                                        "/org/td/Agent", rbody, sizeof(rbody),
                                        &rn),
               TD_OK);
  char kind[64];
  char sid[64];
  char loc[64];
  char path[64];
  CHECK_EQ_INT(td_polkit_parse_register(rbody, rn, kind, sizeof(kind), sid,
                                        sizeof(sid), loc, sizeof(loc), path,
                                        sizeof(path)),
               TD_OK);
  CHECK(strcmp(kind, "unix-session") == 0);
  CHECK(strcmp(sid, "c1") == 0);
  CHECK(strcmp(loc, "en_US.UTF-8") == 0);
  CHECK(strcmp(path, "/org/td/Agent") == 0);
  /* NULL outputs are allowed (just validate the body). */
  CHECK_EQ_INT(td_polkit_parse_register(rbody, rn, NULL, 0, NULL, 0, NULL, 0,
                                        NULL, 0),
               TD_OK);
  /* A too-small output is truncated, not an error. */
  char tiny[4];
  CHECK_EQ_INT(td_polkit_parse_register(rbody, rn, tiny, sizeof(tiny), NULL, 0,
                                        NULL, 0, NULL, 0),
               TD_OK);
  CHECK(strcmp(tiny, "uni") == 0);

  /* Build/validate errors. */
  CHECK_EQ_INT(td_polkit_build_register(NULL, "l", "/p", rbody, sizeof(rbody),
                                        &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_register("c", NULL, "/p", rbody, sizeof(rbody),
                                        &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_register("c", "l", NULL, rbody, sizeof(rbody),
                                        &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_register("c", "l", "/p", NULL, 0, &rn),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_build_register("c", "l", "/p", rbody, sizeof(rbody),
                                        NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_register(NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL,
                                        0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_parse_register(rbody, 2, NULL, 0, NULL, 0, NULL, 0,
                                        NULL, 0),
               TD_ERR_IO);

  if (g_failures != 0) {
    fprintf(stderr, "test-polkit: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
