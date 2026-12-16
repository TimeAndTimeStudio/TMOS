/* td-util.h — small C helpers shared by TD modules. */
#ifndef TD_UTIL_H
#define TD_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* strdup with a defined failure mode (returns NULL on OOM / NULL input). */
char *td_strdup(const char *s);

/* Copy src into dst (size n), always NUL-terminating when n > 0.
 * Returns the number of bytes it tried to write (like strlcpy). */
size_t td_strlcpy(char *dst, const char *src, size_t n);

/* Trim leading/trailing ASCII whitespace in place; returns `s`. */
char *td_str_trim(char *s);

/* "1|true|yes|on" -> 1, "0|false|no|off" -> 0, otherwise -1. */
int td_parse_bool(const char *s);

/* Parse a base-10 int; returns 0 on success and stores into *out. */
int td_parse_int(const char *s, long *out);

/* Monotonic milliseconds (CLOCK_MONOTONIC). */
uint64_t td_now_ms(void);

#endif /* TD_UTIL_H */
