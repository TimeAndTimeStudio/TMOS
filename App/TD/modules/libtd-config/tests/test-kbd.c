/* test-kbd.c — keyboard layout en/th + toggle (phase M5). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  /* Names. */
  CHECK(strcmp(td_kbd_layout_name(TD_KBD_EN), "en") == 0);
  CHECK(strcmp(td_kbd_layout_name(TD_KBD_TH), "th") == 0);
  CHECK(td_kbd_layout_name((td_kbd_layout)9) == NULL);
  CHECK(strcmp(td_kbd_layout_xkb(TD_KBD_EN), "us") == 0);
  CHECK(strcmp(td_kbd_layout_xkb(TD_KBD_TH), "th") == 0);
  CHECK(td_kbd_layout_xkb((td_kbd_layout)9) == NULL);

  /* Parsing. */
  td_kbd_layout l;
  CHECK_EQ_INT(td_kbd_layout_parse("en", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_layout_parse("us", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_layout_parse("EN", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_layout_parse("en_US.UTF-8", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_layout_parse("th", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_layout_parse("TH", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_layout_parse("th-TH", &l), TD_OK);
  CHECK_EQ_INT(l, TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_layout_parse("fr", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_kbd_layout_parse("", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_kbd_layout_parse(NULL, &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_kbd_layout_parse("en", NULL), TD_ERR_INVALID);

  /* State machine. */
  td_kbd *k = td_kbd_create();
  CHECK(k != NULL);
  CHECK_EQ_INT(td_kbd_active(k), TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_select(k, TD_KBD_TH), TD_OK);
  CHECK_EQ_INT(td_kbd_active(k), TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_toggle(k), TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_active(k), TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_toggle(k), TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_active(k), TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_other(TD_KBD_EN), TD_KBD_TH);
  CHECK_EQ_INT(td_kbd_other(TD_KBD_TH), TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_other((td_kbd_layout)9), TD_ERR_INVALID);

  /* The toggle chord: Ctrl + Space only. */
  CHECK_EQ_INT(td_kbd_is_toggle(1, TD_KBD_TOGGLE_KEYCODE), 1);
  CHECK_EQ_INT(td_kbd_is_toggle(1, 30 /* 'a' */), 0);
  CHECK_EQ_INT(td_kbd_is_toggle(0, TD_KBD_TOGGLE_KEYCODE), 0);
  CHECK_EQ_INT(td_kbd_is_toggle(0, 30), 0);
  CHECK_EQ_INT(TD_KBD_TOGGLE_KEYCODE, 57);

  /* Validation. */
  CHECK_EQ_INT(td_kbd_active(NULL), TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_select(NULL, TD_KBD_EN), TD_ERR_INVALID);
  CHECK_EQ_INT(td_kbd_select(k, (td_kbd_layout)9), TD_ERR_INVALID);
  CHECK_EQ_INT(td_kbd_toggle(NULL), TD_ERR_INVALID);
  td_kbd_destroy(NULL); /* NULL-safe */

  /* From config. */
  td_config *cfg = td_config_new("td-settingsd");
  CHECK(cfg != NULL);
  td_kbd_layout from;
  CHECK_EQ_INT(td_kbd_layout_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from, TD_KBD_EN); /* default */
  CHECK_EQ_INT(td_config_set(cfg, "keyboard-layout", "th"), TD_OK);
  CHECK_EQ_INT(td_kbd_layout_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from, TD_KBD_TH);
  CHECK_EQ_INT(td_config_set(cfg, "keyboard-layout", "nonsense"), TD_OK);
  CHECK_EQ_INT(td_kbd_layout_from_config(cfg, &from), TD_OK);
  CHECK_EQ_INT(from, TD_KBD_EN); /* invalid value -> default */
  CHECK_EQ_INT(td_kbd_layout_from_config(NULL, &from), TD_OK);
  CHECK_EQ_INT(from, TD_KBD_EN);
  CHECK_EQ_INT(td_kbd_layout_from_config(cfg, NULL), TD_ERR_INVALID);

  td_config_free(cfg);
  td_kbd_destroy(k);
  if (g_failures != 0) {
    fprintf(stderr, "test-kbd: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
