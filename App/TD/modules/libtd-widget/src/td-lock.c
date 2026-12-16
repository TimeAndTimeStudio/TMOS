/* td-lock.c — lock screen + login geometry and lock state (phase M6, plan 4.6.4).
 *
 * The lock screen and the GDM-style login share a look: a centred 440x82 entry
 * with a 440x50 submit button, 44px glyphs at 6px letter-spacing and no caret, a
 * 100px user row with a 110px chip.  This is the pure geometry plus a lock
 * state machine (locked/unlocked, masked entry, failed attempts).  Pure and
 * testable.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

#define TD_LOCK_ENTRY_BYTES 256

int td_lock_glyph_advance(void) {
  return TD_LOCK_GLYPH_PX + TD_LOCK_GLYPH_SPACING;
}

int td_lock_layout(int32_t screen_w, int32_t screen_h, td_lock_boxes *out) {
  if (out == NULL || screen_w <= 0 || screen_h <= 0) {
    return TD_ERR_INVALID;
  }
  const int32_t block_h = TD_LOCK_USER_ROW_H + TD_LOCK_GAP + TD_LOCK_ENTRY_H +
                          TD_LOCK_GAP + TD_LOCK_BUTTON_H;
  int32_t x = (screen_w - TD_LOCK_ENTRY_W) / 2;
  int32_t top = (screen_h - block_h) / 2;
  if (x < 0) {
    x = 0;
  }
  if (top < 0) {
    top = 0;
  }

  td_lock_boxes b;
  b.user_row.x = x;
  b.user_row.y = top;
  b.user_row.w = TD_LOCK_ENTRY_W;
  b.user_row.h = TD_LOCK_USER_ROW_H;

  b.chip.x = x;
  b.chip.y = top;
  b.chip.w = TD_LOCK_USER_CHIP;
  b.chip.h = TD_LOCK_USER_ROW_H;

  b.entry.x = x;
  b.entry.y = top + TD_LOCK_USER_ROW_H + TD_LOCK_GAP;
  b.entry.w = TD_LOCK_ENTRY_W;
  b.entry.h = TD_LOCK_ENTRY_H;

  b.button.x = x;
  b.button.y = b.entry.y + TD_LOCK_ENTRY_H + TD_LOCK_GAP;
  b.button.w = TD_LOCK_ENTRY_W;
  b.button.h = TD_LOCK_BUTTON_H;

  *out = b;
  return TD_OK;
}

struct td_lock {
  td_lock_phase phase;
  char entry[TD_LOCK_ENTRY_BYTES];
  size_t len; /* bytes used */
  int attempts;
};

td_lock *td_lock_create(void) { return calloc(1, sizeof(td_lock)); }

void td_lock_destroy(td_lock *l) { free(l); }

int td_lock_phase_of(const td_lock *l) {
  return l != NULL ? (int)l->phase : (int)TD_LOCK_UNLOCKED;
}

int td_lock_is_locked(const td_lock *l) {
  return l != NULL && l->phase == TD_LOCK_LOCKED;
}

static void lock_clear_entry(td_lock *l) {
  l->len = 0;
  l->entry[0] = '\0';
}

int td_lock_lock(td_lock *l) {
  if (l == NULL) {
    return TD_ERR_INVALID;
  }
  l->phase = TD_LOCK_LOCKED;
  l->attempts = 0;
  lock_clear_entry(l);
  return TD_OK;
}

int td_lock_unlock(td_lock *l) {
  if (l == NULL) {
    return TD_ERR_INVALID;
  }
  l->phase = TD_LOCK_UNLOCKED;
  lock_clear_entry(l);
  return TD_OK;
}

static int utf8_encode(uint32_t cp, unsigned char out[4]) {
  if (cp < 0x80) {
    out[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (unsigned char)(0xC0 | (cp >> 6));
    out[1] = (unsigned char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (unsigned char)(0xE0 | (cp >> 12));
    out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (unsigned char)(0xF0 | (cp >> 18));
  out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (unsigned char)(0x80 | (cp & 0x3F));
  return 4;
}

int td_lock_type(td_lock *l, uint32_t codepoint) {
  if (l == NULL || codepoint == 0 || codepoint > 0x10FFFF ||
      (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
    return TD_ERR_INVALID;
  }
  unsigned char enc[4];
  int n = utf8_encode(codepoint, enc);
  if (l->len + (size_t)n >= sizeof(l->entry)) {
    return TD_ERR_NOMEM;
  }
  memcpy(l->entry + l->len, enc, (size_t)n);
  l->len += (size_t)n;
  l->entry[l->len] = '\0';
  return TD_OK;
}

int td_lock_backspace(td_lock *l) {
  if (l == NULL) {
    return TD_ERR_INVALID;
  }
  if (l->len == 0) {
    return TD_OK;
  }
  /* Drop trailing continuation bytes, then the lead byte. */
  size_t i = l->len;
  while (i > 0 && ((unsigned char)l->entry[i - 1] & 0xC0) == 0x80) {
    i--;
  }
  if (i > 0) {
    i--;
  }
  l->len = i;
  l->entry[i] = '\0';
  return TD_OK;
}

int td_lock_clear(td_lock *l) {
  if (l == NULL) {
    return TD_ERR_INVALID;
  }
  lock_clear_entry(l);
  return TD_OK;
}

int td_lock_length(const td_lock *l) {
  if (l == NULL) {
    return -1;
  }
  int glyphs = 0;
  for (size_t i = 0; i < l->len; i++) {
    if (((unsigned char)l->entry[i] & 0xC0) != 0x80) {
      glyphs++;
    }
  }
  return glyphs;
}

const char *td_lock_entry(const td_lock *l) { return l != NULL ? l->entry : ""; }

int td_lock_submit(td_lock *l, const char *expected) {
  if (l == NULL) {
    return TD_ERR_INVALID;
  }
  if (expected == NULL) {
    expected = "";
  }
  int ok = strcmp(l->entry, expected) == 0;
  lock_clear_entry(l);
  if (ok) {
    l->phase = TD_LOCK_UNLOCKED;
    l->attempts = 0;
    return TD_LOCK_AUTH_OK;
  }
  l->phase = TD_LOCK_LOCKED;
  l->attempts++;
  return TD_LOCK_AUTH_FAIL;
}

int td_lock_attempts(const td_lock *l) { return l != NULL ? l->attempts : -1; }
