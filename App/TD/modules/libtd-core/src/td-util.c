/* td-util.c */
#include "td-util.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

char *td_strdup(const char *s) {
  if (s == NULL) {
    return NULL;
  }
  size_t n = strlen(s) + 1;
  char *out = malloc(n);
  if (out == NULL) {
    return NULL;
  }
  memcpy(out, s, n);
  return out;
}

size_t td_strlcpy(char *dst, const char *src, size_t n) {
  size_t len = (src != NULL) ? strlen(src) : 0;
  if (n > 0) {
    size_t copy = (len < n - 1) ? len : n - 1;
    if (src != NULL) {
      memcpy(dst, src, copy);
    }
    dst[copy] = '\0';
  }
  return len;
}

char *td_str_trim(char *s) {
  if (s == NULL) {
    return NULL;
  }
  while (*s != '\0' && isspace((unsigned char)*s)) {
    s++;
  }
  if (*s == '\0') {
    return s;
  }
  char *end = s + strlen(s) - 1;
  while (end > s && isspace((unsigned char)*end)) {
    *end-- = '\0';
  }
  return s;
}

int td_parse_bool(const char *s) {
  if (s == NULL) {
    return -1;
  }
  if (strcasecmp(s, "1") == 0 || strcasecmp(s, "true") == 0 ||
      strcasecmp(s, "yes") == 0 || strcasecmp(s, "on") == 0) {
    return 1;
  }
  if (strcasecmp(s, "0") == 0 || strcasecmp(s, "false") == 0 ||
      strcasecmp(s, "no") == 0 || strcasecmp(s, "off") == 0) {
    return 0;
  }
  return -1;
}

int td_parse_int(const char *s, long *out) {
  if (s == NULL || out == NULL) {
    return -1;
  }
  errno = 0;
  char *end = NULL;
  long v = strtol(s, &end, 10);
  if (errno != 0 || end == s) {
    return -1;
  }
  while (end != NULL && *end != '\0' && isspace((unsigned char)*end)) {
    end++;
  }
  if (end != NULL && *end != '\0') {
    return -1;
  }
  *out = v;
  return 0;
}

uint64_t td_now_ms(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return 0;
  }
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
