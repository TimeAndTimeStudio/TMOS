/* test-util.c — libtd-core string / number helpers. */
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-util.h"

int main(void) {
  /* strdup */
  char *d = td_strdup("hello");
  CHECK(d != NULL && strcmp(d, "hello") == 0);
  free(d);
  CHECK(td_strdup(NULL) == NULL);

  /* strlcpy truncation always NUL-terminates */
  char buf[4];
  size_t n = td_strlcpy(buf, "abcdef", sizeof(buf));
  CHECK_EQ_INT(n, 6);
  CHECK(strcmp(buf, "abc") == 0);

  /* trim */
  char t[] = "  spaced  ";
  char *tr = td_str_trim(t);
  CHECK(strcmp(tr, "spaced") == 0);

  /* parse_bool */
  CHECK_EQ_INT(td_parse_bool("yes"), 1);
  CHECK_EQ_INT(td_parse_bool("TRUE"), 1);
  CHECK_EQ_INT(td_parse_bool("off"), 0);
  CHECK_EQ_INT(td_parse_bool("nope"), -1);

  /* parse_int */
  long v = 0;
  CHECK_EQ_INT(td_parse_int(" 42 ", &v), 0);
  CHECK_EQ_INT(v, 42);
  CHECK_EQ_INT(td_parse_int("4x", &v), -1);
  CHECK_EQ_INT(td_parse_int("", &v), -1);

  /* monotonic clock does not go backwards */
  uint64_t a = td_now_ms();
  uint64_t b = td_now_ms();
  CHECK(b >= a);

  if (g_failures != 0) {
    fprintf(stderr, "test-util: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-util: ok\n");
  return 0;
}
