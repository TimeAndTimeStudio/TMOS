/* test-logind.c — logind Manager calls against a socketpair mock bus.
 *
 * The mock bus pre-serves "OK <guid>" for the client handshake, then for each
 * call it has a reply pre-queued with the expected REPLY_SERIAL.  This
 * exercises the whole path: envelope build -> send -> reply framing ->
 * signature dispatch -> payload parse, without a real daemon.
 */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

static void drain_until(int fd, const char *needle) {
  char buf[512];
  size_t o = 0;
  size_t nl = strlen(needle);
  while (o < sizeof(buf)) {
    ssize_t r = read(fd, buf + o, 1);
    if (r <= 0) {
      return;
    }
    o++;
    /* The auth stream starts with a NUL byte, so compare bytes rather than
     * treating the buffer as a C string. */
    if (o >= nl && memcmp(buf + o - nl, needle, nl) == 0) {
      return;
    }
  }
}

/* Build a METHOD_RETURN with the given body and pre-queue it on `fd`. */
static int queue_reply(int fd, uint32_t reply_serial, const char *sig,
                       const void *body, size_t body_len) {
  unsigned char msg[2048];
  size_t mn = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, reply_serial,
                               NULL, NULL, sig, body, body_len, msg,
                               sizeof(msg), &mn);
  if (rc != TD_OK) {
    return rc;
  }
  return write(fd, msg, mn) == (ssize_t)mn ? TD_OK : TD_ERR_IO;
}

static int queue_string_reply(int fd, uint32_t reply_serial, const char *val) {
  unsigned char body[64];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, val) != TD_OK) {
    return TD_ERR_IO;
  }
  return queue_reply(fd, reply_serial, "s", body, bw.len);
}

