/* td-features.c — feature toggles from stored values (phase M5, plan §7).
 *
 * The shell/compositor read a handful of on/off switches from config at
 * start-up (animations, Overview blur, top-bar hidden, notifications).  This is
 * the pure registry of those toggles with the plan's defaults.  Pure and
 * testable.
 */
#include "td-config.h"

#include <stdlib.h>

#include "td-error.h"

static const char *const k_keys[TD_FEATURE_COUNT] = {
    [TD_FEATURE_ANIMATIONS] = "animations",
    [TD_FEATURE_OVERVIEW_BLUR] = "overview-blur",
    [TD_FEATURE_TOPBAR_HIDDEN] = "topbar-hidden",
    [TD_FEATURE_NOTIFICATIONS] = "notifications",
};

static const int k_defaults[TD_FEATURE_COUNT] = {
    [TD_FEATURE_ANIMATIONS] = 0,
    [TD_FEATURE_OVERVIEW_BLUR] = 1,
    [TD_FEATURE_TOPBAR_HIDDEN] = 1,
    [TD_FEATURE_NOTIFICATIONS] = 0,
};

const char *td_feature_key(td_feature f) {
  if (f < 0 || f >= TD_FEATURE_COUNT) {
    return NULL;
  }
  return k_keys[f];
}

int td_feature_default(td_feature f) {
  if (f < 0 || f >= TD_FEATURE_COUNT) {
    return -1;
  }
  return k_defaults[f];
}

struct td_features {
  unsigned char enabled[TD_FEATURE_COUNT];
};

td_features *td_features_create(void) {
  td_features *fs = calloc(1, sizeof(*fs));
  if (fs == NULL) {
    return NULL;
  }
  for (int i = 0; i < TD_FEATURE_COUNT; i++) {
    fs->enabled[i] = (unsigned char)k_defaults[i];
  }
  return fs;
}

void td_features_destroy(td_features *fs) { free(fs); }

int td_features_set(td_features *fs, td_feature f, int enabled) {
  if (fs == NULL || f < 0 || f >= TD_FEATURE_COUNT) {
    return TD_ERR_INVALID;
  }
  fs->enabled[f] = enabled ? 1u : 0u;
  return TD_OK;
}

int td_features_enabled(const td_features *fs, td_feature f) {
  if (fs == NULL || f < 0 || f >= TD_FEATURE_COUNT) {
    return -1;
  }
  return fs->enabled[f] ? 1 : 0;
}

int td_features_from_config(td_features *fs, const td_config *cfg) {
  if (fs == NULL) {
    return TD_ERR_INVALID;
  }
  if (cfg == NULL) {
    return TD_OK;
  }
  for (int i = 0; i < TD_FEATURE_COUNT; i++) {
    const char *v = td_config_get(cfg, k_keys[i]);
    if (v == NULL) {
      continue;
    }
    int enabled = 0;
    if (td_config_parse_bool(v, &enabled) == TD_OK) {
      fs->enabled[i] = (unsigned char)(enabled ? 1 : 0);
    }
  }
  return TD_OK;
}
