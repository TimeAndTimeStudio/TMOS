/* test-power.c — power/idle/blank/lock policy (phase M5). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  /* Defaults. */
  td_power_policy d;
  td_power_policy_default(&d);
  CHECK_EQ_INT(d.dim_sec, 300);
  CHECK_EQ_INT(d.blank_sec, 600);
  CHECK_EQ_INT(d.lock_sec, 0);
  CHECK_EQ_INT(d.suspend_sec, 0);
  CHECK_EQ_INT(d.lock_on_blank, 0);
  td_power_policy_default(NULL); /* NULL-safe */

  /* Stages along the default timeline. */
  CHECK_EQ_INT(td_power_at(&d, 0), TD_POWER_NONE);
  CHECK_EQ_INT(td_power_at(&d, 299), TD_POWER_NONE);
  CHECK_EQ_INT(td_power_at(&d, 300), TD_POWER_DIM);
  CHECK_EQ_INT(td_power_at(&d, 599), TD_POWER_DIM);
  CHECK_EQ_INT(td_power_at(&d, 600), TD_POWER_BLANK);
  CHECK_EQ_INT(td_power_at(&d, 100000), TD_POWER_BLANK); /* no lock/suspend */
  CHECK_EQ_INT(td_power_at(&d, -1), TD_POWER_NONE);
  CHECK_EQ_INT(td_power_at(NULL, 100), TD_POWER_NONE);

  /* All stages enabled: the most advanced reached wins. */
  td_power_policy p = {60, 120, 300, 600, 0};
  CHECK_EQ_INT(td_power_at(&p, 59), TD_POWER_NONE);
  CHECK_EQ_INT(td_power_at(&p, 60), TD_POWER_DIM);
  CHECK_EQ_INT(td_power_at(&p, 120), TD_POWER_BLANK);
  CHECK_EQ_INT(td_power_at(&p, 299), TD_POWER_BLANK);
  CHECK_EQ_INT(td_power_at(&p, 300), TD_POWER_LOCK);
  CHECK_EQ_INT(td_power_at(&p, 599), TD_POWER_LOCK);
  CHECK_EQ_INT(td_power_at(&p, 600), TD_POWER_SUSPEND);
  CHECK_EQ_INT(td_power_at(&p, 10000), TD_POWER_SUSPEND);

  /* lock_on_blank locks as soon as the screen blanks. */
  td_power_policy lob = {60, 120, 0, 0, 1};
  CHECK_EQ_INT(td_power_at(&lob, 120), TD_POWER_LOCK);
  CHECK_EQ_INT(td_power_at(&lob, 119), TD_POWER_DIM);

  /* Disabled stages (0) are skipped entirely. */
  td_power_policy blank_only = {0, 90, 0, 0, 0};
  CHECK_EQ_INT(td_power_at(&blank_only, 89), TD_POWER_NONE);
  CHECK_EQ_INT(td_power_at(&blank_only, 90), TD_POWER_BLANK);
  td_power_policy all_off = {0, 0, 0, 0, 0};
  CHECK_EQ_INT(td_power_at(&all_off, 99999), TD_POWER_NONE);

  /* Action names. */
  CHECK(strcmp(td_power_action_name(TD_POWER_NONE), "none") == 0);
  CHECK(strcmp(td_power_action_name(TD_POWER_DIM), "dim") == 0);
  CHECK(strcmp(td_power_action_name(TD_POWER_BLANK), "blank") == 0);
  CHECK(strcmp(td_power_action_name(TD_POWER_LOCK), "lock") == 0);
  CHECK(strcmp(td_power_action_name(TD_POWER_SUSPEND), "suspend") == 0);
  CHECK(td_power_action_name((td_power_action)99) == NULL);

  /* From config: empty store -> defaults. */
  td_config *cfg = td_config_new("td-settingsd");
  CHECK(cfg != NULL);
  td_power_policy from;
  CHECK_EQ_INT(td_power_policy_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from.dim_sec, 300);
  CHECK_EQ_INT(from.blank_sec, 600);

  /* Overrides. */
  CHECK_EQ_INT(td_config_set_int(cfg, "idle-dim", 30), TD_OK);
  CHECK_EQ_INT(td_config_set_int(cfg, "idle-blank", 90), TD_OK);
  CHECK_EQ_INT(td_config_set_int(cfg, "idle-lock", 180), TD_OK);
  CHECK_EQ_INT(td_config_set_int(cfg, "idle-suspend", 3600), TD_OK);
  CHECK_EQ_INT(td_config_set_bool(cfg, "idle-lock-on-blank", 1), TD_OK);
  CHECK_EQ_INT(td_power_policy_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from.dim_sec, 30);
  CHECK_EQ_INT(from.blank_sec, 90);
  CHECK_EQ_INT(from.lock_sec, 180);
  CHECK_EQ_INT(from.suspend_sec, 3600);
  CHECK_EQ_INT(from.lock_on_blank, 1);
  CHECK_EQ_INT(td_power_at(&from, 4000), TD_POWER_SUSPEND);

  /* A negative stored value falls back to the default for that stage. */
  CHECK_EQ_INT(td_config_set_int(cfg, "idle-dim", -5), TD_OK);
  CHECK_EQ_INT(td_power_policy_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from.dim_sec, 300); /* default, since negative is invalid */

  /* NULL config -> defaults; NULL out is rejected. */
  CHECK_EQ_INT(td_power_policy_from_config(NULL, &from), TD_OK);
  CHECK_EQ_INT(from.dim_sec, 300);
  CHECK_EQ_INT(td_power_policy_from_config(cfg, NULL), TD_ERR_INVALID);

  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-power: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
