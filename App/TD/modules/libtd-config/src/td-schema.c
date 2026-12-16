/* td-schema.c — typed config values + per-module schema (phase M5, plan §7).
 *
 * Built on the raw key/value store in td-config.c: typed integers/booleans and
 * a small per-module schema (known keys, their type and default).  The schema
 * seeds missing defaults and validates the stored values.  Pure and testable.
 */
#include "td-config.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static int ascii_ieq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    int ca = (unsigned char)*a;
    int cb = (unsigned char)*b;
    if (ca >= 'A' && ca <= 'Z') {
      ca += 'a' - 'A';
    }
    if (cb >= 'A' && cb <= 'Z') {
      cb += 'a' - 'A';
    }
    if (ca != cb) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static const char *skip_blanks(const char *s) {
  while (*s == ' ' || *s == '\t') {
    s++;
  }
  return s;
}

int td_config_parse_int(const char *s, int *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  s = skip_blanks(s);
  if (*s == '\0') {
    return TD_ERR_INVALID;
  }
  errno = 0;
  char *end = NULL;
  long v = strtol(s, &end, 10);
  if (errno != 0 || end == s) {
    return TD_ERR_INVALID;
  }
  end = (char *)skip_blanks(end);
  if (*end != '\0') {
    return TD_ERR_INVALID;
  }
  if (v < INT_MIN || v > INT_MAX) {
    return TD_ERR_INVALID;
  }
  *out = (int)v;
  return TD_OK;
}

int td_config_parse_bool(const char *s, int *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  s = skip_blanks(s);
  /* Trim a trailing run of blanks into a small buffer. */
  char tok[16];
  size_t n = 0;
  while (s[n] != '\0' && s[n] != ' ' && s[n] != '\t') {
    if (n + 1 >= sizeof(tok)) {
      return TD_ERR_INVALID;
    }
    tok[n] = s[n];
    n++;
  }
  tok[n] = '\0';
  const char *rest = skip_blanks(s + n);
  if (*rest != '\0' || n == 0) {
    return TD_ERR_INVALID;
  }
  if (ascii_ieq(tok, "true") || ascii_ieq(tok, "yes") || ascii_ieq(tok, "on") ||
      strcmp(tok, "1") == 0) {
    *out = 1;
    return TD_OK;
  }
  if (ascii_ieq(tok, "false") || ascii_ieq(tok, "no") ||
      ascii_ieq(tok, "off") || strcmp(tok, "0") == 0) {
    *out = 0;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

int td_config_get_int(const td_config *cfg, const char *key, int fallback,
                      int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = td_config_get(cfg, key);
  int parsed = 0;
  if (v != NULL && td_config_parse_int(v, &parsed) == TD_OK) {
    *out = parsed;
  } else {
    *out = fallback;
  }
  return TD_OK;
}

int td_config_get_bool(const td_config *cfg, const char *key, int fallback,
                       int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = td_config_get(cfg, key);
  int parsed = 0;
  if (v != NULL && td_config_parse_bool(v, &parsed) == TD_OK) {
    *out = parsed;
  } else {
    *out = fallback;
  }
  return TD_OK;
}

int td_config_set_int(td_config *cfg, const char *key, int value) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%d", value);
  return td_config_set(cfg, key, buf);
}

int td_config_set_bool(td_config *cfg, const char *key, int value) {
  return td_config_set(cfg, key, value ? "true" : "false");
}

int td_config_schema_defaults(td_config *cfg, const td_config_schema *schema,
                              size_t *out_applied) {
  if (cfg == NULL || schema == NULL ||
      (schema->count > 0 && schema->fields == NULL)) {
    return TD_ERR_INVALID;
  }
  size_t applied = 0;
  for (size_t i = 0; i < schema->count; i++) {
    const td_config_field *f = &schema->fields[i];
    if (f->key == NULL) {
      return TD_ERR_INVALID;
    }
    if (td_config_get(cfg, f->key) != NULL) {
      continue; /* already set by the user */
    }
    if (td_config_set(cfg, f->key, f->def != NULL ? f->def : "") != TD_OK) {
      return TD_ERR_NOMEM;
    }
    applied++;
  }
  if (out_applied != NULL) {
    *out_applied = applied;
  }
  return TD_OK;
}

int td_config_schema_validate(const td_config *cfg,
                              const td_config_schema *schema,
                              const char **bad_key) {
  if (schema == NULL || (schema->count > 0 && schema->fields == NULL)) {
    return TD_ERR_INVALID;
  }
  if (bad_key != NULL) {
    *bad_key = NULL;
  }
  for (size_t i = 0; i < schema->count; i++) {
    const td_config_field *f = &schema->fields[i];
    if (f->key == NULL) {
      return TD_ERR_INVALID;
    }
    const char *v = td_config_get(cfg, f->key);
    if (v == NULL) {
      continue; /* unset is allowed; defaults fill it in */
    }
    int ok = 1;
    if (f->type == TD_CFG_INT) {
      int tmp = 0;
      ok = td_config_parse_int(v, &tmp) == TD_OK;
    } else if (f->type == TD_CFG_BOOL) {
      int tmp = 0;
      ok = td_config_parse_bool(v, &tmp) == TD_OK;
    }
    if (!ok) {
      if (bad_key != NULL) {
        *bad_key = f->key;
      }
      return TD_ERR_INVALID;
    }
  }
  return TD_OK;
}
