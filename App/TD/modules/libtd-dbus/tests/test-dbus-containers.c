/* test-dbus-containers.c — array / dict-entry / struct / variant marshalling. */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

static void test_array_u32(void) {
  unsigned char buf[128];
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, sizeof(buf));

  td_dbus_array_mark m;
  CHECK_EQ_INT(td_dbus_w_array_open(&w, 'u', &m), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(&w, 10), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(&w, 20), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(&w, 30), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &m), TD_OK);

  /* 3 elements * 4 bytes = 12. */
  uint32_t len = 0;
  memcpy(&len, buf + m.len_off, 4);
  CHECK_EQ_INT(len, 12);
  CHECK_EQ_INT(w.len, m.data_off + 12);

  td_dbus_reader r;
  td_dbus_reader_init(&r, buf, w.len);
  size_t end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, 'u', &end), TD_OK);
  uint32_t sum = 0;
  while (r.pos < end) {
    uint32_t v = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&r, &v), TD_OK);
    sum += v;
  }
  CHECK_EQ_INT(sum, 60);
  CHECK_EQ_INT(r.pos, end);
}

static void test_array_strings(void) {
  unsigned char buf[128];
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, sizeof(buf));
  td_dbus_array_mark m;
  CHECK_EQ_INT(td_dbus_w_array_open(&w, 's', &m), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "alpha"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "beta"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &m), TD_OK);

  td_dbus_reader r;
  td_dbus_reader_init(&r, buf, w.len);
  size_t end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, 's', &end), TD_OK);
  char a[16], b[16];
  CHECK_EQ_INT(td_dbus_r_string(&r, a, sizeof(a)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, b, sizeof(b)), TD_OK);
  CHECK(strcmp(a, "alpha") == 0);
  CHECK(strcmp(b, "beta") == 0);
  CHECK_EQ_INT(r.pos, end);
}

static void test_dict_a_sv(void) {
  unsigned char buf[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, sizeof(buf));
  td_dbus_array_mark m;
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &m), TD_OK);
  {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&w, "key.one"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&w, "value-one"), TD_OK);
  }
  {
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&w, "key.two"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&w, "u"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&w, 7), TD_OK);
  }
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &m), TD_OK);

  td_dbus_reader r;
  td_dbus_reader_init(&r, buf, w.len);
  size_t end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &end), TD_OK);

  char key[32], sig[8], val[32];
  /* entry 1: string */
  CHECK_EQ_INT(td_dbus_r_dict_entry_begin(&r), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, key, sizeof(key)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK(strcmp(key, "key.one") == 0);
  CHECK(strcmp(sig, "s") == 0);
  CHECK_EQ_INT(td_dbus_r_string(&r, val, sizeof(val)), TD_OK);
  CHECK(strcmp(val, "value-one") == 0);

  /* entry 2: uint32 */
  uint32_t num = 0;
  CHECK_EQ_INT(td_dbus_r_dict_entry_begin(&r), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, key, sizeof(key)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK(strcmp(key, "key.two") == 0);
  CHECK(strcmp(sig, "u") == 0);
  CHECK_EQ_INT(td_dbus_r_u32(&r, &num), TD_OK);
  CHECK_EQ_INT(num, 7);
  CHECK_EQ_INT(r.pos, end);
}

static void test_struct(void) {
  unsigned char buf[128];
  td_dbus_writer w;
  td_dbus_writer_init(&w, buf, sizeof(buf));
  CHECK_EQ_INT(td_dbus_w_struct_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "id"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_u32(&w, 1000), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "seat0"), TD_OK);

  td_dbus_reader r;
  td_dbus_reader_init(&r, buf, w.len);
  CHECK_EQ_INT(td_dbus_r_struct_begin(&r), TD_OK);
  char id[16], seat[16];
  uint32_t uid = 0;
  CHECK_EQ_INT(td_dbus_r_string(&r, id, sizeof(id)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_u32(&r, &uid), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, seat, sizeof(seat)), TD_OK);
  CHECK(strcmp(id, "id") == 0);
  CHECK_EQ_INT(uid, 1000);
  CHECK(strcmp(seat, "seat0") == 0);
}

static void test_reply_envelope(void) {
  /* Build a METHOD_RETURN carrying "s" -> "yes" and parse it back. */
  unsigned char body[64];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&bw, "yes"), TD_OK);

  unsigned char msg[256];
  size_t mn = 0;
  CHECK_EQ_INT(td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 5, 42, ":1.1",
                                   NULL, "s", body, bw.len, msg, sizeof(msg),
                                   &mn),
               TD_OK);

  td_dbus_message m;
  CHECK_EQ_INT(td_dbus_parse_message(msg, mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT(m.has_reply_serial, 1);
  CHECK_EQ_INT(m.reply_serial, 42);
  CHECK(strcmp(m.destination, ":1.1") == 0);
  CHECK(strcmp(m.signature, "s") == 0);

  td_dbus_reader br;
  td_dbus_reader_init(&br, msg + m.body_offset, m.body_len);
  char val[16];
  CHECK_EQ_INT(td_dbus_r_string(&br, val, sizeof(val)), TD_OK);
  CHECK(strcmp(val, "yes") == 0);
}

static void test_alignment_sizes(void) {
  CHECK_EQ_INT(td_dbus_type_alignment('y'), 1);
  CHECK_EQ_INT(td_dbus_type_alignment('g'), 1);
  CHECK_EQ_INT(td_dbus_type_alignment('v'), 1);
  CHECK_EQ_INT(td_dbus_type_alignment('n'), 2);
  CHECK_EQ_INT(td_dbus_type_alignment('q'), 2);
  CHECK_EQ_INT(td_dbus_type_alignment('b'), 4);
  CHECK_EQ_INT(td_dbus_type_alignment('u'), 4);
  CHECK_EQ_INT(td_dbus_type_alignment('s'), 4);
  CHECK_EQ_INT(td_dbus_type_alignment('a'), 4);
  CHECK_EQ_INT(td_dbus_type_alignment('x'), 8);
  CHECK_EQ_INT(td_dbus_type_alignment('t'), 8);
  CHECK_EQ_INT(td_dbus_type_alignment('('), 8);
  CHECK_EQ_INT(td_dbus_type_alignment('z'), 0);
}

int main(void) {
  test_array_u32();
  test_array_strings();
  test_dict_a_sv();
  test_struct();
  test_reply_envelope();
  test_alignment_sizes();

  if (g_failures != 0) {
    fprintf(stderr, "test-dbus-containers: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-dbus-containers: ok\n");
  return 0;
}