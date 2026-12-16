/* test-features.c — feature toggles (phase M5, plan §7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  /* Keys + defaults. */
  CHECK(strcmp(td_feature_key(TD_FEATURE_ANIMATIONS), "animations") == 0);
  CHECK(strcmp(td_feature_key(TD_FEATURE_OVERVIEW_BLUR), "overview-blur") == 0);
  CHECK(strcmp(td_feature_key(TD_FEATURE_TOPBAR_HIDDEN), "topbar-hidden") == 0);
  CHECK(strcmp(td_feature_key(TD_FEATURE_NOTIFICATIONS), "notifications") == 0);
  CHECK(td_feature_key(TD_FEATURE_COUNT) == NULL);
  CHECK(td_feature_key((td_feature)-1) == NULL);
  CHECK_EQ_INT(td_feature_default(TD_FEATURE_ANIMATIONS), 0);
  CHECK_EQ_INT(td_feature_default(TD_FEATURE_OVERVIEW_BLUR), 1);
  CHECK_EQ_INT(td_feature_default(TD_FEATURE_TOPBAR_HIDDEN), 1);
  CHECK_EQ_INT(td_feature_default(TD_FEATURE_NOTIFICATIONS), 0);
  CHECK_EQ_INT(td_feature_default(TD_FEATURE_COUNT), -1);

  /* Default registry. */
  td_features *fs = td_features_create();
  CHECK(fs != NULL);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_ANIMATIONS), 0);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_OVERVIEW_BLUR), 1);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_TOPBAR_HIDDEN), 1);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_NOTIFICATIONS), 0);

  /* Set. */
  CHECK_EQ_INT(td_features_set(fs, TD_FEATURE_ANIMATIONS, 1), TD_OK);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_ANIMATIONS), 1);
  CHECK_EQ_INT(td_features_set(fs, TD_FEATURE_OVERVIEW_BLUR, 0), TD_OK);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_OVERVIEW_BLUR), 0);

  /* Validation. */
  CHECK_EQ_INT(td_features_set(NULL, TD_FEATURE_ANIMATIONS, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_features_set(fs, TD_FEATURE_COUNT, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_features_enabled(NULL, TD_FEATURE_ANIMATIONS), -1);
  CHECK_EQ_INT(td_features_enabled(fs, TD_FEATURE_COUNT), -1);
  td_features_destroy(NULL); /* NULL-safe */

  /* From config. */
  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);
  td_features *fs2 = td_features_create();
  CHECK(fs2 != NULL);
  CHECK_EQ_INT(td_features_from_config(fs2, cfg), TD_OK); /* empty -> defaults */
  CHECK_EQ_INT(td_features_enabled(fs2, TD_FEATURE_OVERVIEW_BLUR), 1);
  CHECK_EQ_INT(td_config_set(cfg, "animations", "true"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "overview-blur", "false"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "notifications", "junk"), TD_OK);
  CHECK_EQ_INT(td_features_from_config(fs2, cfg), TD_OK);
  CHECK_EQ_INT(td_features_enabled(fs2, TD_FEATURE_ANIMATIONS), 1);
  CHECK_EQ_INT(td_features_enabled(fs2, TD_FEATURE_OVERVIEW_BLUR), 0);
  /* An unparsable value keeps the default. */
  CHECK_EQ_INT(td_features_enabled(fs2, TD_FEATURE_NOTIFICATIONS), 0);
  /* An untouched feature keeps its default. */
  CHECK_EQ_INT(td_features_enabled(fs2, TD_FEATURE_TOPBAR_HIDDEN), 1);
  CHECK_EQ_INT(td_features_from_config(fs2, NULL), TD_OK); /* no-op */
  CHECK_EQ_INT(td_features_from_config(NULL, cfg), TD_ERR_INVALID);

  td_features_destroy(fs2);
  td_features_destroy(fs);
  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-features: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
