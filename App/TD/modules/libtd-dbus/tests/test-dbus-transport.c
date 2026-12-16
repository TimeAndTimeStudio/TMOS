/* test-dbus-transport.c — address parsing, EXTERNAL auth, and message framing
 * over a socketpair (a mock bus peer, no daemon needed).
 *
 * The expected handshake follows the D-Bus spec: the client sends a single NUL
 * byte, then "AUTH EXTERNAL <hex-uid>\r\n"; the server replies "OK <guid>\r\n";
 * the client sends "BEGIN\r\n" and the byte stream becomes messages.
 */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

static int read_full(int fd, void *buf, size_t n) {
  unsigned char *p = (unsigned char *)buf;
  size_t off = 0;
  while (off < n) {
    ssize_t r = read(fd, p + off, n - off);
    if (r <= 0) {
      return -1;
    }
    off += (size_t)r;
  }
  return 0;
}

static void patch32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v & 0xffu);
  p[1] = (unsigned char)((v >> 8) & 0xffu);
  p[2] = (unsigned char)((v >> 16) & 0xffu);
  p[3] = (unsigned char)((v >> 24) & 0xffu);
}

/* Build a METHOD_RETURN carrying the string "td" and REPLY_SERIAL=reply_to. */
static size_t build_reply(unsigned char *buf, size_t cap, uint32_t reply_to) {
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, cap);
  (void)td_dbus_w_byte(&w, 'l');
  (void)td_dbus_w_byte(&w, TD_DBUS_METHOD_RETURN);
  (void)td_dbus_w_byte(&w, 0);
  (void)td_dbus_w_byte(&w, 1);
  (void)td_dbus_w_u32(&w, 7); /* body: u32 len + "td" + NUL */
  (void)td_dbus_w_u32(&w, 99);
  (void)td_dbus_w_u32(&w, 0); /* fields length (patch) */
  (void)td_dbus_w_align(&w, 8);

  size_t fstart = w.len;
  (void)td_dbus_w_align(&w, 8);
  (void)td_dbus_w_byte(&w, TD_DBUS_FIELD_REPLY_SERIAL);
  (void)td_dbus_w_signature(&w, "u");
  (void)td_dbus_w_u32(&w, reply_to);

  (void)td_dbus_w_align(&w, 8);
  (void)td_dbus_w_byte(&w, TD_DBUS_FIELD_SIGNATURE);
  (void)td_dbus_w_signature(&w, "g");
  (void)td_dbus_w_signature(&w, "s");

  patch32(buf + 12, (uint32_t)(w.len - fstart));
  (void)td_dbus_w_align(&w, 8);
  (void)td_dbus_w_string(&w, "td");
  return w.len;
}

