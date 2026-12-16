/* test-vt.c — pure VT tty-name parser + invalid-arg guards. */
#include "test.h"
#include "td-error.h"
#include "td-vt.h"

int main(void) {
  /* valid numbered ttys */
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty1"), 1);
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty3"), 3);
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty63"), 63);
  CHECK_EQ_INT(td_vt_parse_number("tty7"), 7); /* bare name accepted */
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty12"), 12);

  /* not numbered VTs */
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty"), 0);
  CHECK_EQ_INT(td_vt_parse_number("tty"), 0);
  CHECK_EQ_INT(td_vt_parse_number("/dev/ttyS0"), 0); /* serial, not a VT */
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty0"), 0);  /* 0 is not a VT number */
  CHECK_EQ_INT(td_vt_parse_number("/dev/tty999"), 0);
  CHECK_EQ_INT(td_vt_parse_number("/dev/null"), 0);
  CHECK_EQ_INT(td_vt_parse_number(""), 0);
  CHECK_EQ_INT(td_vt_parse_number(NULL), 0);

  /* guards on the hardware path with a bad fd */
  CHECK(td_vt_set_mode(-1, TD_VT_MODE_GRAPHICS) < 0);
  CHECK(td_vt_set_mode(0, 42) < 0); /* invalid mode */
  CHECK(td_vt_get_mode(-1) < 0);
  CHECK(td_vt_activate(-1, 1) < 0);
  CHECK(td_vt_activate(0, 0) < 0);
  CHECK(td_vt_wait_active(-1, 1, 0) < 0);
  CHECK(td_vt_open_query(-1) < 0);
  CHECK(td_vt_open(NULL) < 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-vt: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-vt: ok\n");
  return 0;
}
