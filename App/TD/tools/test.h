/* test.h — tiny test harness for TD module tests. */
#ifndef TD_TEST_H
#define TD_TEST_H

#include <stdio.h>

static int g_failures = 0;

#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
      g_failures++;                                                      \
    }                                                                    \
  } while (0)

#define CHECK_EQ_INT(a, b)                                               \
  do {                                                                   \
    long _a = (long)(a), _b = (long)(b);                                 \
    if (_a != _b) {                                                      \
      fprintf(stderr, "FAIL %s:%d: %s (%ld) != %s (%ld)\n", __FILE__,    \
              __LINE__, #a, _a, #b, _b);                                 \
      g_failures++;                                                      \
    }                                                                    \
  } while (0)

#endif /* TD_TEST_H */
