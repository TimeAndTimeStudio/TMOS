/* test-tmt-scrollback.c — scrollback history + selection extraction. */
#include "test.h"
#include "td-tmt-test-util.h"

int main(void) {
  char out[65536];
  int status = -1;

  /* Five lines on a 3-row screen: "one" and "two" scroll into history. */
  char *h1[] = {"td-tmt", "--vt-history", "10", "3",
                "one\r\ntwo\r\nthree\r\nfour\r\nfive", NULL};
  CHECK_EQ_INT(tmt_run(h1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "history=2\n") != NULL);
  CHECK(strstr(out, "h0=one\n") != NULL);
  CHECK(strstr(out, "h1=two\n") != NULL);
  CHECK(strstr(out, "h2=") == NULL);

  /* Alternate-screen scrolling is not recorded. */
  char *h2[] = {"td-tmt", "--vt-history", "10", "3",
                "\x1b[?1049h"
                "one\r\ntwo\r\nthree\r\nfour\r\nfive", NULL};
  CHECK_EQ_INT(tmt_run(h2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "history=0\n") != NULL);

  /* Same-row selection, inclusive columns 1..3 of "abcdef" -> "bcd". */
  char *s1[] = {"td-tmt", "--vt-select", "10", "3", "0", "1", "0", "3",
                "abcdef", NULL};
  CHECK_EQ_INT(tmt_run(s1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "chars=3\n") != NULL);
  CHECK(strstr(out, "sel-begin\nbcd\nsel-end\n") != NULL);

  /* Reversed multi-row selection: (1,1) -> (0,1) yields "bc\nde". */
  char *s2[] = {"td-tmt", "--vt-select", "10", "3", "1", "1", "0", "1",
                "abc\r\ndef", NULL};
  CHECK_EQ_INT(tmt_run(s2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "chars=5\n") != NULL);
  CHECK(strstr(out, "sel-begin\nbc\nde\nsel-end\n") != NULL);

  /* Trailing blanks are trimmed per row: "ab  \r\ncd  " -> "ab\ncd". */
  char *s3[] = {"td-tmt", "--vt-select", "10", "3", "0", "0", "1", "4",
                "ab  \r\ncd  ", NULL};
  CHECK_EQ_INT(tmt_run(s3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "chars=5\n") != NULL);
  CHECK(strstr(out, "sel-begin\nab\ncd\nsel-end\n") != NULL);

  /* Wide glyph selection keeps its three UTF-8 bytes. */
  char *s4[] = {"td-tmt", "--vt-select", "10", "2", "0", "0", "0", "3",
                "a\xe7\x95\x8c" "b", NULL};
  CHECK_EQ_INT(tmt_run(s4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "chars=5\n") != NULL);
  CHECK(strstr(out, "sel-begin\na\xe7\x95\x8c" "b\nsel-end\n") != NULL);

  /* Out-of-range selection and bad coordinates fail. */
  char *s5[] = {"td-tmt", "--vt-select", "10", "3", "0", "0", "9", "1", "x",
                NULL};
  CHECK_EQ_INT(tmt_run(s5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *s6[] = {"td-tmt", "--vt-select", "10", "3", "-1", "0", "0", "1", "x",
                NULL};
  CHECK_EQ_INT(tmt_run(s6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmt-scrollback: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmt-scrollback: ok\n");
  return 0;
}
