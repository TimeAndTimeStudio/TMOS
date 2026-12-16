/* test-dbus-msg.c — D-Bus wire marshaller round-trip and structure fixtures.
 *
 * Reference messages follow the D-Bus specification (little-endian).  The
 * "Hello" call is the first message any client sends to the bus daemon; the
 * method-return fixture exercises REPLY_SERIAL + a "u" body, which is the shape
 * logind uses for its replies.
 */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

static uint32_t rd32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void patch32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v & 0xffu);
  p[1] = (unsigned char)((v >> 8) & 0xffu);
  p[2] = (unsigned char)((v >> 16) & 0xffu);
  p[3] = (unsigned char)((v >> 24) & 0xffu);
}

int main(void) {
  /* --- build the canonical "Hello" method call --- */
  unsigned char buf[512];
  size_t n = 0;
  const char *path = "/org/freedesktop/DBus";
  const char *iface = "org.freedesktop.DBus";
  const char *member = "Hello";
  const char *dest = "org.freedesktop.DBus";

  int rc = td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, 42, path, iface, member,
                                 dest, NULL, NULL, 0, buf, sizeof(buf), &n);
  CHECK_EQ_INT(rc, 0);
  CHECK(n % 8 == 0);

  /* fixed header layout */
  CHECK_EQ_INT(buf[0], 'l');      /* little-endian */
  CHECK_EQ_INT(buf[1], 1);        /* METHOD_CALL */
  CHECK_EQ_INT(buf[2], 0);        /* no flags */
  CHECK_EQ_INT(buf[3], 1);        /* protocol version */
  CHECK_EQ_INT(rd32(buf + 4), 0); /* empty body */
  CHECK_EQ_INT(rd32(buf + 8), 42);/* serial */

  /* first header field starts at offset 16: PATH (1), variant "o" */
  CHECK_EQ_INT(buf[16], TD_DBUS_FIELD_PATH);
  CHECK_EQ_INT(buf[17], 1); /* signature length */
  CHECK_EQ_INT(buf[18], 'o');
  CHECK_EQ_INT(rd32(buf + 20), (uint32_t)strlen(path));
  CHECK(memcmp(buf + 24, path, strlen(path)) == 0);

  /* --- parse it back --- */
  {
    td_dbus_message m;
    CHECK_EQ_INT(td_dbus_parse_message(buf, n, &m), 0);
    CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
    CHECK_EQ_INT(m.version, 1);
    CHECK_EQ_INT(m.serial, 42);
    CHECK_EQ_INT(m.body_len, 0);
    CHECK(strcmp(m.path, path) == 0);
    CHECK(strcmp(m.interface, iface) == 0);
    CHECK(strcmp(m.member, member) == 0);
    CHECK(strcmp(m.destination, dest) == 0);
    CHECK_EQ_INT(m.signature[0], '\0');
    CHECK_EQ_INT(m.has_reply_serial, 0);
    CHECK(m.body_offset <= n);
  }

  /* --- method call with a "s" body (e.g. TakeControl/session id) --- */
  {
    td_dbus_writer bw;
    unsigned char body[64];
    td_dbus_writer_init(&bw, body, sizeof(body));
    CHECK_EQ_INT(td_dbus_w_string(&bw, "seat0"), 0);
    CHECK_EQ_INT(bw.len, 4u + 5u + 1u); /* u32 len + bytes + NUL */

    unsigned char mbuf[512];
    size_t mn = 0;
    CHECK_EQ_INT(td_dbus_build_message(
                     TD_DBUS_METHOD_CALL, 0, 7, "/org/freedesktop/login1",
                     "org.freedesktop.login1.Manager", "TakeControl", NULL, "s",
                     body, bw.len, mbuf, sizeof(mbuf), &mn),
                 0);

    td_dbus_message m;
    CHECK_EQ_INT(td_dbus_parse_message(mbuf, mn, &m), 0);
    CHECK(strcmp(m.signature, "s") == 0);
    CHECK_EQ_INT(m.body_len, bw.len);
    CHECK_EQ_INT(m.body_offset + m.body_len, mn);

    td_dbus_reader br;
    td_dbus_reader_init(&br, mbuf + m.body_offset, m.body_len);
    char seat[32];
    CHECK_EQ_INT(td_dbus_r_string(&br, seat, sizeof(seat)), 0);
    CHECK(strcmp(seat, "seat0") == 0);
  }

  /* --- method return with REPLY_SERIAL + "u" body (crafted with the writer) --- */
  {
    unsigned char rbuf[256];
    td_dbus_writer w;
    td_dbus_writer_init(&w, rbuf, sizeof(rbuf));
    CHECK_EQ_INT(td_dbus_w_byte(&w, 'l'), 0);
    CHECK_EQ_INT(td_dbus_w_byte(&w, TD_DBUS_METHOD_RETURN), 0);
    CHECK_EQ_INT(td_dbus_w_byte(&w, 0), 0);
    CHECK_EQ_INT(td_dbus_w_byte(&w, 1), 0);
    CHECK_EQ_INT(td_dbus_w_u32(&w, 4), 0);  /* body length */
    CHECK_EQ_INT(td_dbus_w_u32(&w, 7), 0);  /* serial */
    CHECK_EQ_INT(td_dbus_w_u32(&w, 0), 0);  /* fields length (patch) */
    CHECK_EQ_INT(td_dbus_w_align(&w, 8), 0);

    size_t fstart = w.len;
    CHECK_EQ_INT(td_dbus_w_align(&w, 8), 0);
    CHECK_EQ_INT(td_dbus_w_byte(&w, TD_DBUS_FIELD_REPLY_SERIAL), 0);
    CHECK_EQ_INT(td_dbus_w_signature(&w, "u"), 0);
    CHECK_EQ_INT(td_dbus_w_u32(&w, 42), 0);

    CHECK_EQ_INT(td_dbus_w_align(&w, 8), 0);
    CHECK_EQ_INT(td_dbus_w_byte(&w, TD_DBUS_FIELD_SIGNATURE), 0);
    CHECK_EQ_INT(td_dbus_w_signature(&w, "g"), 0);
    CHECK_EQ_INT(td_dbus_w_signature(&w, "u"), 0);

    patch32(rbuf + 12, (uint32_t)(w.len - fstart));
    CHECK_EQ_INT(td_dbus_w_align(&w, 8), 0);
    CHECK_EQ_INT(td_dbus_w_u32(&w, 1), 0); /* body: one u32 */

    td_dbus_message m;
    CHECK_EQ_INT(td_dbus_parse_message(rbuf, w.len, &m), 0);
    CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
    CHECK_EQ_INT(m.serial, 7);
    CHECK_EQ_INT(m.has_reply_serial, 1);
    CHECK_EQ_INT(m.reply_serial, 42);
    CHECK(strcmp(m.signature, "u") == 0);
    CHECK_EQ_INT(m.body_len, 4);

    td_dbus_reader br;
    td_dbus_reader_init(&br, rbuf + m.body_offset, m.body_len);
    uint32_t v = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&br, &v), 0);
    CHECK_EQ_INT(v, 1);
  }

  /* --- alignment of scalar types --- */
  {
    unsigned char a[64];
    td_dbus_writer w;
    td_dbus_writer_init(&w, a, sizeof(a));
    CHECK_EQ_INT(td_dbus_w_byte(&w, 0xAA), 0); /* pos 1 */
    CHECK_EQ_INT(td_dbus_w_u32(&w, 0x11223344), 0); /* pad to 4, pos 8 */
    CHECK_EQ_INT(w.len, 8u);
    CHECK_EQ_INT(rd32(a + 4), 0x11223344u);
    CHECK_EQ_INT(td_dbus_w_align(&w, 0), TD_ERR_INVALID);
    CHECK_EQ_INT(td_dbus_w_align(&w, 3), TD_ERR_INVALID);
  }

  /* --- sender field: the bus fills it when forwarding a call --- */
  {
    unsigned char sbuf[512];
    size_t sn = 0;
    CHECK_EQ_INT(td_dbus_build_message_from(
                     TD_DBUS_METHOD_CALL, 0, 43, ":1.42", path, iface, member,
                     dest, NULL, NULL, 0, sbuf, sizeof(sbuf), &sn),
                 TD_OK);
    td_dbus_message m;
    CHECK_EQ_INT(td_dbus_parse_message(sbuf, sn, &m), 0);
    CHECK(strcmp(m.sender, ":1.42") == 0);
    CHECK(strcmp(m.destination, dest) == 0);
    CHECK_EQ_INT(td_dbus_build_message_from(TD_DBUS_METHOD_CALL, 0, 1, NULL,
                                            path, iface, member, dest, NULL,
                                            NULL, 0, sbuf, sizeof(sbuf), &sn),
                 TD_ERR_INVALID);
  }

  /* --- negative cases --- */
  {
    td_dbus_message m;
    CHECK(td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, 1, NULL, NULL, NULL,
                                NULL, NULL, NULL, 0, NULL, 16, &n) != 0);
    CHECK(td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, 1, path, iface, member,
                                dest, NULL, NULL, 0, buf, 8, &n) != 0);
    CHECK(td_dbus_build_message(99, 0, 1, path, iface, member, dest, NULL, NULL,
                                0, buf, sizeof(buf), &n) != 0);
    CHECK(td_dbus_parse_message(buf, 5, &m) != 0);
    CHECK(td_dbus_parse_message(NULL, 16, &m) != 0);
    CHECK(td_dbus_parse_message(buf, n, NULL) != 0);

    unsigned char be[32];
    memset(be, 0, sizeof(be));
    be[0] = 'B'; /* big-endian unsupported */
    CHECK(td_dbus_parse_message(be, sizeof(be), &m) != 0);

    char s[4];
    td_dbus_reader r;
    td_dbus_reader_init(&r, "abc", 3);
    CHECK_EQ_INT(td_dbus_r_string(&r, s, 0), TD_ERR_INVALID);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-dbus-msg: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-dbus-msg: ok\n");
  return 0;
}