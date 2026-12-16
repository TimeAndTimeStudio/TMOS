/* td-keymap.c — shell key bindings + Super-tap (phase M4/M5, plan 4.6.2/4.6.3).
 *
 * The shell turns key events into shell actions.  Bindings are
 * (modifiers, evdev keycode) -> action; Super+A opens the Control Center,
 * Super+C launches TMC, Super+L locks, Print screenshots, and Super+PgUp/PgDn
 * switch workspaces.  A "Super tap" (Super pressed and released with nothing in
 * between) toggles Overview.  The table can be built from a config-style
 * `chord = action` text.  Pure and testable.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_binding {
  uint32_t mods;
  uint16_t keycode;
  td_action action;
};

struct td_keymap {
  struct td_binding *items;
  size_t count;
  size_t cap;
};

td_keymap *td_keymap_create(void) { return calloc(1, sizeof(td_keymap)); }

void td_keymap_destroy(td_keymap *m) {
  if (m == NULL) {
    return;
  }
  free(m->items);
  free(m);
}

static int keymap_push(td_keymap *m, uint32_t mods, uint16_t keycode,
                       td_action action) {
  /* Replace an existing binding for the same chord. */
  for (size_t i = 0; i < m->count; i++) {
    if (m->items[i].mods == mods && m->items[i].keycode == keycode) {
      m->items[i].action = action;
      return TD_OK;
    }
  }
  if (m->count == m->cap) {
    size_t ncap = m->cap == 0 ? 8 : m->cap * 2;
    struct td_binding *ni = realloc(m->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      return TD_ERR_NOMEM;
    }
    m->items = ni;
    m->cap = ncap;
  }
  m->items[m->count].mods = mods;
  m->items[m->count].keycode = keycode;
  m->items[m->count].action = action;
  m->count++;
  return TD_OK;
}

int td_keymap_add(td_keymap *m, uint32_t mods, uint16_t keycode,
                  td_action action) {
  if (m == NULL || action == TD_ACTION_NONE) {
    return TD_ERR_INVALID;
  }
  return keymap_push(m, mods, keycode, action);
}

td_keymap *td_keymap_default(void) {
  td_keymap *m = td_keymap_create();
  if (m == NULL) {
    return NULL;
  }
  if (keymap_push(m, TD_MOD_SUPER, TD_KEY_A, TD_ACTION_CONTROL_CENTER) !=
          TD_OK ||
      keymap_push(m, TD_MOD_SUPER, TD_KEY_C, TD_ACTION_LAUNCH_TMC) != TD_OK ||
      keymap_push(m, TD_MOD_SUPER, TD_KEY_L, TD_ACTION_LOCK) != TD_OK ||
      keymap_push(m, TD_MOD_NONE, TD_KEY_PRINT, TD_ACTION_SCREENSHOT) != TD_OK ||
      keymap_push(m, TD_MOD_SUPER, TD_KEY_PGUP, TD_ACTION_WORKSPACE_PREV) !=
          TD_OK ||
      keymap_push(m, TD_MOD_SUPER, TD_KEY_PGDN, TD_ACTION_WORKSPACE_NEXT) !=
          TD_OK) {
    td_keymap_destroy(m);
    return NULL;
  }
  return m;
}

td_action td_keymap_lookup(const td_keymap *m, uint32_t mods,
                           uint16_t keycode) {
  if (m == NULL) {
    return TD_ACTION_NONE;
  }
  for (size_t i = 0; i < m->count; i++) {
    if (m->items[i].mods == mods && m->items[i].keycode == keycode) {
      return m->items[i].action;
    }
  }
  return TD_ACTION_NONE;
}

uint64_t td_keymap_count(const td_keymap *m) {
  return m != NULL ? (uint64_t)m->count : 0;
}

const char *td_action_name(td_action a) {
  switch (a) {
  case TD_ACTION_NONE:
    return "none";
  case TD_ACTION_OVERVIEW_TOGGLE:
    return "overview-toggle";
  case TD_ACTION_CONTROL_CENTER:
    return "control-center";
  case TD_ACTION_LOCK:
    return "lock";
  case TD_ACTION_SCREENSHOT:
    return "screenshot";
  case TD_ACTION_LAUNCH_TMC:
    return "launch-tmc";
  case TD_ACTION_WORKSPACE_NEXT:
    return "workspace-next";
  case TD_ACTION_WORKSPACE_PREV:
    return "workspace-prev";
  }
  return NULL;
}

int td_action_parse(const char *name, td_action *out) {
  if (name == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i <= TD_ACTION_WORKSPACE_PREV; i++) {
    const char *n = td_action_name((td_action)i);
    if (n != NULL && strcmp(n, name) == 0) {
      *out = (td_action)i;
      return TD_OK;
    }
  }
  return TD_ERR_INVALID;
}

