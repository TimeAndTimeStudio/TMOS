/* test-config-schema.c — typed values + per-module schema (phase M5). */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

/* A small sample schema (the shape a module would declare). */
static const td_config_field k_fields[] = {
    {"theme", TD_CFG_STR, "apps"},
    {"scale", TD_CFG_INT, "1"},
    {"animations", TD_CFG_BOOL, "false"},
    {"blur", TD_CFG_INT, "60"},
};
static const td_config_schema k_schema = {k_fields,
                                          sizeof(k_fields) / sizeof(k_fields[0])};

int main(void) {
  /* Integer parsing. */
  int n = 0;
  CHECK_EQ_INT(td_config_parse_int("42", &n), TD_OK);
  CHECK_EQ_INT(n, 42);
  CHECK_EQ_INT(td_config_parse_int("  -7\t", &n), TD_OK);
  CHECK_EQ_INT(n, -7);
  CHECK_EQ_INT(td_config_parse_int("0", &n), TD_OK);
  CHECK_EQ_INT(n, 0);
  CHECK_EQ_INT(td_config_parse_int("", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("  ", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("12x", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("1 2", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("0x10", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("9999999999", &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int(NULL, &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_int("1", NULL), TD_ERR_INVALID);
  /* INT_MIN / INT_MAX round-trip. */
  CHECK_EQ_INT(td_config_parse_int("-2147483648", &n), TD_OK);
  CHECK_EQ_INT(n, INT_MIN);
  CHECK_EQ_INT(td_config_parse_int("2147483647", &n), TD_OK);
  CHECK_EQ_INT(n, INT_MAX);

  /* Boolean parsing. */
  int b = -1;
  CHECK_EQ_INT(td_config_parse_bool("true", &b), TD_OK);
  CHECK_EQ_INT(b, 1);
  CHECK_EQ_INT(td_config_parse_bool("FALSE", &b), TD_OK);
  CHECK_EQ_INT(b, 0);
  CHECK_EQ_INT(td_config_parse_bool("yes", &b), TD_OK);
  CHECK_EQ_INT(b, 1);
  CHECK_EQ_INT(td_config_parse_bool("Off", &b), TD_OK);
  CHECK_EQ_INT(b, 0);
  CHECK_EQ_INT(td_config_parse_bool("1", &b), TD_OK);
  CHECK_EQ_INT(b, 1);
  CHECK_EQ_INT(td_config_parse_bool("0", &b), TD_OK);
  CHECK_EQ_INT(b, 0);
  CHECK_EQ_INT(td_config_parse_bool("  on  ", &b), TD_OK);
  CHECK_EQ_INT(b, 1);
  CHECK_EQ_INT(td_config_parse_bool("maybe", &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_bool("", &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_bool("true false", &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_bool(NULL, &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_parse_bool("true", NULL), TD_ERR_INVALID);

  /* Typed get/set round-trip. */
  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);
  CHECK_EQ_INT(td_config_set_int(cfg, "blur", 42), TD_OK);
  CHECK(strcmp(td_config_get(cfg, "blur"), "42") == 0);
  CHECK_EQ_INT(td_config_set_bool(cfg, "animations", 1), TD_OK);
  CHECK(strcmp(td_config_get(cfg, "animations"), "true") == 0);
  CHECK_EQ_INT(td_config_set_bool(cfg, "animations", 0), TD_OK);
  CHECK(strcmp(td_config_get(cfg, "animations"), "false") == 0);
  CHECK_EQ_INT(td_config_set_int(cfg, "neg", -5), TD_OK);
  CHECK(strcmp(td_config_get(cfg, "neg"), "-5") == 0);

  /* Typed reads with fallbacks. */
  int v = 0;
  CHECK_EQ_INT(td_config_get_int(cfg, "blur", 9, &v), TD_OK);
  CHECK_EQ_INT(v, 42);
  CHECK_EQ_INT(td_config_get_int(cfg, "missing", 9, &v), TD_OK);
  CHECK_EQ_INT(v, 9);
  /* An unparsable stored value also falls back (does not error). */
  CHECK_EQ_INT(td_config_set(cfg, "junk", "abc"), TD_OK);
  CHECK_EQ_INT(td_config_get_int(cfg, "junk", 7, &v), TD_OK);
  CHECK_EQ_INT(v, 7);
  CHECK_EQ_INT(td_config_get_bool(cfg, "animations", 1, &v), TD_OK);
  CHECK_EQ_INT(v, 0);
  CHECK_EQ_INT(td_config_get_bool(cfg, "missing", 1, &v), TD_OK);
  CHECK_EQ_INT(v, 1);
  CHECK_EQ_INT(td_config_get_bool(cfg, "junk", 1, &v), TD_OK);
  CHECK_EQ_INT(v, 1);
  CHECK_EQ_INT(td_config_get_int(cfg, "blur", 9, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_get_bool(cfg, "blur", 9, NULL), TD_ERR_INVALID);

  /* schema_defaults: fills only the unset keys. */
  size_t applied = 0;
  CHECK_EQ_INT(td_config_schema_defaults(cfg, &k_schema, &applied), TD_OK);
  CHECK_EQ_INT(applied, 2); /* theme, scale (blur/animation already set) */
  CHECK(strcmp(td_config_get(cfg, "theme"), "apps") == 0);
  CHECK(strcmp(td_config_get(cfg, "scale"), "1") == 0);
  CHECK(strcmp(td_config_get(cfg, "blur"), "42") == 0); /* user value kept */
  CHECK(strcmp(td_config_get(cfg, "animations"), "false") == 0);
  /* Idempotent: a second pass applies nothing. */
  CHECK_EQ_INT(td_config_schema_defaults(cfg, &k_schema, &applied), TD_OK);
  CHECK_EQ_INT(applied, 0);

  /* schema_validate: everything currently set matches its type. */
  const char *bad = (const char *)1;
  CHECK_EQ_INT(td_config_schema_validate(cfg, &k_schema, &bad), TD_OK);
  CHECK(bad == NULL);

  /* A wrong-typed value is reported. */
  CHECK_EQ_INT(td_config_set(cfg, "scale", "big"), TD_OK);
  CHECK_EQ_INT(td_config_schema_validate(cfg, &k_schema, &bad), TD_ERR_INVALID);
  CHECK(bad != NULL && strcmp(bad, "scale") == 0);
  /* bad_key may be NULL. */
  CHECK_EQ_INT(td_config_schema_validate(cfg, &k_schema, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_set(cfg, "scale", "2"), TD_OK);
  CHECK_EQ_INT(td_config_schema_validate(cfg, &k_schema, &bad), TD_OK);

  /* Validation. */
  CHECK_EQ_INT(td_config_schema_defaults(NULL, &k_schema, &applied),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_schema_defaults(cfg, NULL, &applied), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_schema_validate(cfg, NULL, &bad), TD_ERR_INVALID);
  /* An empty schema is legal and a no-op. */
  td_config_schema empty = {NULL, 0};
  CHECK_EQ_INT(td_config_schema_defaults(cfg, &empty, &applied), TD_OK);
  CHECK_EQ_INT(applied, 0);
  CHECK_EQ_INT(td_config_schema_validate(cfg, &empty, &bad), TD_OK);
  /* A schema with a NULL key is rejected. */
  td_config_field nullfield[] = {{NULL, TD_CFG_INT, "0"}};
  td_config_schema bad_schema = {nullfield, 1};
  CHECK_EQ_INT(td_config_schema_defaults(cfg, &bad_schema, &applied),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_schema_validate(cfg, &bad_schema, &bad),
               TD_ERR_INVALID);

  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-config-schema: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
