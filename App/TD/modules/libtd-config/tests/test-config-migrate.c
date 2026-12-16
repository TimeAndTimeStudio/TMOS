/* test-config-migrate.c — schema version + migration (phase M5). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

static int g_step_calls;
static int g_fail_next;

/* v0 -> v1: rename a and b; also counts calls. */
static int mig_v0_v1(td_config *cfg, void *user) {
  g_step_calls++;
  if (g_fail_next) {
    return TD_ERR_INVALID;
  }
  (void)cfg;
  (void)user;
  return TD_OK;
}

/* v1 -> v2: a rename set. */
static const td_config_rename k_renames[] = {
    {"old-theme", "theme"},
    {"old-scale", "scale"},
};
static const td_config_rename_set k_rename_set = {
    k_renames, sizeof(k_renames) / sizeof(k_renames[0])};

static int mig_v1_v2(td_config *cfg, void *user) {
  (void)user;
  g_step_calls++;
  return td_config_apply_renames(cfg, (void *)&k_rename_set);
}

int main(void) {
  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);

  /* Version defaults to 0 when unset/unparsable. */
  CHECK_EQ_INT(td_config_get_version(cfg), 0);
  CHECK(td_config_get(cfg, TD_CONFIG_KEY_VERSION) == NULL);
  CHECK_EQ_INT(td_config_set(cfg, TD_CONFIG_KEY_VERSION, "junk"), TD_OK);
  CHECK_EQ_INT(td_config_get_version(cfg), 0); /* unparsable -> 0 */
  CHECK_EQ_INT(td_config_set_version(cfg, 3), TD_OK);
  CHECK_EQ_INT(td_config_get_version(cfg), 3);
  CHECK_EQ_INT(td_config_set_version(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_set_version(cfg, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_get_version(NULL), 0);

  /* A two-step migration (0 -> 1 -> 2) runs every step and bumps the version. */
  CHECK_EQ_INT(td_config_set_version(cfg, 0), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "old-theme", "apps"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "old-scale", "2"), TD_OK);
  const td_config_migration migs[] = {
      {0, mig_v0_v1, NULL},
      {1, mig_v1_v2, NULL},
  };
  g_step_calls = 0;
  g_fail_next = 0;
  CHECK_EQ_INT(
      td_config_migrate(cfg, 2, migs, sizeof(migs) / sizeof(migs[0])), TD_OK);
  CHECK_EQ_INT(g_step_calls, 2);
  CHECK_EQ_INT(td_config_get_version(cfg), 2);
  /* Renames applied: values preserved under the new keys, old keys gone. */
  CHECK(strcmp(td_config_get(cfg, "theme"), "apps") == 0);
  CHECK(strcmp(td_config_get(cfg, "scale"), "2") == 0);
  CHECK(td_config_get(cfg, "old-theme") == NULL);
  CHECK(td_config_get(cfg, "old-scale") == NULL);

  /* Already at target: a no-op. */
  g_step_calls = 0;
  CHECK_EQ_INT(td_config_migrate(cfg, 2, migs, 2), TD_OK);
  CHECK_EQ_INT(g_step_calls, 0);

  /* Downgrade is rejected. */
  CHECK_EQ_INT(td_config_migrate(cfg, 1, migs, 2), TD_ERR_INVALID);

  /* No path to the target (version 2, target 3, no step from 2). */
  CHECK_EQ_INT(td_config_migrate(cfg, 3, migs, 2), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_config_get_version(cfg), 2); /* unchanged */

  /* A failing step leaves the store at the previous version (atomicity). */
  CHECK_EQ_INT(td_config_set_version(cfg, 0), TD_OK);
  g_step_calls = 0;
  g_fail_next = 1;
  CHECK_EQ_INT(td_config_migrate(cfg, 2, migs, 2), TD_ERR_INVALID);
  CHECK_EQ_INT(g_step_calls, 1); /* stopped at the failing step */
  CHECK_EQ_INT(td_config_get_version(cfg), 0);
  g_fail_next = 0;

  /* Rename helper: a missing source key is skipped; a NULL key is rejected. */
  td_config *c2 = td_config_new("td-shell");
  CHECK(c2 != NULL);
  CHECK_EQ_INT(td_config_set(c2, "old-theme", "dark"), TD_OK);
  CHECK_EQ_INT(td_config_apply_renames(c2, (void *)&k_rename_set), TD_OK);
  CHECK(strcmp(td_config_get(c2, "theme"), "dark") == 0);
  CHECK(td_config_get(c2, "old-theme") == NULL);
  CHECK(td_config_get(c2, "scale") == NULL);
  CHECK_EQ_INT(td_config_apply_renames(c2, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_apply_renames(NULL, (void *)&k_rename_set),
               TD_ERR_INVALID);
  td_config_rename bad_renames[] = {{"x", NULL}};
  td_config_rename_set bad_set = {bad_renames, 1};
  CHECK_EQ_INT(td_config_apply_renames(c2, (void *)&bad_set), TD_ERR_INVALID);

  /* Validation of the migrate entry point. */
  CHECK_EQ_INT(td_config_migrate(NULL, 1, migs, 2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_migrate(cfg, -1, migs, 2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_migrate(cfg, 1, NULL, 1), TD_ERR_INVALID);

  td_config_free(c2);
  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-config-migrate: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