/* --------------------------------------------------------- key name table */

struct keyname {
  const char *name;
  uint16_t code;
};

static const struct keyname k_keys[] = {
    /* Letters (evdev codes). */
    {"a", 30},  {"b", 48},  {"c", 46},  {"d", 32},  {"e", 18},  {"f", 33},
    {"g", 34},  {"h", 35},  {"i", 23},  {"j", 36},  {"k", 37},  {"l", 38},
    {"m", 50},  {"n", 49},  {"o", 24},  {"p", 25},  {"q", 16},  {"r", 19},
    {"s", 31},  {"t", 20},  {"u", 22},  {"v", 47},  {"w", 17},  {"x", 45},
    {"y", 21},  {"z", 44},
    /* Digits. */
    {"1", 2},   {"2", 3},   {"3", 4},   {"4", 5},   {"5", 6},
    {"6", 7},   {"7", 8},   {"8", 9},   {"9", 10},  {"0", 11},
    /* Named keys. */
    {"print", 210},  {"sysrq", 99},   {"pgup", 104}, {"prior", 104},
    {"pgdn", 109},   {"next", 109},   {"super", 125}, {"meta", 125},
    {"space", 57},   {"tab", 15},     {"enter", 28},  {"return", 28},
    {"escape", 1},   {"esc", 1},
};

