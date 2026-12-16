/* td-shortcuts.c — configurable shortcuts (phase M5, plan §7).
 *
 * Owns the six built-in shell shortcut chords and the `shortcut-<action>`
 * config keys, and can serialize them to `chord = action` text for
 * `td_keymap_parse` (libtd-widget).  Pure and testable.  This is the bridge
 * between the config store and the shell keymap.
 */
#include "td-config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

#define TD_SHORTCUT_CHORD_MAX 32

static const char *const k_actions[TD_SHORTCUT_COUNT] = {
    [TD_SHORTCUT_CONTROL_CENTER] = "control-center",
    [TD_SHORTCUT_LAUNCH_TMC] = "launch-tmc",
    [TD_SHORTCUT_LOCK] = "lock",
    [TD_SHORTCUT_SCREENSHOT] = "screenshot",
    [TD_SHORTCUT_WORKSPACE_PREV] = "workspace-prev",
    [TD_SHORTCUT_WORKSPACE_NEXT] = "workspace-next",
};

static const char *const k_chords[TD_SHORTCUT_COUNT] = {
    [TD_SHORTCUT_CONTROL_CENTER] = "Super+A",
    [TD_SHORTCUT_LAUNCH_TMC] = "Super+C",
    [TD_SHORTCUT_LOCK] = "Super+L",
    [TD_SHORTCUT_SCREENSHOT] = "Print",
    [TD_SHORTCUT_WORKSPACE_PREV] = "Super+PgUp",
    [TD_SHORTCUT_WORKSPACE_NEXT] = "Super+PgDn",
};

struct td_shortcuts {
  char chords[TD_SHORTCUT_COUNT][TD_SHORTCUT_CHORD_MAX];
};

const char *td_shortcut_action(td_shortcut s) {
  if (s < 0 || s >= TD_SHORTCUT_COUNT) {
    return NULL;
  }
  return k_actions[s];
}

const char *td_shortcut_default_chord(td_shortcut s) {
  if (s < 0 || s >= TD_SHORTCUT_COUNT) {
    return NULL;
  }
  return k_chords[s];
}

int td_shortcut_parse(const char *action, td_shortcut *out) {
  if (action == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    if (strcmp(k_actions[i], action) == 0) {
      *out = (td_shortcut)i;
      return TD_OK;
    }
  }
  return TD_ERR_INVALID;
}

td_shortcuts *td_shortcuts_create(void) {
  td_shortcuts *sc = calloc(1, sizeof(*sc));
  if (sc == NULL) {
    return NULL;
  }
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    snprintf(sc->chords[i], TD_SHORTCUT_CHORD_MAX, "%s", k_chords[i]);
  }
  return sc;
}

void td_shortcuts_destroy(td_shortcuts *sc) { free(sc); }

static int chord_ok(const char *chord) {
  if (chord == NULL || chord[0] == '\0') {
    return 0;
  }
  if (strlen(chord) >= TD_SHORTCUT_CHORD_MAX) {
    return 0;
  }
  for (const char *p = chord; *p != '\0'; p++) {
    if (*p == '=' || *p == '\n' || *p == '\r') {
      return 0;
    }
  }
  return 1;
}

int td_shortcuts_set(td_shortcuts *sc, td_shortcut s, const char *chord) {
  if (sc == NULL || s < 0 || s >= TD_SHORTCUT_COUNT) {
    return TD_ERR_INVALID;
  }
  const char *use = (chord == NULL || chord[0] == '\0') ? k_chords[s] : chord;
  if (!chord_ok(use)) {
    return TD_ERR_INVALID;
  }
  snprintf(sc->chords[s], TD_SHORTCUT_CHORD_MAX, "%s", use);
  return TD_OK;
}

const char *td_shortcuts_chord(const td_shortcuts *sc, td_shortcut s) {
  if (sc == NULL || s < 0 || s >= TD_SHORTCUT_COUNT) {
    return NULL;
  }
  return sc->chords[s];
}

int td_shortcuts_from_config(td_shortcuts *sc, const td_config *cfg) {
  if (sc == NULL) {
    return TD_ERR_INVALID;
  }
  if (cfg == NULL) {
    return TD_OK;
  }
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    char key[64];
    int w = snprintf(key, sizeof(key), "shortcut-%s", k_actions[i]);
    if (w < 0 || (size_t)w >= sizeof(key)) {
      continue;
    }
    const char *v = td_config_get(cfg, key);
    if (v == NULL || v[0] == '\0') {
      continue;
    }
    td_shortcuts_set(sc, (td_shortcut)i, v); /* invalid overrides are ignored */
  }
  return TD_OK;
}

int td_shortcuts_to_text(const td_shortcuts *sc, char *out, size_t cap,
                         size_t *len) {
  if (sc == NULL || out == NULL || cap == 0 || len == NULL) {
    return TD_ERR_INVALID;
  }
  size_t used = 0;
  int overflow = 0;
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    char line[TD_SHORTCUT_CHORD_MAX + 64];
    int n = snprintf(line, sizeof(line), "%s = %s\n", sc->chords[i],
                     k_actions[i]);
    if (n < 0) {
      return TD_ERR_INVALID;
    }
    if (used + (size_t)n + 1 > cap) {
      overflow = 1;
      break;
    }
    memcpy(out + used, line, (size_t)n);
    used += (size_t)n;
  }
  out[used] = '\0';
  *len = used;
  return overflow ? TD_ERR_IO : TD_OK;
}
