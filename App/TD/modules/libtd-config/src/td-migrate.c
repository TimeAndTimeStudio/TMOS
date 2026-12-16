/* td-migrate.c — schema version + migration (phase M5, plan §7).
 *
 * The store records its schema version in the reserved key `config-version`.
 * When the format changes, an ordered list of migration steps rewrites the old
 * values in place.  A step is only committed (and the version bumped) when it
 * succeeds, so a failed migration leaves the store recoverable.  Pure and
 * testable.
 */
#include "td-config.h"

#include <stdlib.h>

#include "td-core.h"
#include "td-error.h"

int td_config_get_version(const td_config *cfg) {
  if (cfg == NULL) {
    return 0;
  }
  const char *v = td_config_get(cfg, TD_CONFIG_KEY_VERSION);
  int parsed = 0;
  if (v == NULL || td_config_parse_int(v, &parsed) != TD_OK || parsed < 0) {
    return 0;
  }
  return parsed;
}

int td_config_set_version(td_config *cfg, int version) {
  if (cfg == NULL || version < 0) {
    return TD_ERR_INVALID;
  }
  return td_config_set_int(cfg, TD_CONFIG_KEY_VERSION, version);
}

int td_config_migrate(td_config *cfg, int target_version,
                      const td_config_migration *migs, size_t count) {
  if (cfg == NULL || target_version < 0 || (count > 0 && migs == NULL)) {
    return TD_ERR_INVALID;
  }
  int v = td_config_get_version(cfg);
  if (v > target_version) {
    return TD_ERR_INVALID; /* a downgrade has no migration path */
  }
  while (v < target_version) {
    const td_config_migration *step = NULL;
    for (size_t i = 0; i < count; i++) {
      if (migs[i].from_version == v) {
        step = &migs[i];
        break;
      }
    }
    if (step == NULL || step->apply == NULL) {
      return TD_ERR_NOTFOUND; /* no path to the target */
    }
    if (step->apply(cfg, step->user) != TD_OK) {
      return TD_ERR_INVALID; /* store left at the previous version */
    }
    v++;
    if (td_config_set_version(cfg, v) != TD_OK) {
      return TD_ERR_NOMEM;
    }
  }
  return TD_OK;
}

int td_config_apply_renames(td_config *cfg, void *user) {
  const td_config_rename_set *set = user;
  if (cfg == NULL || set == NULL || (set->count > 0 && set->renames == NULL)) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < set->count; i++) {
    const char *from = set->renames[i].from_key;
    const char *to = set->renames[i].to_key;
    if (from == NULL || to == NULL) {
      return TD_ERR_INVALID;
    }
    const char *cur = td_config_get(cfg, from);
    if (cur == NULL) {
      continue; /* nothing to move */
    }
    char *copy = td_strdup(cur); /* the value pointer may move on set() */
    if (copy == NULL) {
      return TD_ERR_NOMEM;
    }
    int rc = td_config_set(cfg, to, copy);
    free(copy);
    if (rc != TD_OK) {
      return rc;
    }
    td_config_unset(cfg, from);
  }
  return TD_OK;
}