static int ascii_lower(int c) {
  return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

int td_key_parse(const char *name, uint16_t *out) {
  if (name == NULL || out == NULL || name[0] == '\0') {
    return TD_ERR_INVALID;
  }
  /* A single character: lower-case it into the letters/digits table. */
  if (name[1] == '\0') {
    char buf[2];
    buf[0] = (char)ascii_lower((unsigned char)name[0]);
    buf[1] = '\0';
    for (size_t i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
      if (k_keys[i].name[1] == '\0' && k_keys[i].name[0] == buf[0]) {
        *out = k_keys[i].code;
        return TD_OK;
      }
    }
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
    const char *n = k_keys[i].name;
    size_t k = 0;
    while (n[k] != '\0' && name[k] != '\0' &&
           ascii_lower((unsigned char)name[k]) == n[k]) {
      k++;
    }
    if (n[k] == '\0' && name[k] == '\0') {
      *out = k_keys[i].code;
      return TD_OK;
    }
  }
  return TD_ERR_INVALID;
}

/* ------------------------------------------------------------- chord parse */

struct modname {
  const char *name;
  uint32_t bit;
};

static const struct modname k_mods[] = {
    {"shift", TD_MOD_SHIFT},
    {"ctrl", TD_MOD_CTRL},
    {"control", TD_MOD_CTRL},
    {"alt", TD_MOD_ALT},
    {"super", TD_MOD_SUPER},
    {"meta", TD_MOD_SUPER},
};

/* Whole-token, case-insensitive modifier lookup. */
static int mod_lookup(const char *tok, size_t n, uint32_t *bit) {
  for (size_t i = 0; i < sizeof(k_mods) / sizeof(k_mods[0]); i++) {
    const char *mn = k_mods[i].name;
    if (strlen(mn) != n) {
      continue;
    }
    size_t k = 0;
    while (k < n && ascii_lower((unsigned char)tok[k]) == mn[k]) {
      k++;
    }
    if (k == n) {
      *bit = k_mods[i].bit;
      return 1;
    }
  }
  return 0;
}

int td_chord_parse(const char *spec, uint32_t *mods, uint16_t *keycode) {
  if (spec == NULL || mods == NULL || keycode == NULL || spec[0] == '\0') {
    return TD_ERR_INVALID;
  }
  uint32_t bits = 0;
  uint16_t key = 0;
  int have_key = 0;

  size_t i = 0;
  size_t len = strlen(spec);
  while (i <= len) {
    size_t start = i;
    while (i < len && spec[i] != '+') {
      i++;
    }
    size_t tok_len = i - start;
    if (tok_len == 0) {
      return TD_ERR_INVALID; /* empty token ("+a", "a+", "a++b") */
    }
    const char *tok = spec + start;
    int last = (i == len);
    uint32_t bit = 0;
    if (!last && mod_lookup(tok, tok_len, &bit)) {
      bits |= bit;
    } else {
      /* The final token (or a non-modifier) is the key. */
      if (have_key) {
        return TD_ERR_INVALID; /* two key tokens */
      }
      char namebuf[32];
      if (tok_len >= sizeof(namebuf)) {
        return TD_ERR_INVALID;
      }
      memcpy(namebuf, tok, tok_len);
      namebuf[tok_len] = '\0';
      if (td_key_parse(namebuf, &key) != TD_OK) {
        return TD_ERR_INVALID;
      }
      have_key = 1;
    }
    if (last) {
      break;
    }
    i++; /* skip '+' */
  }
  if (!have_key) {
    return TD_ERR_INVALID; /* modifiers only */
  }
  *mods = bits;
  *keycode = key;
  return TD_OK;
}

/* -------------------------------------------------------------- keymap parse */

static void keymap_clear(td_keymap *m) {
  free(m->items);
  m->items = NULL;
  m->count = 0;
  m->cap = 0;
}

int td_keymap_parse(td_keymap *m, const char *text, size_t len) {
  if (m == NULL || (text == NULL && len != 0)) {
    return TD_ERR_INVALID;
  }
  /* Parse into a scratch map so a malformed input leaves `m` untouched. */
  td_keymap scratch;
  scratch.items = NULL;
  scratch.count = 0;
  scratch.cap = 0;

  size_t i = 0;
  while (i < len) {
    size_t line_start = i;
    while (i < len && text[i] != '\n') {
      i++;
    }
    size_t line_end = i;
    if (i < len) {
      i++;
    }
    if (line_end > line_start && text[line_end - 1] == '\r') {
      line_end--;
    }
    /* Trim ASCII spaces/tabs. */
    size_t b = line_start;
    while (b < line_end && (text[b] == ' ' || text[b] == '\t')) {
      b++;
    }
    size_t e = line_end;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '\t')) {
      e--;
    }
    if (b == e) {
      continue; /* blank */
    }
    if (text[b] == '#') {
      continue; /* comment */
    }
    size_t eq = (size_t)-1;
    for (size_t k = b; k < e; k++) {
      if (text[k] == '=') {
        eq = k;
        break;
      }
    }
    if (eq == (size_t)-1) {
      keymap_clear(&scratch);
      return TD_ERR_INVALID;
    }
    /* chord (trimmed) */
    size_t cb = b;
    size_t ce = eq;
    while (cb < ce && (text[cb] == ' ' || text[cb] == '\t')) {
      cb++;
    }
    while (ce > cb && (text[ce - 1] == ' ' || text[ce - 1] == '\t')) {
      ce--;
    }
    /* action (trimmed) */
    size_t ab = eq + 1;
    size_t ae = e;
    while (ab < ae && (text[ab] == ' ' || text[ab] == '\t')) {
      ab++;
    }
    while (ae > ab && (text[ae - 1] == ' ' || text[ae - 1] == '\t')) {
      ae--;
    }
    if (cb == ce || ab == ae) {
      keymap_clear(&scratch);
      return TD_ERR_INVALID;
    }
    char chord[64];
    char action[64];
    if (ce - cb >= sizeof(chord) || ae - ab >= sizeof(action)) {
      keymap_clear(&scratch);
      return TD_ERR_INVALID;
    }
    memcpy(chord, text + cb, ce - cb);
    chord[ce - cb] = '\0';
    memcpy(action, text + ab, ae - ab);
    action[ae - ab] = '\0';

    uint32_t mods = 0;
    uint16_t key = 0;
    td_action act = TD_ACTION_NONE;
    if (td_chord_parse(chord, &mods, &key) != TD_OK ||
        td_action_parse(action, &act) != TD_OK ||
        keymap_push(&scratch, mods, key, act) != TD_OK) {
      keymap_clear(&scratch);
      return TD_ERR_INVALID;
    }
  }

  /* Success: replace `m`'s state with the scratch. */
  keymap_clear(m);
  m->items = scratch.items;
  m->count = scratch.count;
  m->cap = scratch.cap;
  return TD_OK;
}

/* ---------------------------------------------------------- Super tap */

struct td_super_tap {
  int held;
  int cancelled;
  uint64_t down_ns;
};

td_super_tap *td_super_tap_create(void) {
  return calloc(1, sizeof(td_super_tap));
}

void td_super_tap_destroy(td_super_tap *t) { free(t); }

int td_super_tap_press(td_super_tap *t, uint64_t now_ns) {
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  t->held = 1;
  t->cancelled = 0;
  t->down_ns = now_ns;
  return TD_OK;
}

int td_super_tap_other(td_super_tap *t) {
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  if (t->held) {
    t->cancelled = 1;
  }
  return TD_OK;
}

int td_super_tap_release(td_super_tap *t, uint64_t now_ns) {
  (void)now_ns;
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  int was_tap = t->held && !t->cancelled;
  t->held = 0;
  t->cancelled = 0;
  return was_tap;
}

int td_super_tap_active(const td_super_tap *t) {
  return t != NULL && t->held;
}
