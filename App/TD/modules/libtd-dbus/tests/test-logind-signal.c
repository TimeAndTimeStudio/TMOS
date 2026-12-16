/* test-logind-signal.c — AddMatch subscription and logind signal decoding. */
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
    if (o >= nl && memcmp(buf + o - nl, needle, nl) == 0) {
      return;
    }
  }
}

static int queue_empty_reply(int fd, uint32_t reply_serial) {
  unsigned char msg[256];
  size_t mn = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, reply_serial,
                               NULL, NULL, NULL, NULL, 0, msg, sizeof(msg),
                               &mn);
  if (rc != TD_OK) {
    return rc;
  }
  return write(fd, msg, mn) == (ssize_t)mn ? TD_OK : TD_ERR_IO;
}

/* Read an AddMatch call and copy its rule body into `out`. */
static int read_add_match(int fd, char *out, size_t cap) {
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
  if (strcmp(m.member, "AddMatch") != 0 || strcmp(m.signature, "s") != 0) {
    return TD_ERR_IO;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, msg + m.body_offset, m.body_len);
  return td_dbus_r_string(&r, out, cap);
}

static size_t build_signal(unsigned char *buf, size_t cap, const char *path,
                           const char *iface, const char *member,
                           const char *sig, const void *body,
                           size_t body_len) {
  size_t n = 0;
  (void)td_dbus_build_message(TD_DBUS_SIGNAL, 0, 0xABCDu, path, iface, member,
                              NULL, sig, body, body_len, buf, cap, &n);
  return n;
}

static size_t build_sleep_signal(unsigned char *buf, size_t cap, int sleeping) {
  unsigned char body[8];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  (void)td_dbus_w_bool(&bw, sleeping);
  return build_signal(buf, cap, "/org/freedesktop/login1",
                      "org.freedesktop.login1.Manager", "PrepareForSleep", "b",
                      body, bw.len);
}

int main(void) {
  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[1], ok, strlen(ok)) == (ssize_t)strlen(ok));

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);
  CHECK_EQ_INT(td_dbus_authenticate(&conn), TD_OK);
  drain_until(sv[1], "BEGIN\r\n");

  /* --- subscribe: three AddMatch calls (serials 1..3) --- */
  CHECK_EQ_INT(queue_empty_reply(sv[1], 1), TD_OK);
  CHECK_EQ_INT(queue_empty_reply(sv[1], 2), TD_OK);
  CHECK_EQ_INT(queue_empty_reply(sv[1], 3), TD_OK);
  CHECK_EQ_INT(td_logind_subscribe(&conn), TD_OK);
  {
    char rule[256];
    CHECK_EQ_INT(read_add_match(sv[1], rule, sizeof(rule)), TD_OK);
    CHECK(strstr(rule, "PrepareForSleep") != NULL);
    CHECK_EQ_INT(read_add_match(sv[1], rule, sizeof(rule)), TD_OK);
    CHECK(strstr(rule, "Member='Lock'") != NULL ||
          strstr(rule, "member='Lock'") != NULL);
    CHECK_EQ_INT(read_add_match(sv[1], rule, sizeof(rule)), TD_OK);
    CHECK(strstr(rule, "Member='Unlock'") != NULL ||
          strstr(rule, "member='Unlock'") != NULL);
  }

  /* --- decode signals --- */
  {
    unsigned char sig[512];
    size_t n = build_sleep_signal(sig, sizeof(sig), 1);
    CHECK(write(sv[1], sig, n) == (ssize_t)n);
    td_logind_signal s;
    CHECK_EQ_INT(td_logind_next_signal(&conn, &s, 1000), TD_OK);
    CHECK_EQ_INT(s.kind, TD_LOGIND_SIG_PREPARE_FOR_SLEEP);
    CHECK_EQ_INT(s.boolean, 1);
    CHECK(strcmp(s.member, "PrepareForSleep") == 0);
  }
  {
    unsigned char sig[512];
    size_t n = build_sleep_signal(sig, sizeof(sig), 0);
    CHECK(write(sv[1], sig, n) == (ssize_t)n);
    td_logind_signal s;
    CHECK_EQ_INT(td_logind_next_signal(&conn, &s, 1000), TD_OK);
    CHECK_EQ_INT(s.kind, TD_LOGIND_SIG_PREPARE_FOR_SLEEP);
    CHECK_EQ_INT(s.boolean, 0);
  }
  {
    unsigned char sig[512];
    size_t n = build_signal(sig, sizeof(sig),
                            "/org/freedesktop/login1/session/_32",
                            "org.freedesktop.login1.Session", "Lock", NULL, NULL,
                            0);
    CHECK(write(sv[1], sig, n) == (ssize_t)n);
    td_logind_signal s;
    CHECK_EQ_INT(td_logind_next_signal(&conn, &s, 1000), TD_OK);
    CHECK_EQ_INT(s.kind, TD_LOGIND_SIG_SESSION_LOCK);
  }
  {
    unsigned char sig[512];
    size_t n = build_signal(sig, sizeof(sig),
                            "/org/freedesktop/login1/session/_32",
                            "org.freedesktop.login1.Session", "Unlock", NULL,
                            NULL, 0);
    CHECK(write(sv[1], sig, n) == (ssize_t)n);
    td_logind_signal s;
    CHECK_EQ_INT(td_logind_next_signal(&conn, &s, 1000), TD_OK);
    CHECK_EQ_INT(s.kind, TD_LOGIND_SIG_SESSION_UNLOCK);
  }
  {
    unsigned char sig[512];
    size_t n = build_signal(sig, sizeof(sig), "/x", "org.example.Other",
                            "Something", NULL, NULL, 0);
    CHECK(write(sv[1], sig, n) == (ssize_t)n);
    td_logind_signal s;
    CHECK_EQ_INT(td_logind_next_signal(&conn, &s, 1000), TD_OK);
    CHECK_EQ_INT(s.kind, TD_LOGIND_SIG_NONE);
  }

  /* --- NULL guards --- */
  td_logind_signal s;
  CHECK_EQ_INT(td_logind_next_signal(NULL, &s, 100), TD_ERR_INVALID);
  CHECK_EQ_INT(td_logind_next_signal(&conn, NULL, 100), TD_ERR_INVALID);

  td_dbus_disconnect(&conn);
  close(sv[1]);

  if (g_failures != 0) {
    fprintf(stderr, "test-logind-signal: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-logind-signal: ok\n");
  return 0;
}