/* Read one message from the mock server side and return the member name. */
static int read_call_member(int fd, char *out, size_t cap) {
  td_dbus_conn srv;
  td_dbus_conn_init(&srv, fd);
  unsigned char msg[1024];
  size_t n = 0;
  int rc = td_dbus_recv(&srv, msg, sizeof(msg), &n, 1000);
  if (rc != TD_OK) {
    return rc;
  }
  td_dbus_message m;
  rc = td_dbus_parse_message(msg, n, &m);
  if (rc != TD_OK) {
    return rc;
  }
  if (strcmp(m.member, "CanSuspend") != 0 &&
      strcmp(m.member, "CanPowerOff") != 0 &&
      strcmp(m.member, "ListSessions") != 0) {
    return TD_ERR_IO;
  }
  snprintf(out, cap, "%s", m.member);
  if (strcmp(m.destination, TD_LOGIND_SERVICE) != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static void build_sessions_body(unsigned char *buf, size_t cap, size_t *len) {
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, cap);
  td_dbus_array_mark m;
  (void)td_dbus_w_array_open(&w, '(', &m);
  (void)td_dbus_w_struct_begin(&w);
  (void)td_dbus_w_string(&w, "c1");
  (void)td_dbus_w_u32(&w, 1000);
  (void)td_dbus_w_string(&w, "alice");
  (void)td_dbus_w_string(&w, "seat0");
  (void)td_dbus_w_string(&w, "/org/freedesktop/login1/session/c1");

  (void)td_dbus_w_struct_begin(&w);
  (void)td_dbus_w_string(&w, "c2");
  (void)td_dbus_w_u32(&w, 1001);
  (void)td_dbus_w_string(&w, "bob");
  (void)td_dbus_w_string(&w, "seat1");
  (void)td_dbus_w_string(&w, "/org/freedesktop/login1/session/c2");
  (void)td_dbus_w_array_close(&w, &m);
  *len = w.len;
}

int main(void) {
  /* --- pure parse test: a(susso) body with two sessions --- */
  {
    unsigned char body[512];
    size_t blen = 0;
    build_sessions_body(body, sizeof(body), &blen);

    td_logind_session s[4];
    size_t count = 0;
    CHECK_EQ_INT(td_logind_parse_sessions(body, blen, s, 4, &count), TD_OK);
    CHECK_EQ_INT(count, 2);
    CHECK(strcmp(s[0].id, "c1") == 0);
    CHECK_EQ_INT(s[0].uid, 1000);
    CHECK(strcmp(s[0].user, "alice") == 0);
    CHECK(strcmp(s[0].seat, "seat0") == 0);
    CHECK(strcmp(s[0].path, "/org/freedesktop/login1/session/c1") == 0);
    CHECK(strcmp(s[1].id, "c2") == 0);
    CHECK_EQ_INT(s[1].uid, 1001);
    CHECK(strcmp(s[1].seat, "seat1") == 0);

    /* Too-small result buffer is an error, not a silent truncation. */
    td_logind_session tiny[1];
    size_t c2 = 0;
    CHECK_EQ_INT(td_logind_parse_sessions(body, blen, tiny, 1, &c2),
                 TD_ERR_IO);

    /* Truncated body is rejected. */
    size_t c3 = 0;
    CHECK_EQ_INT(td_logind_parse_sessions(body, blen - 4, s, 4, &c3),
                 TD_ERR_IO);
    CHECK_EQ_INT(td_logind_parse_sessions(NULL, blen, s, 4, &c3),
                 TD_ERR_INVALID);
  }

  /* --- live path over a socketpair mock bus --- */
  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[1], ok, strlen(ok)) == (ssize_t)strlen(ok));

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);
  CHECK_EQ_INT(td_dbus_authenticate(&conn), TD_OK);
  drain_until(sv[1], "BEGIN\r\n");

  /* Each call below consumes the next serial (1, 2, 3, ...).  The reply is
   * pre-queued with that serial, then the call is read back from the peer. */
  struct {
    uint32_t serial;
    const char *member;
    const char *answer;
    td_logind_can expect;
  } cases[] = {
      {1, "CanSuspend", "yes", TD_LOGIND_YES},
      {2, "CanPowerOff", "no", TD_LOGIND_NO},
      {3, "CanSuspend", "na", TD_LOGIND_NA},
      {4, "CanSuspend", "challenge", TD_LOGIND_CHALLENGE},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    CHECK_EQ_INT(queue_string_reply(sv[1], cases[i].serial, cases[i].answer),
                 TD_OK);
    td_logind_can got = TD_LOGIND_NO;
    if (strcmp(cases[i].member, "CanPowerOff") == 0) {
      CHECK_EQ_INT(td_logind_can_poweroff(&conn, &got), TD_OK);
    } else {
      CHECK_EQ_INT(td_logind_can_suspend(&conn, &got), TD_OK);
    }
    CHECK_EQ_INT(got, cases[i].expect);

    char member[64];
    CHECK_EQ_INT(read_call_member(sv[1], member, sizeof(member)), TD_OK);
    CHECK(strcmp(member, cases[i].member) == 0);
  }

  /* --- ListSessions over the mock bus (serial 5) --- */
  {
    unsigned char body[512];
    size_t blen = 0;
    build_sessions_body(body, sizeof(body), &blen);
    CHECK_EQ_INT(queue_reply(sv[1], 5, "a(susso)", body, blen), TD_OK);

    td_logind_session s[4];
    size_t count = 0;
    CHECK_EQ_INT(td_logind_list_sessions(&conn, s, 4, &count), TD_OK);
    CHECK_EQ_INT(count, 2);
    CHECK(strcmp(s[0].id, "c1") == 0);
    CHECK(strcmp(s[1].user, "bob") == 0);

    char member[64];
    CHECK_EQ_INT(read_call_member(sv[1], member, sizeof(member)), TD_OK);
    CHECK(strcmp(member, "ListSessions") == 0);
  }

  td_dbus_disconnect(&conn);
  close(sv[1]);

  if (g_failures != 0) {
    fprintf(stderr, "test-logind: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-logind: ok\n");
  return 0;
}