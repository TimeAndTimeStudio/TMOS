/* test-theme.c — the "apps" theme tokens (phase M4, plan 4.6.1).
 *
 * Pure: the flat/square look, the exact palette, token names, and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_theme t = td_theme_default();

  /* Flat/square look from the spec. */
  CHECK_EQ_INT(t.radius, 0);
  CHECK_EQ_INT(t.border_width, 1);
  CHECK_EQ_INT(t.shadows, 0);
  CHECK_EQ_INT(t.animations, 0);
  CHECK_EQ_INT(td_theme_is_flat(&t), 1);

  /* Exact palette (canonical 0xRRGGBBAA). */
  CHECK_EQ_INT(t.color[TD_THEME_PANEL], 0x101010FFu);
  CHECK_EQ_INT(t.color[TD_THEME_MENU], 0x171717FFu);
  CHECK_EQ_INT(t.color[TD_THEME_ELEVATED], 0x1A1A1EFFu);
  CHECK_EQ_INT(t.color[TD_THEME_HOVER], 0x26262CFFu);
  CHECK_EQ_INT(t.color[TD_THEME_HOVER2], 0x292929FFu);
  CHECK_EQ_INT(t.color[TD_THEME_CC_BG], 0x0E0E11FFu);
  CHECK_EQ_INT(t.color[TD_THEME_CC_SURFACE], 0x1A1A1EFFu);
  CHECK_EQ_INT(t.color[TD_THEME_BORDER], 0x2C2C32FFu);
  CHECK_EQ_INT(t.color[TD_THEME_BORDER2], 0x303030FFu);
  CHECK_EQ_INT(t.color[TD_THEME_TEXT], 0xF1F1F4FFu);
  CHECK_EQ_INT(t.color[TD_THEME_TEXT_STRONG], 0xEEEEEEFFu);
  CHECK_EQ_INT(t.color[TD_THEME_MUTED], 0x9C9CA6FFu);
  CHECK_EQ_INT(t.color[TD_THEME_MUTED2], 0xAAAAAAFFu);
  CHECK_EQ_INT(t.color[TD_THEME_ERROR], 0xFF8B72FFu);
  CHECK_EQ_INT(t.color[TD_THEME_ACCENT], 0xFF8A1EFFu);
  CHECK_EQ_INT(t.color[TD_THEME_ACCENT_SELECTION], 0xFF7900FFu);
  CHECK_EQ_INT(t.color[TD_THEME_ACCENT_HOVER], 0xFF9F3FFFu);
  CHECK_EQ_INT(t.color[TD_THEME_ACCENT_ACTIVE], 0xE26E00FFu);
  CHECK_EQ_INT(t.color[TD_THEME_ON_ACCENT], 0x000000FFu);

  /* Every token is defined (non-zero, opaque). */
  for (int i = 0; i < TD_THEME_COLOR_COUNT; i++) {
    CHECK(t.color[i] != 0);
    CHECK_EQ_INT((t.color[i] & 0xFFu), 0xFF);
  }

  /* Names + validation. */
  CHECK(strcmp(td_theme_color_name(TD_THEME_PANEL), "panel") == 0);
  CHECK(strcmp(td_theme_color_name(TD_THEME_ACCENT), "accent") == 0);
  CHECK(strcmp(td_theme_color_name(TD_THEME_ON_ACCENT), "on-accent") == 0);
  CHECK(td_theme_color_name((td_theme_color)(TD_THEME_COLOR_COUNT + 3)) == NULL);
  CHECK_EQ_INT(td_theme_color_valid(TD_THEME_TEXT), TD_OK);
  CHECK_EQ_INT(td_theme_color_valid(TD_THEME_COLOR_COUNT), TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_color_valid((td_theme_color)-1), TD_ERR_INVALID);

  /* A non-flat theme is detected per token. */
  td_theme r = td_theme_default();
  r.radius = 4;
  CHECK_EQ_INT(td_theme_is_flat(&r), 0);
  td_theme s = td_theme_default();
  s.shadows = 1;
  CHECK_EQ_INT(td_theme_is_flat(&s), 0);
  td_theme a = td_theme_default();
  a.animations = 1;
  CHECK_EQ_INT(td_theme_is_flat(&a), 0);
  CHECK_EQ_INT(td_theme_is_flat(NULL), 0);

  /* Control colour resolver (plan 4.6.1 / 4.6.3). */
  td_ui_colors uc;
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_MENU]);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_BORDER]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_TEXT]);

  /* Button: hover/pressed/disabled/selected. */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_HOVER, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_HOVER]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_PRESSED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_HOVER2]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_DISABLED, &uc), TD_OK);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_MUTED]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_SELECTED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_ON_ACCENT]);

  /* Toggle: off (muted) vs on (accent). */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_TOGGLE, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ELEVATED]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_MUTED]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_TOGGLE, TD_UI_SELECTED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_ON_ACCENT]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_TOGGLE, TD_UI_PRESSED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT_ACTIVE]);

  /* Slider: pressed shows an accent border; selected is the filled part. */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_SLIDER, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ELEVATED]);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_BORDER]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_SLIDER, TD_UI_PRESSED, &uc), TD_OK);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_SLIDER, TD_UI_SELECTED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT]);

  /* List row: selected uses the selection accent; normal has no border. */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_LIST_ROW, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_MENU]);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_MENU]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_LIST_ROW, TD_UI_HOVER, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_HOVER]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_LIST_ROW, TD_UI_SELECTED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT_SELECTION]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_ON_ACCENT]);

  /* Control Center tile / slider use the CC surface. */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_CC_TILE, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_CC_SURFACE]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_CC_TILE, TD_UI_SELECTED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_CC_SLIDER, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_CC_SURFACE]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_CC_SLIDER, TD_UI_PRESSED, &uc), TD_OK);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_ACCENT]);

  /* Power row: orange, full width (4.6.3). */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_POWER_ROW, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(uc.border, t.color[TD_THEME_ACCENT]);
  CHECK_EQ_INT(uc.text, t.color[TD_THEME_ON_ACCENT]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_POWER_ROW, TD_UI_HOVER, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT_HOVER]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_POWER_ROW, TD_UI_PRESSED, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_ACCENT_ACTIVE]);

  /* Panel: the top-bar surface. */
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_PANEL, TD_UI_NORMAL, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_PANEL]);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_PANEL, TD_UI_HOVER, &uc), TD_OK);
  CHECK_EQ_INT(uc.fill, t.color[TD_THEME_HOVER]);

  /* Validation. */
  CHECK_EQ_INT(td_theme_control(NULL, TD_CONTROL_BUTTON, TD_UI_NORMAL, &uc),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, TD_UI_NORMAL, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_control(&t, (td_control)TD_CONTROL_COUNT, TD_UI_NORMAL,
                                &uc),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_control(&t, (td_control)-1, TD_UI_NORMAL, &uc),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, (td_ui_state)99, &uc),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_theme_control(&t, TD_CONTROL_BUTTON, (td_ui_state)-1, &uc),
               TD_ERR_INVALID);

  if (g_failures != 0) {
    fprintf(stderr, "test-theme: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}