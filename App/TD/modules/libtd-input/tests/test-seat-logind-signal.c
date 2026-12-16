/* test-seat-logind-signal.c — logind signals dispatched into the seat machine. */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-seat-logind.h"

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

static size_t build_session_signal(unsigned char *buf, size_t cap,
                                   const char *member) {
  return build_signal(buf, cap, "/org/freedesktop/login1/session/_32",
                      "org.freedesktop.login1.Session", member, NULL, NULL, 0);
}

static void send_signal(int fd, const unsigned char *sig, size_t n) {
  CHECK(write(fd, sig, n) == (ssize_t)n);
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

  td_seat seat;
  td_seat_init(&seat, 7, "seat0");
  CHECK_EQ_INT(td_seat_acquire(&seat), TD_OK);
  CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);

  int handled = -1;

  /* PrepareForSleep(true) pauses; PrepareForSleep(false) resumes. */
  {
    unsigned char sig[512];
    send_signal(sv[1], sig, build_sleep_signal(sig, sizeof(sig), 1));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 1);
    CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
    CHECK_EQ_INT(seat.pauses, 1);
  }
  {
    unsigned char sig[512];
    send_signal(sv[1], sig, build_sleep_signal(sig, sizeof(sig), 0));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 1);
    CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);
    CHECK_EQ_INT(seat.resumes, 1);
  }

  /* Session.Lock / Unlock map to pause / resume. */
  {
    unsigned char sig[512];
    send_signal(sv[1], sig, build_session_signal(sig, sizeof(sig), "Lock"));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 1);
    CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
  }
  {
    unsigned char sig[512];
    send_signal(sv[1], sig, build_session_signal(sig, sizeof(sig), "Unlock"));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 1);
    CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);
  }

  /* A repeated sleep signal while paused is handled but does not double-count. */
  {
    unsigned char sig[512];
    send_signal(sv[1], sig, build_sleep_signal(sig, sizeof(sig), 1));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
    uint64_t before = seat.pauses;
    send_signal(sv[1], sig, build_sleep_signal(sig, sizeof(sig), 1));
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 1);
    CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
    CHECK_EQ_INT(seat.pauses, (long)before);
  }

  /* Unknown signals are ignored (handled = 0, no state change). */
  {
    unsigned char sig[512];
    size_t n = build_signal(sig, sizeof(sig), "/x", "org.example.Other",
                            "Something", NULL, NULL, 0);
    send_signal(sv[1], sig, n);
    CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 1000, &handled), TD_OK);
    CHECK_EQ_INT(handled, 0);
    CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
  }

  /* NULL guards. */
  CHECK_EQ_INT(td_seat_logind_pump(NULL, &conn, 100, &handled), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_logind_pump(&seat, NULL, 100, &handled), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_logind_pump(&seat, &conn, 100, NULL), TD_ERR_INVALID);

  td_dbus_disconnect(&conn);
  close(sv[1]);

  if (g_failures != 0) {
    fprintf(stderr, "test-seat-logind-signal: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-seat-logind-signal: ok\n");
  return 0;
}