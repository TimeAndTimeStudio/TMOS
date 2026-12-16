/* td-kbd.c — keyboard layout en/th + toggle (phase M5, plan §7; td-settingsd).
 *
 * TD ships two keyboard layouts, English and Thai, switched with Ctrl+Space
 * (`grp:ctrl_space_toggle`).  This is the pure state: the active layout, a
 * toggle, and the chord matcher.  Pure and testable.
 */
#include "td-config.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_kbd {
  td_kbd_layout active;
};

static int ascii_lower(int c) {
  return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

const char *td_kbd_layout_name(td_kbd_layout l) {
  switch (l) {
  case TD_KBD_EN:
    return "en";
  case TD_KBD_TH:
    return "th";
  }
  return NULL;
}

const char *td_kbd_layout_xkb(td_kbd_layout l) {
  switch (l) {
  case TD_KBD_EN:
    return "us";
  case TD_KBD_TH:
    return "th";
  }
  return NULL;
}

/* Case-insensitive whole-string equality. */
static int ieq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b)) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

int td_kbd_layout_parse(const char *s, td_kbd_layout *out) {
  if (s == NULL || out == NULL || s[0] == '\0') {
    return TD_ERR_INVALID;
  }
  /* Only the primary subtag matters ("th_TH", "th-TH", "en.UTF-8", ...). */
  char buf[8];
  size_t n = 0;
  while (s[n] != '\0' && s[n] != '_' && s[n] != '-' && s[n] != '.' &&
         s[n] != '@') {
    if (n + 1 >= sizeof(buf)) {
      return TD_ERR_INVALID;
    }
    buf[n] = s[n];
    n++;
  }
  buf[n] = '\0';
  if (ieq(buf, "en") || ieq(buf, "us")) {
    *out = TD_KBD_EN;
    return TD_OK;
  }
  if (ieq(buf, "th")) {
    *out = TD_KBD_TH;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

td_kbd *td_kbd_create(void) { return calloc(1, sizeof(td_kbd)); }

void td_kbd_destroy(td_kbd *k) { free(k); }

td_kbd_layout td_kbd_active(const td_kbd *k) {
  return k != NULL ? k->active : TD_KBD_EN;
}

int td_kbd_select(td_kbd *k, td_kbd_layout l) {
  if (k == NULL || (l != TD_KBD_EN && l != TD_KBD_TH)) {
    return TD_ERR_INVALID;
  }
  k->active = l;
  return TD_OK;
}

int td_kbd_toggle(td_kbd *k) {
  if (k == NULL) {
    return TD_ERR_INVALID;
  }
  k->active = (k->active == TD_KBD_EN) ? TD_KBD_TH : TD_KBD_EN;
  return (int)k->active;
}

int td_kbd_other(td_kbd_layout l) {
  if (l == TD_KBD_EN) {
    return TD_KBD_TH;
  }
  if (l == TD_KBD_TH) {
    return TD_KBD_EN;
  }
  return TD_ERR_INVALID;
}

int td_kbd_is_toggle(int ctrl_down, uint16_t keycode) {
  return ctrl_down && keycode == TD_KBD_TOGGLE_KEYCODE;
}

int td_kbd_layout_from_config(const td_config *cfg, td_kbd_layout *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = td_config_get(cfg, "keyboard-layout");
  td_kbd_layout parsed = TD_KBD_EN;
  if (v != NULL && td_kbd_layout_parse(v, &parsed) == TD_OK) {
    *out = parsed;
  } else {
    *out = TD_KBD_EN;
  }
  return TD_OK;
}
