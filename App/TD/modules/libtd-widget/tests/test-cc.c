/* test-cc.c — Control Center state (phase M4, plan 4.6.3).
 *
 * Pure: open/close (Super+A toggle), the power modal page, quick toggles,
 * sliders (clamped), names and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_cc *cc = td_cc_create();
  CHECK(cc != NULL);

  /* Defaults. */
  CHECK_EQ_INT(td_cc_is_open(cc), 0);
  CHECK_EQ_INT(td_cc_page_of(cc), TD_CC_PAGE_MAIN);
  for (int i = 0; i < TD_CC_TOGGLE_COUNT; i++) {
    CHECK_EQ_INT(td_cc_toggle_state(cc, (td_cc_toggle)i), 0);
  }
  CHECK_EQ_INT(td_cc_slider_value(cc, TD_CC_SLIDER_VOLUME), 50);
  CHECK_EQ_INT(td_cc_slider_value(cc, TD_CC_SLIDER_BRIGHTNESS), 70);

  /* Super+A toggle: open, then close. */
  CHECK_EQ_INT(td_cc_toggle_open(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 1);
  CHECK_EQ_INT(td_cc_page_of(cc), TD_CC_PAGE_MAIN);
  CHECK_EQ_INT(td_cc_toggle_open(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 0);

  /* open/close are idempotent. */
  CHECK_EQ_INT(td_cc_open(cc), TD_OK);
  CHECK_EQ_INT(td_cc_open(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 1);
  CHECK_EQ_INT(td_cc_close(cc), TD_OK);
  CHECK_EQ_INT(td_cc_close(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 0);

  /* The power modal is a separate page; closing it returns to main. */
  CHECK_EQ_INT(td_cc_open_power(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 1);
  CHECK_EQ_INT(td_cc_page_of(cc), TD_CC_PAGE_POWER);
  CHECK_EQ_INT(td_cc_close_power(cc), TD_OK);
  CHECK_EQ_INT(td_cc_page_of(cc), TD_CC_PAGE_MAIN);
  CHECK_EQ_INT(td_cc_is_open(cc), 1);
  /* Closing the CC always leaves the power page. */
  CHECK_EQ_INT(td_cc_open_power(cc), TD_OK);
  CHECK_EQ_INT(td_cc_close(cc), TD_OK);
  CHECK_EQ_INT(td_cc_is_open(cc), 0);
  CHECK_EQ_INT(td_cc_page_of(cc), TD_CC_PAGE_MAIN);

  /* Toggles: set/read; on is normalised to 0/1. */
  CHECK_EQ_INT(td_cc_set_toggle(cc, TD_CC_TOGGLE_WIFI, 1), TD_OK);
  CHECK_EQ_INT(td_cc_toggle_state(cc, TD_CC_TOGGLE_WIFI), 1);
  CHECK_EQ_INT(td_cc_set_toggle(cc, TD_CC_TOGGLE_WIFI, 42), TD_OK);
  CHECK_EQ_INT(td_cc_toggle_state(cc, TD_CC_TOGGLE_WIFI), 1);
  CHECK_EQ_INT(td_cc_set_toggle(cc, TD_CC_TOGGLE_WIFI, 0), TD_OK);
  CHECK_EQ_INT(td_cc_toggle_state(cc, TD_CC_TOGGLE_WIFI), 0);
  CHECK_EQ_INT(td_cc_set_toggle(cc, TD_CC_TOGGLE_DARK_MODE, 1), TD_OK);
  CHECK_EQ_INT(td_cc_toggle_state(cc, TD_CC_TOGGLE_DARK_MODE), 1);
  /* Independent toggles. */
  CHECK_EQ_INT(td_cc_toggle_state(cc, TD_CC_TOGGLE_BLUETOOTH), 0);

  /* Sliders clamp to 0..100. */
  CHECK_EQ_INT(td_cc_set_slider(cc, TD_CC_SLIDER_VOLUME, 80), TD_OK);
  CHECK_EQ_INT(td_cc_slider_value(cc, TD_CC_SLIDER_VOLUME), 80);
  CHECK_EQ_INT(td_cc_set_slider(cc, TD_CC_SLIDER_VOLUME, -10), TD_OK);
  CHECK_EQ_INT(td_cc_slider_value(cc, TD_CC_SLIDER_VOLUME), 0);
  CHECK_EQ_INT(td_cc_set_slider(cc, TD_CC_SLIDER_BRIGHTNESS, 500), TD_OK);
  CHECK_EQ_INT(td_cc_slider_value(cc, TD_CC_SLIDER_BRIGHTNESS), 100);

  /* Names. */
  CHECK(strcmp(td_cc_toggle_name(TD_CC_TOGGLE_WIFI), "wifi") == 0);
  CHECK(strcmp(td_cc_toggle_name(TD_CC_TOGGLE_DARK_MODE), "dark-mode") == 0);
  CHECK(strcmp(td_cc_slider_name(TD_CC_SLIDER_VOLUME), "volume") == 0);
  CHECK(td_cc_toggle_name((td_cc_toggle)(TD_CC_TOGGLE_COUNT + 1)) == NULL);
  CHECK(td_cc_slider_name((td_cc_slider)(TD_CC_SLIDER_COUNT + 1)) == NULL);

  /* Validation. */
  CHECK_EQ_INT(td_cc_toggle_open(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_open(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_close(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_open_power(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_close_power(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_is_open(NULL), 0);
  CHECK_EQ_INT(td_cc_page_of(NULL), TD_CC_PAGE_MAIN);
  CHECK_EQ_INT(td_cc_set_toggle(NULL, TD_CC_TOGGLE_WIFI, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_set_toggle(cc, TD_CC_TOGGLE_COUNT, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_toggle_state(NULL, TD_CC_TOGGLE_WIFI), 0);
  CHECK_EQ_INT(td_cc_toggle_state(cc, (td_cc_toggle)-1), 0);
  CHECK_EQ_INT(td_cc_set_slider(NULL, TD_CC_SLIDER_VOLUME, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_set_slider(cc, TD_CC_SLIDER_COUNT, 10), TD_ERR_INVALID);
  CHECK_EQ_INT(td_cc_slider_value(NULL, TD_CC_SLIDER_VOLUME), -1);
  CHECK_EQ_INT(td_cc_slider_value(cc, (td_cc_slider)-1), -1);
  td_cc_destroy(NULL); /* NULL-safe */

  td_cc_destroy(cc);
  if (g_failures != 0) {
    fprintf(stderr, "test-cc: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}