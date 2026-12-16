/* td-clipboard-ui.c — clipboard history panel model (phase M7).
 *
 * A pure model for the clipboard popup: the last few copied texts, newest
 * first, with pinning, a keyboard selection and a one-line label for drawing.
 * The compositor's server-owned clipboard store (libtd-wayland td-clipboard)
 * feeds this; keeping it here means the list/selection logic is fixture
 * testable without a display.  No I/O in this file.
 */
#include "td-widget.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

typedef struct {
  char text[TD_CLIPUI_TEXT_MAX];
  char mime[TD_CLIPUI_TEXT_MAX];
  int pinned;
} td_clipui_entry;

struct td_clipui {
  td_clipui_entry entries[TD_CLIPUI_MAX];
  uint32_t count;
  int selected; /* -1 when nothing is selected */
};

td_clipui *td_clipui_create(void) {
  td_clipui *c = (td_clipui *)calloc(1, sizeof(*c));
  if (c == NULL) {
    return NULL;
  }
  c->selected = -1;
  return c;
}

void td_clipui_destroy(td_clipui *c) {
  free(c);
}

uint32_t td_clipui_count(const td_clipui *c) {
  return c == NULL ? 0 : c->count;
}

const char *td_clipui_text(const td_clipui *c, uint32_t i) {
  if (c == NULL || i >= c->count) {
    return NULL;
  }
  return c->entries[i].text;
}

const char *td_clipui_mime(const td_clipui *c, uint32_t i) {
  if (c == NULL || i >= c->count) {
    return NULL;
  }
  return c->entries[i].mime;
}

int td_clipui_pinned(const td_clipui *c, uint32_t i) {
  if (c == NULL || i >= c->count) {
    return -1;
  }
  return c->entries[i].pinned;
}

static void entry_init(td_clipui_entry *e, const char *mime, const char *text,
                       int pinned) {
  memset(e, 0, sizeof(*e));
  snprintf(e->text, sizeof(e->text), "%s", text);
  if (mime != NULL && mime[0] != '\0') {
    snprintf(e->mime, sizeof(e->mime), "%s", mime);
  } else {
    snprintf(e->mime, sizeof(e->mime), "text/plain");
  }
  e->pinned = pinned;
}

int td_clipui_publish(td_clipui *c, const char *mime, const char *text) {
  if (c == NULL || text == NULL || text[0] == '\0' ||
      strlen(text) >= TD_CLIPUI_TEXT_MAX) {
    return TD_ERR_INVALID;
  }
  /* Move an identical existing text to the top, keeping its pinned flag. */
  int pinned = 0;
  uint32_t existing = c->count;
  for (uint32_t i = 0; i < c->count; i++) {
    if (strcmp(c->entries[i].text, text) == 0) {
      existing = i;
      pinned = c->entries[i].pinned;
      break;
    }
  }
  if (existing < c->count) {
    for (uint32_t i = existing; i + 1 < c->count; i++) {
      c->entries[i] = c->entries[i + 1];
    }
    c->count--;
  } else if (c->count >= TD_CLIPUI_MAX) {
    /* Drop the oldest unpinned entry; refuse when everything is pinned. */
    uint32_t drop = c->count;
    for (uint32_t i = c->count; i > 0; i--) {
      if (!c->entries[i - 1].pinned) {
        drop = i - 1;
        break;
      }
    }
    if (drop == c->count) {
      return TD_ERR_BUSY;
    }
    for (uint32_t i = drop; i + 1 < c->count; i++) {
      c->entries[i] = c->entries[i + 1];
    }
    c->count--;
  }
  /* Shift down and insert the new entry at the top. */
  for (uint32_t i = c->count; i > 0; i--) {
    c->entries[i] = c->entries[i - 1];
  }
  entry_init(&c->entries[0], mime, text, pinned);
  c->count++;
  if (c->selected >= 0) {
    c->selected = 0;
  }
  return TD_OK;
}

int td_clipui_pin(td_clipui *c, uint32_t i, int on) {
  if (c == NULL || i >= c->count) {
    return TD_ERR_NOTFOUND;
  }
  c->entries[i].pinned = on ? 1 : 0;
  return TD_OK;
}

int td_clipui_clear(td_clipui *c) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  uint32_t w = 0;
  for (uint32_t i = 0; i < c->count; i++) {
    if (c->entries[i].pinned) {
      c->entries[w++] = c->entries[i];
    }
  }
  c->count = w;
  c->selected = -1;
  return TD_OK;
}

int td_clipui_select(td_clipui *c, uint32_t i) {
  if (c == NULL || i >= c->count) {
    return TD_ERR_NOTFOUND;
  }
  c->selected = (int)i;
  return TD_OK;
}

int td_clipui_move(td_clipui *c, int delta) {
  if (c == NULL || c->count == 0) {
    return -1;
  }
  int n = (int)c->count;
  int cur = c->selected < 0 ? 0 : c->selected;
  int next = (cur + delta) % n;
  if (next < 0) {
    next += n;
  }
  c->selected = next;
  return next;
}

int td_clipui_selected(const td_clipui *c) {
  return c == NULL ? -1 : c->selected;
}

int td_clipui_activate(td_clipui *c, char *buf, size_t n) {
  if (c == NULL || buf == NULL || n == 0) {
    return TD_ERR_INVALID;
  }
  if (c->selected < 0 || (uint32_t)c->selected >= c->count) {
    return TD_ERR_NOTFOUND;
  }
  snprintf(buf, n, "%s", c->entries[c->selected].text);
  return TD_OK;
}

int td_clipui_label(const td_clipui *c, uint32_t i, char *buf, size_t n) {
  if (c == NULL || buf == NULL || n == 0 || i >= c->count) {
    return -1;
  }
  /* Collapse line breaks/tabs to spaces first. */
  char flat[TD_CLIPUI_TEXT_MAX];
  size_t len = 0;
  for (const char *p = c->entries[i].text; *p != '\0'; p++) {
    char ch = *p;
    if (ch == '\n' || ch == '\r' || ch == '\t') {
      ch = ' ';
    }
    flat[len++] = ch;
  }
  flat[len] = '\0';
  if (len >= n) {
    if (n <= 3) {
      memset(buf, '.', n - 1);
      buf[n - 1] = '\0';
    } else {
      memcpy(buf, flat, n - 4);
      memcpy(buf + n - 4, "...", 3);
      buf[n - 1] = '\0';
    }
  } else {
    memcpy(buf, flat, len + 1);
  }
  return (int)len;
}