int main(void) {
  /* --- address parsing --- */
  {
    int abs_sock = -1;
    char out[TD_DBUS_ADDR_MAX];
    CHECK_EQ_INT(td_dbus_parse_address(
                     "unix:path=/run/dbus/system_bus_socket", &abs_sock, out,
                     sizeof(out)),
                 TD_OK);
    CHECK_EQ_INT(abs_sock, 0);
    CHECK(strcmp(out, "/run/dbus/system_bus_socket") == 0);

    CHECK_EQ_INT(td_dbus_parse_address("unix:abstract=/tmp/dbus-test",
                                       &abs_sock, out, sizeof(out)),
                 TD_OK);
    CHECK_EQ_INT(abs_sock, 1);
    CHECK(strcmp(out, "/tmp/dbus-test") == 0);

    CHECK_EQ_INT(td_dbus_parse_address("unix:path=/tmp/a%20b", &abs_sock, out,
                                       sizeof(out)),
                 TD_OK);
    CHECK_EQ_INT(abs_sock, 0);
    CHECK(strcmp(out, "/tmp/a b") == 0);

    CHECK(td_dbus_parse_address("tcp:host=localhost,port=1", &abs_sock, out,
                                sizeof(out)) != TD_OK);
    CHECK(td_dbus_parse_address(NULL, &abs_sock, out, sizeof(out)) ==
          TD_ERR_INVALID);
    CHECK(td_dbus_parse_address("unix:path=/x", NULL, out, sizeof(out)) ==
          TD_ERR_INVALID);
  }

  /* --- socketpair mock bus --- */
  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);

  /* Server pre-sends OK so the client handshake can complete synchronously. */
  const char *ok = "OK 0123456789abcdef\r\n";
  CHECK(write(sv[1], ok, strlen(ok)) == (ssize_t)strlen(ok));

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);
  CHECK_EQ_INT(conn.fd, sv[0]);
  CHECK_EQ_INT(conn.next_serial, 1);

  CHECK_EQ_INT(td_dbus_authenticate(&conn), TD_OK);
  CHECK_EQ_INT(conn.authenticated, 1);
  CHECK(strcmp(conn.guid, "0123456789abcdef") == 0);

  /* The client must have sent NUL + AUTH EXTERNAL <hex uid> + BEGIN. */
  {
    char uid[32];
    snprintf(uid, sizeof(uid), "%lu", (unsigned long)getuid());
    char hex[2 * sizeof(uid) + 1];
    size_t h = 0;
    for (const char *p = uid; *p != '\0'; p++) {
      h += (size_t)snprintf(hex + h, sizeof(hex) - h, "%02x",
                            (unsigned char)*p);
    }
    unsigned char expect[256];
    size_t el = 0;
    expect[el++] = 0; /* leading NUL */
    int n = snprintf((char *)expect + el, sizeof(expect) - el,
                     "AUTH EXTERNAL %s\r\n", hex);
    CHECK(n > 0);
    el += (size_t)n;
    memcpy(expect + el, "BEGIN\r\n", 7);
    el += 7;

    unsigned char got[256];
    CHECK_EQ_INT(read_full(sv[1], got, el), 0);
    CHECK(memcmp(got, expect, el) == 0);
  }

  /* --- send a Hello method call and read it on the peer --- */
  unsigned char msg[256];
  size_t mn = 0;
  uint32_t serial = td_dbus_next_serial(&conn);
  CHECK_EQ_INT(serial, 1);
  CHECK_EQ_INT(td_dbus_build_message(
                   TD_DBUS_METHOD_CALL, 0, serial, "/org/freedesktop/DBus",
                   "org.freedesktop.DBus", "Hello", "org.freedesktop.DBus",
                   NULL, NULL, 0, msg, sizeof(msg), &mn),
               TD_OK);
  CHECK_EQ_INT(td_dbus_send(&conn, msg, mn), TD_OK);
  {
    unsigned char peer[256];
    CHECK_EQ_INT(read_full(sv[1], peer, mn), 0);
    CHECK(memcmp(peer, msg, mn) == 0);
  }

  /* --- peer replies; framing reads exactly one message --- */
  {
    unsigned char reply[256];
    size_t rl = build_reply(reply, sizeof(reply), serial);
    CHECK(write(sv[1], reply, rl) == (ssize_t)rl);

    unsigned char got[512];
    size_t gn = 0;
    CHECK_EQ_INT(td_dbus_recv(&conn, got, sizeof(got), &gn, 1000), TD_OK);
    CHECK_EQ_INT(gn, rl);

    td_dbus_message m;
    CHECK_EQ_INT(td_dbus_parse_message(got, gn, &m), TD_OK);
    CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
    CHECK_EQ_INT(m.has_reply_serial, 1);
    CHECK_EQ_INT(m.reply_serial, serial);
    CHECK(strcmp(m.signature, "s") == 0);

    td_dbus_reader br;
    td_dbus_reader_init(&br, got + m.body_offset, m.body_len);
    char text[8];
    CHECK_EQ_INT(td_dbus_r_string(&br, text, sizeof(text)), TD_OK);
    CHECK(strcmp(text, "td") == 0);
  }

  /* --- recv rejects a too-small buffer before touching the stream --- */
  {
    unsigned char tiny[8];
    size_t n = 0;
    CHECK_EQ_INT(td_dbus_recv(&conn, tiny, sizeof(tiny), &n, 100),
                 TD_ERR_INVALID);
  }

  /* --- serial never returns 0, even when wrapping --- */
  conn.next_serial = 0xFFFFFFFFu;
  CHECK_EQ_INT(td_dbus_next_serial(&conn), 0xFFFFFFFFu);
  CHECK_EQ_INT(conn.next_serial, 1);
  conn.next_serial = 1;

  /* --- EOF on the peer is an error, not a hang --- */
  close(sv[1]);
  {
    unsigned char got[64];
    size_t n = 0;
    CHECK_EQ_INT(td_dbus_recv(&conn, got, sizeof(got), &n, 500), TD_ERR_IO);
  }

  td_dbus_disconnect(&conn);
  CHECK_EQ_INT(conn.fd, -1);
  CHECK_EQ_INT(conn.authenticated, 0);

  /* --- connecting to a missing socket path fails cleanly --- */
  {
    td_dbus_conn bad;
    CHECK(td_dbus_connect("unix:path=/tmp/td-no-such-bus-9271", &bad) != TD_OK);
    CHECK(td_dbus_connect(NULL, &bad) == TD_ERR_INVALID);
  }

  /* --- default addresses are always non-NULL --- */
  CHECK(td_dbus_default_system_address() != NULL);
  CHECK(td_dbus_default_session_address() != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-dbus-transport: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-dbus-transport: ok\n");
  return 0;
}