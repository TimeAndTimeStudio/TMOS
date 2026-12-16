/* test-keymap.c — shell key bindings + Super-tap (phase M4, 4.6.2/4.6.3).
 *
 * Pure: the default bindings, exact-chord lookup, replace-on-rebind, the
 * Super-tap state machine (tap vs. chord), names and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void test_keymap(void) {
  td_keymap *m = td_keymap_default();
  CHECK(m != NULL);
  CHECK_EQ_INT(td_keymap_count(m), 6);

  /* Default bindings (plan §7 M5). */
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_A),
               TD_ACTION_CONTROL_CENTER);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_C),
               TD_ACTION_LAUNCH_TMC);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_L), TD_ACTION_LOCK);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_NONE, TD_KEY_PRINT),
               TD_ACTION_SCREENSHOT);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_PGUP),
               TD_ACTION_WORKSPACE_PREV);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_PGDN),
               TD_ACTION_WORKSPACE_NEXT);

  /* Exact-chord matching: wrong mods / keycode -> none. */
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_NONE, TD_KEY_A), TD_ACTION_NONE);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER | TD_MOD_SHIFT, TD_KEY_A),
               TD_ACTION_NONE);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_S), TD_ACTION_NONE);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_NONE, TD_KEY_PRINT | 0x100),
               TD_ACTION_NONE);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_PGUP | 0x100),
               TD_ACTION_NONE);

  /* Add a new binding and replace an existing one. */
  CHECK_EQ_INT(td_keymap_add(m, TD_MOD_SUPER | TD_MOD_SHIFT, TD_KEY_S,
                             TD_ACTION_SCREENSHOT),
               TD_OK);
  CHECK_EQ_INT(td_keymap_count(m), 7);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER | TD_MOD_SHIFT, TD_KEY_S),
               TD_ACTION_SCREENSHOT);
  CHECK_EQ_INT(td_keymap_add(m, TD_MOD_SUPER, TD_KEY_A, TD_ACTION_LOCK), TD_OK);
  CHECK_EQ_INT(td_keymap_count(m), 7); /* replaced, not appended */
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_A), TD_ACTION_LOCK);

  /* Validation. */
  CHECK_EQ_INT(td_keymap_add(NULL, 0, TD_KEY_A, TD_ACTION_LOCK),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_add(m, 0, TD_KEY_A, TD_ACTION_NONE), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_lookup(NULL, 0, 0), TD_ACTION_NONE);
  CHECK_EQ_INT(td_keymap_count(NULL), 0);
  td_keymap_destroy(NULL); /* NULL-safe */

  /* An empty map. */
  td_keymap *e = td_keymap_create();
  CHECK(e != NULL);
  CHECK_EQ_INT(td_keymap_count(e), 0);
  CHECK_EQ_INT(td_keymap_lookup(e, TD_MOD_SUPER, TD_KEY_A), TD_ACTION_NONE);
  td_keymap_destroy(e);

  td_keymap_destroy(m);

  /* Action names. */
  CHECK(strcmp(td_action_name(TD_ACTION_OVERVIEW_TOGGLE), "overview-toggle") ==
        0);
  CHECK(strcmp(td_action_name(TD_ACTION_CONTROL_CENTER), "control-center") ==
        0);
  CHECK(strcmp(td_action_name(TD_ACTION_LOCK), "lock") == 0);
  CHECK(strcmp(td_action_name(TD_ACTION_SCREENSHOT), "screenshot") == 0);
  CHECK(strcmp(td_action_name(TD_ACTION_LAUNCH_TMC), "launch-tmc") == 0);
  CHECK(strcmp(td_action_name(TD_ACTION_WORKSPACE_NEXT), "workspace-next") == 0);
  CHECK(strcmp(td_action_name(TD_ACTION_WORKSPACE_PREV), "workspace-prev") == 0);
  CHECK(strcmp(td_action_name(TD_ACTION_NONE), "none") == 0);
  CHECK(td_action_name((td_action)99) == NULL);
}

