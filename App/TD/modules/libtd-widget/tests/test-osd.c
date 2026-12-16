/* test-osd.c — volume/brightness OSD state (phase M4, plan 4.6).
 *
 * Pure: defaults, show/step (clamping), the auto-hide timer, hide, delay, names
 * and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_osd *o = td_osd_create();
  CHECK(o != NULL);

  /* Defaults: hidden, volume 50, brightness 70, 2 s delay. */
  CHECK_EQ_INT(td_osd_visible(o), 0);
  CHECK_EQ_INT(td_osd_kind_of(o), TD_OSD_VOLUME);
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_VOLUME), 50);
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_BRIGHTNESS), 70);
  CHECK_EQ_INT((long long)td_osd_delay(o), 2000000000LL);

  /* Show sets kind/level and makes it visible. */
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_VOLUME, 35, 1000), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1);
  CHECK_EQ_INT(td_osd_kind_of(o), TD_OSD_VOLUME);
  CHECK_EQ_INT(td_osd_level(o), 35);

  /* Level is clamped on show; stored per kind. */
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_BRIGHTNESS, 130, 2000), TD_OK);
  CHECK_EQ_INT(td_osd_level(o), 100);
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_BRIGHTNESS), 100);
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_VOLUME), 35); /* untouched */
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_VOLUME, -5, 3000), TD_OK);
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_VOLUME), 0);

  /* The timer: still visible before the delay, hidden at/after it. */
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_VOLUME, 50, 1000000), TD_OK);
  CHECK_EQ_INT(td_osd_tick(o, 1000000 + 1999999999ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1);
  CHECK_EQ_INT(td_osd_tick(o, 1000000 + 2000000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 0);

  /* A fresh show resets the timer. */
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_VOLUME, 50, 5000000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_tick(o, 5000000000ULL + 1000000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1);
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_VOLUME, 51, 5999999999ULL), TD_OK);
  CHECK_EQ_INT(td_osd_tick(o, 5999999999ULL + 1999999999ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1); /* reset: not yet 2 s since re-show */

  /* A non-advancing clock never hides. */
  CHECK_EQ_INT(td_osd_tick(o, 0), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1);

  /* Configured delay. */
  CHECK_EQ_INT(td_osd_set_delay(o, 500000000ULL), TD_OK); /* 0.5 s */
  CHECK_EQ_INT((long long)td_osd_delay(o), 500000000LL);
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_BRIGHTNESS, 80, 10000000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_tick(o, 10000000000ULL + 499999999ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 1);
  CHECK_EQ_INT(td_osd_tick(o, 10000000000ULL + 500000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 0);

  /* step adjusts the current level, clamps, shows and returns the new level. */
  CHECK_EQ_INT(td_osd_set_delay(o, 2000000000ULL), TD_OK);
  CHECK_EQ_INT(td_osd_step(o, TD_OSD_VOLUME, 5, 1), 56); /* 51 (last show)+5 */
  CHECK_EQ_INT(td_osd_visible(o), 1);
  CHECK_EQ_INT(td_osd_kind_of(o), TD_OSD_VOLUME);
  CHECK_EQ_INT(td_osd_step(o, TD_OSD_VOLUME, -100, 2), 0);   /* clamp low */
  CHECK_EQ_INT(td_osd_step(o, TD_OSD_VOLUME, 500, 3), 100);  /* clamp high */
  CHECK_EQ_INT(td_osd_level_of(o, TD_OSD_VOLUME), 100);
  /* step on brightness uses its own stored level. */
  CHECK_EQ_INT(td_osd_step(o, TD_OSD_BRIGHTNESS, -10, 4), 70);
  CHECK_EQ_INT(td_osd_kind_of(o), TD_OSD_BRIGHTNESS);

  /* hide is immediate. */
  CHECK_EQ_INT(td_osd_hide(o), TD_OK);
  CHECK_EQ_INT(td_osd_visible(o), 0);

  /* Names. */
  CHECK(strcmp(td_osd_kind_name(TD_OSD_VOLUME), "volume") == 0);
  CHECK(strcmp(td_osd_kind_name(TD_OSD_BRIGHTNESS), "brightness") == 0);
  CHECK(td_osd_kind_name((td_osd_kind)(TD_OSD_KIND_COUNT + 1)) == NULL);
  CHECK(td_osd_kind_name((td_osd_kind)-1) == NULL);

  /* Validation. */
  CHECK_EQ_INT(td_osd_show(NULL, TD_OSD_VOLUME, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_show(o, (td_osd_kind)-1, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_show(o, TD_OSD_KIND_COUNT, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_step(NULL, TD_OSD_VOLUME, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_step(o, TD_OSD_KIND_COUNT, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_hide(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_tick(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_set_delay(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_osd_visible(NULL), 0);
  CHECK_EQ_INT(td_osd_kind_of(NULL), TD_OSD_VOLUME);
  CHECK_EQ_INT(td_osd_level(NULL), -1);
  CHECK_EQ_INT(td_osd_level_of(NULL, TD_OSD_VOLUME), -1);
  CHECK_EQ_INT(td_osd_level_of(o, (td_osd_kind)-1), -1);
  CHECK_EQ_INT((long long)td_osd_delay(NULL), 0LL);
  td_osd_destroy(NULL); /* NULL-safe */

  td_osd_destroy(o);
  if (g_failures != 0) {
    fprintf(stderr, "test-osd: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
