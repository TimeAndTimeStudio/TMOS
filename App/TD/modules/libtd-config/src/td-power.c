/* td-power.c — power/idle/blank/lock policy (phase M5, plan §7; td-settingsd).
 *
 * The daemon needs to know, given how long the seat has been idle, which stage
 * to apply: dim, blank, lock or suspend.  Thresholds come from config, with the
 * "apps" defaults.  Pure and testable.
 */
#include "td-config.h"

#include "td-error.h"

void td_power_policy_default(td_power_policy *p) {
  if (p == NULL) {
    return;
  }
  p->dim_sec = 300;
  p->blank_sec = 600;
  p->lock_sec = 0;
  p->suspend_sec = 0;
  p->lock_on_blank = 0;
}

static int read_sec(const td_config *cfg, const char *key, int fallback) {
  int v = fallback;
  td_config_get_int(cfg, key, fallback, &v);
  return v < 0 ? fallback : v;
}

int td_power_policy_from_config(const td_config *cfg, td_power_policy *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  td_power_policy d;
  td_power_policy_default(&d);
  if (cfg == NULL) {
    *p = d;
    return TD_OK;
  }
  p->dim_sec = read_sec(cfg, "idle-dim", d.dim_sec);
  p->blank_sec = read_sec(cfg, "idle-blank", d.blank_sec);
  p->lock_sec = read_sec(cfg, "idle-lock", d.lock_sec);
  p->suspend_sec = read_sec(cfg, "idle-suspend", d.suspend_sec);
  int lob = d.lock_on_blank;
  td_config_get_bool(cfg, "idle-lock-on-blank", d.lock_on_blank, &lob);
  p->lock_on_blank = lob;
  return TD_OK;
}

td_power_action td_power_at(const td_power_policy *p, int idle_sec) {
  if (p == NULL || idle_sec < 0) {
    return TD_POWER_NONE;
  }
  td_power_action a = TD_POWER_NONE;
  if (p->dim_sec > 0 && idle_sec >= p->dim_sec) {
    a = TD_POWER_DIM;
  }
  if (p->blank_sec > 0 && idle_sec >= p->blank_sec) {
    a = p->lock_on_blank ? TD_POWER_LOCK : TD_POWER_BLANK;
  }
  if (p->lock_sec > 0 && idle_sec >= p->lock_sec) {
    a = TD_POWER_LOCK;
  }
  if (p->suspend_sec > 0 && idle_sec >= p->suspend_sec) {
    a = TD_POWER_SUSPEND;
  }
  return a;
}

const char *td_power_action_name(td_power_action a) {
  switch (a) {
  case TD_POWER_NONE:
    return "none";
  case TD_POWER_DIM:
    return "dim";
  case TD_POWER_BLANK:
    return "blank";
  case TD_POWER_LOCK:
    return "lock";
  case TD_POWER_SUSPEND:
    return "suspend";
  }
  return NULL;
}
