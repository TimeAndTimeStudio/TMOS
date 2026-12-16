/* td-entry.c — single-line text entry (phase M4, plan 4.6).
 *
 * A small editable text model for the shell's entry fields (search, login,
 * polkit): a byte buffer with a caret that moves by UTF-8 code point, so a
 * backspace never splits a multi-byte character.  Password entries mask the
 * value.  Pure and testable.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_entry {
  td_rect rect;
  int has_rect;
  int focused;
  int password;
  char *text;
  int32_t len;
  int32_t cap;
  int32_t caret;
};

static int is_continuation(unsigned char b) { return (b & 0xC0) == 0x80; }

static int32_t count_codepoints(const char *s, int32_t len) {
  int32_t n = 0;
  for (int32_t i = 0; i < len; i++) {
    if (!is_continuation((unsigned char)s[i])) {
      n++;
    }
  }
  return n;
}

td_entry *td_entry_create(void) { return calloc(1, sizeof(td_entry)); }

void td_entry_destroy(td_entry *e) {
  if (e == NULL) {
    return;
  }
  free(e->text);
  free(e);
}

static int ensure_cap(td_entry *e, int32_t need) {
  if (need <= e->cap) {
    return TD_OK;
  }
  int32_t ncap = e->cap == 0 ? 32 : e->cap;
  while (ncap < need) {
    ncap *= 2;
  }
  char *nt = realloc(e->text, (size_t)ncap);
  if (nt == NULL) {
    return TD_ERR_NOMEM;
  }
  e->text = nt;
  e->cap = ncap;
  return TD_OK;
}

int td_entry_set_rect(td_entry *e, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (e == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  e->rect.x = x;
  e->rect.y = y;
  e->rect.w = w;
  e->rect.h = h;
  e->has_rect = 1;
  return TD_OK;
}

int td_entry_rect(const td_entry *e, td_rect *out) {
  if (e == NULL || out == NULL || !e->has_rect) {
    return TD_ERR_INVALID;
  }
  *out = e->rect;
  return TD_OK;
}

int td_entry_hit(const td_entry *e, int32_t x, int32_t y) {
  return e != NULL && e->has_rect && td_rect_contains(&e->rect, x, y);
}

int td_entry_set_focus(td_entry *e, int focused) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  e->focused = focused != 0;
  return TD_OK;
}

int td_entry_focused(const td_entry *e) { return e != NULL && e->focused; }

int td_entry_insert(td_entry *e, const char *utf8) {
  if (e == NULL || utf8 == NULL) {
    return TD_ERR_INVALID;
  }
  int32_t n = (int32_t)strlen(utf8);
  if (n == 0) {
    return TD_OK;
  }
  if (ensure_cap(e, e->len + n + 1) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  /* A freshly allocated buffer is not zeroed: make sure the string is
   * terminated before shifting the tail. */
  if (e->len == 0) {
    e->text[0] = '\0';
  }
  /* Shift the tail (including the NUL) right. */
  memmove(e->text + e->caret + n, e->text + e->caret,
          (size_t)(e->len - e->caret + 1));
  memcpy(e->text + e->caret, utf8, (size_t)n);
  e->len += n;
  e->caret += n;
  return TD_OK;
}

int td_entry_backspace(td_entry *e) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  if (e->caret == 0) {
    return TD_OK;
  }
  int32_t i = e->caret - 1;
  while (i > 0 && is_continuation((unsigned char)e->text[i])) {
    i--;
  }
  memmove(e->text + i, e->text + e->caret,
          (size_t)(e->len - e->caret + 1));
  e->len -= (e->caret - i);
  e->caret = i;
  return TD_OK;
}

int td_entry_delete(td_entry *e) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  if (e->caret >= e->len) {
    return TD_OK;
  }
  int32_t j = e->caret + 1;
  while (j < e->len && is_continuation((unsigned char)e->text[j])) {
    j++;
  }
  memmove(e->text + e->caret, e->text + j, (size_t)(e->len - j + 1));
  e->len -= (j - e->caret);
  return TD_OK;
}

int td_entry_move_caret(td_entry *e, int delta) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  int32_t c = e->caret;
  if (delta > 0) {
    for (int k = 0; k < delta && c < e->len; k++) {
      c++;
      while (c < e->len && is_continuation((unsigned char)e->text[c])) {
        c++;
      }
    }
  } else {
    for (int k = 0; k < -delta && c > 0; k++) {
      c--;
      while (c > 0 && is_continuation((unsigned char)e->text[c])) {
        c--;
      }
    }
  }
  e->caret = c;
  return TD_OK;
}

int td_entry_set_caret(td_entry *e, int32_t index) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  if (index < 0) {
    index = 0;
  } else if (index > e->len) {
    index = e->len;
  }
  /* Snap down to a code-point boundary. */
  while (index > 0 && index < e->len &&
         is_continuation((unsigned char)e->text[index])) {
    index--;
  }
  e->caret = index;
  return TD_OK;
}

int32_t td_entry_caret(const td_entry *e) { return e != NULL ? e->caret : -1; }

const char *td_entry_text(const td_entry *e) {
  return (e != NULL && e->text != NULL) ? e->text : "";
}

int32_t td_entry_length(const td_entry *e) { return e != NULL ? e->len : 0; }

int32_t td_entry_codepoints(const td_entry *e) {
  return e != NULL ? count_codepoints(e->text ? e->text : "", e->len) : 0;
}

int td_entry_clear(td_entry *e) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  e->len = 0;
  e->caret = 0;
  if (e->text != NULL) {
    e->text[0] = '\0';
  }
  return TD_OK;
}

int td_entry_set_password(td_entry *e, int password) {
  if (e == NULL) {
    return TD_ERR_INVALID;
  }
  e->password = password != 0;
  return TD_OK;
}

int td_entry_is_password(const td_entry *e) {
  return e != NULL && e->password;
}

int td_entry_display(const td_entry *e, char *buf, size_t n) {
  if (e == NULL || buf == NULL || n == 0) {
    return TD_ERR_INVALID;
  }
  if (e->password) {
    int32_t cps = count_codepoints(e->text ? e->text : "", e->len);
    if ((size_t)cps + 1 > n) {
      return TD_ERR_INVALID;
    }
    for (int32_t i = 0; i < cps; i++) {
      buf[i] = '*';
    }
    buf[cps] = '\0';
    return (int)cps;
  }
  if ((size_t)e->len + 1 > n) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, e->text ? e->text : "", (size_t)e->len);
  buf[e->len] = '\0';
  return (int)e->len;
}