static void test_parse(void) {
  /* Action parsing round-trips with the names. */
  td_action a;
  for (int i = 0; i <= TD_ACTION_WORKSPACE_PREV; i++) {
    const char *n = td_action_name((td_action)i);
    CHECK_EQ_INT(td_action_parse(n, &a), TD_OK);
    CHECK_EQ_INT(a, (td_action)i);
  }
  CHECK_EQ_INT(td_action_parse("nope", &a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_action_parse(NULL, &a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_action_parse("lock", NULL), TD_ERR_INVALID);

  /* Key parsing. */
  uint16_t k;
  CHECK_EQ_INT(td_key_parse("a", &k), TD_OK);
  CHECK_EQ_INT(k, 30);
  CHECK_EQ_INT(td_key_parse("C", &k), TD_OK); /* case-insensitive */
  CHECK_EQ_INT(k, 46);
  CHECK_EQ_INT(td_key_parse("l", &k), TD_OK);
  CHECK_EQ_INT(k, 38);
  CHECK_EQ_INT(td_key_parse("5", &k), TD_OK);
  CHECK_EQ_INT(k, 6);
  CHECK_EQ_INT(td_key_parse("print", &k), TD_OK);
  CHECK_EQ_INT(k, 210);
  CHECK_EQ_INT(td_key_parse("pgup", &k), TD_OK);
  CHECK_EQ_INT(k, 104);
  CHECK_EQ_INT(td_key_parse("PgDn", &k), TD_OK);
  CHECK_EQ_INT(k, 109);
  CHECK_EQ_INT(td_key_parse("super", &k), TD_OK);
  CHECK_EQ_INT(k, 125);
  CHECK_EQ_INT(td_key_parse("esc", &k), TD_OK);
  CHECK_EQ_INT(k, 1);
  CHECK_EQ_INT(td_key_parse("", &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_key_parse("q1", &k), TD_ERR_INVALID); /* two chars */
  CHECK_EQ_INT(td_key_parse("f13", &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_key_parse(NULL, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_key_parse("a", NULL), TD_ERR_INVALID);

  /* Chord parsing. */
  uint32_t mods;
  CHECK_EQ_INT(td_chord_parse("super+a", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_SUPER);
  CHECK_EQ_INT(k, 30);
  CHECK_EQ_INT(td_chord_parse("Print", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_NONE);
  CHECK_EQ_INT(k, 210);
  CHECK_EQ_INT(td_chord_parse("super+shift+s", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_SUPER | TD_MOD_SHIFT);
  CHECK_EQ_INT(k, 31);
  CHECK_EQ_INT(td_chord_parse("ctrl+space", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_CTRL);
  CHECK_EQ_INT(k, 57);
  CHECK_EQ_INT(td_chord_parse("SUPER+PgUp", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_SUPER);
  CHECK_EQ_INT(k, 104);
  /* Bare modifier name = the Super/leftmeta key itself. */
  CHECK_EQ_INT(td_chord_parse("super", &mods, &k), TD_OK);
  CHECK_EQ_INT(mods, TD_MOD_NONE);
  CHECK_EQ_INT(k, 125);
  /* Rejections. */
  CHECK_EQ_INT(td_chord_parse("", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse("super+", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse("+a", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse("super+shift", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse("super+a+b", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse("super+zz", &mods, &k), TD_ERR_INVALID);
  CHECK_EQ_INT(td_chord_parse(NULL, &mods, &k), TD_ERR_INVALID);

  /* keymap_parse: a config-style table. */
  td_keymap *m = td_keymap_create();
  CHECK(m != NULL);
  const char *table = "# shell shortcuts\n"
                      "super+a = control-center\n"
                      "super+c = launch-tmc\n"
                      "super+l = lock\n"
                      "print = screenshot\n"
                      "super+pgup = workspace-prev\n"
                      "  super+pgdn = workspace-next  \n"
                      "\n";
  CHECK_EQ_INT(td_keymap_parse(m, table, strlen(table)), TD_OK);
  CHECK_EQ_INT(td_keymap_count(m), 6);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_A),
               TD_ACTION_CONTROL_CENTER);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_C),
               TD_ACTION_LAUNCH_TMC);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_NONE, TD_KEY_PRINT),
               TD_ACTION_SCREENSHOT);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_PGDN),
               TD_ACTION_WORKSPACE_NEXT);

  /* A second parse replaces the previous table. */
  const char *table2 = "super+l = control-center\n";
  CHECK_EQ_INT(td_keymap_parse(m, table2, strlen(table2)), TD_OK);
  CHECK_EQ_INT(td_keymap_count(m), 1);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_L),
               TD_ACTION_CONTROL_CENTER);
  CHECK_EQ_INT(td_keymap_lookup(m, TD_MOD_SUPER, TD_KEY_A), TD_ACTION_NONE);

  /* A malformed table is rejected and leaves the map untouched. */
  const char *bad = "super+a = lock\nthis line has no equals\n";
  CHECK_EQ_INT(td_keymap_parse(m, bad, strlen(bad)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_count(m), 1); /* unchanged */
  const char *bad2 = "super+a = nope\n";
  CHECK_EQ_INT(td_keymap_parse(m, bad2, strlen(bad2)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_count(m), 1);
  const char *bad3 = "notachord = lock\n";
  CHECK_EQ_INT(td_keymap_parse(m, bad3, strlen(bad3)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_count(m), 1);

  /* Empty input clears the map. */
  CHECK_EQ_INT(td_keymap_parse(m, "", 0), TD_OK);
  CHECK_EQ_INT(td_keymap_count(m), 0);

  CHECK_EQ_INT(td_keymap_parse(NULL, "", 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_keymap_parse(m, NULL, 5), TD_ERR_INVALID);
  td_keymap_destroy(m);
}

static void test_super_tap(void) {
  td_super_tap *t = td_super_tap_create();
  CHECK(t != NULL);
  CHECK_EQ_INT(td_super_tap_active(t), 0);

  /* Press and release with nothing in between is a tap. */
  CHECK_EQ_INT(td_super_tap_press(t, 1000), TD_OK);
  CHECK_EQ_INT(td_super_tap_active(t), 1);
  CHECK_EQ_INT(td_super_tap_release(t, 2000), 1);
  CHECK_EQ_INT(td_super_tap_active(t), 0);

  /* A second tap works again (state resets). */
  CHECK_EQ_INT(td_super_tap_press(t, 3000), TD_OK);
  CHECK_EQ_INT(td_super_tap_release(t, 4000), 1);

  /* Super + another key is a chord, not a tap. */
  CHECK_EQ_INT(td_super_tap_press(t, 5000), TD_OK);
  CHECK_EQ_INT(td_super_tap_other(t), TD_OK);
  CHECK_EQ_INT(td_super_tap_release(t, 6000), 0);
  CHECK_EQ_INT(td_super_tap_active(t), 0);

  /* other() without a held Super does nothing. */
  CHECK_EQ_INT(td_super_tap_other(t), TD_OK);

  /* release without a prior press is not a tap. */
  CHECK_EQ_INT(td_super_tap_release(t, 7000), 0);

  /* After a cancelled tap the state is clean for the next one. */
  CHECK_EQ_INT(td_super_tap_press(t, 8000), TD_OK);
  CHECK_EQ_INT(td_super_tap_release(t, 9000), 1);

  /* Validation. */
  CHECK_EQ_INT(td_super_tap_press(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_super_tap_other(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_super_tap_release(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_super_tap_active(NULL), 0);
  td_super_tap_destroy(NULL); /* NULL-safe */

  td_super_tap_destroy(t);
}

int main(void) {
  test_keymap();
  test_parse();
  test_super_tap();
  if (g_failures != 0) {
    fprintf(stderr, "test-keymap: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
