/* test-shortcuts.c — configurable shortcuts (phase M5, plan §7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  /* Action names + default chords. */
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_CONTROL_CENTER),
               "control-center") == 0);
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_LAUNCH_TMC), "launch-tmc") == 0);
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_LOCK), "lock") == 0);
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_SCREENSHOT), "screenshot") == 0);
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_WORKSPACE_PREV),
               "workspace-prev") == 0);
  CHECK(strcmp(td_shortcut_action(TD_SHORTCUT_WORKSPACE_NEXT),
               "workspace-next") == 0);
  CHECK(td_shortcut_action(TD_SHORTCUT_COUNT) == NULL);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_CONTROL_CENTER),
               "Super+A") == 0);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_LAUNCH_TMC), "Super+C") ==
        0);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_LOCK), "Super+L") == 0);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_SCREENSHOT), "Print") ==
        0);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_WORKSPACE_PREV),
               "Super+PgUp") == 0);
  CHECK(strcmp(td_shortcut_default_chord(TD_SHORTCUT_WORKSPACE_NEXT),
               "Super+PgDn") == 0);
  CHECK(td_shortcut_default_chord(TD_SHORTCUT_COUNT) == NULL);

  /* Parse an action back. */
  td_shortcut s;
  CHECK_EQ_INT(td_shortcut_parse("lock", &s), TD_OK);
  CHECK_EQ_INT(s, TD_SHORTCUT_LOCK);
  CHECK_EQ_INT(td_shortcut_parse("workspace-next", &s), TD_OK);
  CHECK_EQ_INT(s, TD_SHORTCUT_WORKSPACE_NEXT);
  CHECK_EQ_INT(td_shortcut_parse("nope", &s), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcut_parse(NULL, &s), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcut_parse("lock", NULL), TD_ERR_INVALID);

  /* Defaults + override + reset. */
  td_shortcuts *sc = td_shortcuts_create();
  CHECK(sc != NULL);
  CHECK(strcmp(td_shortcuts_chord(sc, TD_SHORTCUT_LOCK), "Super+L") == 0);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK, "Super+Q"), TD_OK);
  CHECK(strcmp(td_shortcuts_chord(sc, TD_SHORTCUT_LOCK), "Super+Q") == 0);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK, NULL), TD_OK); /* reset */
  CHECK(strcmp(td_shortcuts_chord(sc, TD_SHORTCUT_LOCK), "Super+L") == 0);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK, ""), TD_OK); /* reset */
  CHECK(strcmp(td_shortcuts_chord(sc, TD_SHORTCUT_LOCK), "Super+L") == 0);

  /* Invalid chords are rejected. */
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK, "a = b"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK, "a\nb"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_LOCK,
                                "this-chord-is-way-too-long-to-store"),
               TD_ERR_INVALID);
  CHECK(strcmp(td_shortcuts_chord(sc, TD_SHORTCUT_LOCK), "Super+L") == 0);
  CHECK_EQ_INT(td_shortcuts_set(NULL, TD_SHORTCUT_LOCK, "Super+Q"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_set(sc, TD_SHORTCUT_COUNT, "Super+Q"),
               TD_ERR_INVALID);
  CHECK(td_shortcuts_chord(NULL, TD_SHORTCUT_LOCK) == NULL);
  CHECK(td_shortcuts_chord(sc, TD_SHORTCUT_COUNT) == NULL);
  td_shortcuts_destroy(NULL); /* NULL-safe */

  /* Serialize: `chord = action` lines. */
  char text[256];
  size_t len = 0;
  CHECK_EQ_INT(td_shortcuts_to_text(sc, text, sizeof(text), &len), TD_OK);
  CHECK_EQ_INT(len, 136);
  CHECK_EQ_INT((int)strlen(text), 136);
  CHECK(strstr(text, "Super+A = control-center\n") != NULL);
  CHECK(strstr(text, "Super+C = launch-tmc\n") != NULL);
  CHECK(strstr(text, "Super+L = lock\n") != NULL);
  CHECK(strstr(text, "Print = screenshot\n") != NULL);
  CHECK(strstr(text, "Super+PgUp = workspace-prev\n") != NULL);
  CHECK(strstr(text, "Super+PgDn = workspace-next\n") != NULL);

  /* A too-small buffer reports overflow but still sets the length. */
  len = 0;
  CHECK_EQ_INT(td_shortcuts_to_text(sc, text, 26, &len), TD_ERR_IO);
  CHECK_EQ_INT(len, 25);
  CHECK(strcmp(text, "Super+A = control-center\n") == 0);
  CHECK_EQ_INT(td_shortcuts_to_text(NULL, text, sizeof(text), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_to_text(sc, NULL, sizeof(text), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_to_text(sc, text, 0, &len), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shortcuts_to_text(sc, text, sizeof(text), NULL),
               TD_ERR_INVALID);

  /* From config: `shortcut-<action>` overrides. */
  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);
  td_shortcuts *sc2 = td_shortcuts_create();
  CHECK(sc2 != NULL);
  CHECK_EQ_INT(td_shortcuts_from_config(sc2, cfg), TD_OK); /* empty -> default */
  CHECK(strcmp(td_shortcuts_chord(sc2, TD_SHORTCUT_LOCK), "Super+L") == 0);
  CHECK_EQ_INT(td_config_set(cfg, "shortcut-lock", "Super+Q"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "shortcut-screenshot", "F12"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "shortcut-lock-empty", ""), TD_OK);
  CHECK_EQ_INT(td_shortcuts_from_config(sc2, cfg), TD_OK);
  CHECK(strcmp(td_shortcuts_chord(sc2, TD_SHORTCUT_LOCK), "Super+Q") == 0);
  CHECK(strcmp(td_shortcuts_chord(sc2, TD_SHORTCUT_SCREENSHOT), "F12") == 0);
  CHECK(strcmp(td_shortcuts_chord(sc2, TD_SHORTCUT_CONTROL_CENTER),
               "Super+A") == 0); /* untouched */
  CHECK_EQ_INT(td_shortcuts_from_config(sc2, NULL), TD_OK); /* no-op */
  CHECK(strcmp(td_shortcuts_chord(sc2, TD_SHORTCUT_LOCK), "Super+Q") == 0);
  CHECK_EQ_INT(td_shortcuts_from_config(NULL, cfg), TD_ERR_INVALID);

  td_shortcuts_destroy(sc2);
  td_shortcuts_destroy(sc);
  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-shortcuts: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
