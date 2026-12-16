/* td-clipboard.c — server-owned clipboard/primary-selection store (phase M7).
 *
 * The core data-device path forwards wl_data_offer.receive straight to the
 * source client, so clipboard contents vanish when that client exits.  This
 * store is the compositor's own copy of the selection: mime -> bytes for the
 * regular and primary selections plus a small newest-first text history that a
 * clipboard UI can show and restore.  It is a pure model (no Wayland objects),
 * so it is fixture-testable.
 */
#include "td-wayland.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"
#include "td-wl-write.h"

typedef struct {
  char mime[TD_CLIPBOARD_MIME_MAX];
  unsigned char *data;
  size_t len;
} td_clip_entry;

typedef struct {
  char mime[TD_CLIPBOARD_MIME_MAX];
  char *text;
  size_t len;
} td_clip_hist_entry;

struct td_clipboard {
  td_clip_entry entries[TD_CLIPBOARD_MAX_MIME];
  size_t count;
  td_clip_entry primary[TD_CLIPBOARD_MAX_MIME];
  size_t primary_count;
  td_clip_hist_entry hist[TD_CLIPBOARD_HISTORY_MAX];
  size_t hist_count;
};

static int is_text_mime(const char *mime) {
  return strncmp(mime, "text/plain", 10) == 0;
}

static void free_entry(td_clip_entry *e) {
  free(e->data);
  e->data = NULL;
  e->len = 0;
  e->mime[0] = '\0';
}

static int mime_valid(const char *mime) {
  return mime != NULL && mime[0] != '\0' &&
         strlen(mime) < TD_CLIPBOARD_MIME_MAX;
}

static int set_entry(td_clip_entry *table, size_t *count, const char *mime,
                     const void *data, size_t len) {
  for (size_t i = 0; i < *count; i++) {
    if (strcmp(table[i].mime, mime) != 0) {
      continue;
    }
    unsigned char *copy = malloc(len == 0 ? 1 : len);
    if (copy == NULL) {
      return TD_ERR_NOMEM;
    }
    if (len > 0) {
      memcpy(copy, data, len);
    }
    free(table[i].data);
    table[i].data = copy;
    table[i].len = len;
    return TD_OK;
  }
  if (*count >= TD_CLIPBOARD_MAX_MIME) {
    return TD_ERR_NOMEM;
  }
  unsigned char *copy = malloc(len == 0 ? 1 : len);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  if (len > 0) {
    memcpy(copy, data, len);
  }
  td_clip_entry *e = &table[*count];
  snprintf(e->mime, sizeof(e->mime), "%s", mime);
  e->data = copy;
  e->len = len;
  (*count)++;
  return TD_OK;
}

static void hist_push(td_clipboard *cb, const char *mime, const void *data,
                      size_t len) {
  if (cb->hist_count > 0) {
    const td_clip_hist_entry *top = &cb->hist[0];
    if (strcmp(top->mime, mime) == 0 && top->len == len &&
        (len == 0 || memcmp(top->text, data, len) == 0)) {
      return; /* collapse consecutive duplicates */
    }
  }
  size_t keep = cb->hist_count;
  if (keep == TD_CLIPBOARD_HISTORY_MAX) {
    keep = TD_CLIPBOARD_HISTORY_MAX - 1;
    free(cb->hist[TD_CLIPBOARD_HISTORY_MAX - 1].text);
  }
  for (size_t i = keep; i > 0; i--) {
    cb->hist[i] = cb->hist[i - 1];
  }
  char *copy = malloc(len == 0 ? 1 : len);
  if (copy == NULL) {
    return; /* history is best-effort; the selection still holds the data */
  }
  if (len > 0) {
    memcpy(copy, data, len);
  }
  snprintf(cb->hist[0].mime, sizeof(cb->hist[0].mime), "%s", mime);
  cb->hist[0].text = copy;
  cb->hist[0].len = len;
  if (cb->hist_count < TD_CLIPBOARD_HISTORY_MAX) {
    cb->hist_count++;
  }
}

td_clipboard *td_clipboard_create(void) {
  return calloc(1, sizeof(td_clipboard));
}

void td_clipboard_destroy(td_clipboard *cb) {
  if (cb == NULL) {
    return;
  }
  for (size_t i = 0; i < cb->count; i++) {
    free_entry(&cb->entries[i]);
  }
  for (size_t i = 0; i < cb->primary_count; i++) {
    free_entry(&cb->primary[i]);
  }
  for (size_t i = 0; i < cb->hist_count; i++) {
    free(cb->hist[i].text);
  }
  free(cb);
}

int td_clipboard_set(td_clipboard *cb, int primary, const char *mime,
                     const void *data, size_t len) {
  if (cb == NULL || !mime_valid(mime) || (data == NULL && len > 0) ||
      len > TD_CLIPBOARD_MAX_DATA) {
    return TD_ERR_INVALID;
  }
  if (len == 0 && data == NULL) {
    data = "";
  }
  int rc;
  if (primary != 0) {
    rc = set_entry(cb->primary, &cb->primary_count, mime, data, len);
  } else {
    rc = set_entry(cb->entries, &cb->count, mime, data, len);
    if (rc == TD_OK && is_text_mime(mime)) {
      hist_push(cb, mime, data, len);
    }
  }
  return rc;
}

int td_clipboard_get(const td_clipboard *cb, int primary, const char *mime,
                     void *out, size_t cap, size_t *out_len) {
  if (cb == NULL || mime == NULL) {
    return TD_ERR_INVALID;
  }
  const td_clip_entry *table =
      primary != 0 ? cb->primary : cb->entries;
  size_t count = primary != 0 ? cb->primary_count : cb->count;
  for (size_t i = 0; i < count; i++) {
    if (strcmp(table[i].mime, mime) != 0) {
      continue;
    }
    if (out_len != NULL) {
      *out_len = table[i].len;
    }
    if (out == NULL || cap < table[i].len + 1) {
      return TD_ERR_IO;
    }
    if (table[i].len > 0) {
      memcpy(out, table[i].data, table[i].len);
    }
    ((char *)out)[table[i].len] = '\0';
    return TD_OK;
  }
  if (out_len != NULL) {
    *out_len = 0;
  }
  return TD_ERR_NOTFOUND;
}

int td_clipboard_clear(td_clipboard *cb, int primary) {
  if (cb == NULL) {
    return TD_ERR_INVALID;
  }
  td_clip_entry *table = primary != 0 ? cb->primary : cb->entries;
  size_t *count = primary != 0 ? &cb->primary_count : &cb->count;
  for (size_t i = 0; i < *count; i++) {
    free_entry(&table[i]);
  }
  *count = 0;
  return TD_OK;
}

size_t td_clipboard_mime_count(const td_clipboard *cb, int primary) {
  if (cb == NULL) {
    return 0;
  }
  return primary != 0 ? cb->primary_count : cb->count;
}

int td_clipboard_mime_at(const td_clipboard *cb, int primary, size_t index,
                         char *out, size_t cap) {
  if (cb == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  const td_clip_entry *table =
      primary != 0 ? cb->primary : cb->entries;
  size_t count = primary != 0 ? cb->primary_count : cb->count;
  if (index >= count) {
    return TD_ERR_NOTFOUND;
  }
  snprintf(out, cap, "%s", table[index].mime);
  return TD_OK;
}

size_t td_clipboard_history_count(const td_clipboard *cb) {
  return cb == NULL ? 0 : cb->hist_count;
}

static void preview_of(const char *text, size_t len, char *out, size_t cap) {
  if (cap == 0) {
    return;
  }
  size_t n = 0;
  for (size_t i = 0; i < len && n + 1 < cap; i++) {
    unsigned char c = (unsigned char)text[i];
    if (c == '\n' || c == '\r' || c == '\t') {
      c = ' ';
    } else if (c < 0x20 || c == 0x7f) {
      continue;
    }
    out[n++] = (char)c;
  }
  out[n] = '\0';
}

int td_clipboard_history_at(const td_clipboard *cb, size_t index, char *mime,
                            size_t mcap, char *preview, size_t pcap,
                            size_t *size) {
  if (cb == NULL || index >= cb->hist_count) {
    return TD_ERR_INVALID;
  }
  const td_clip_hist_entry *e = &cb->hist[index];
  if (mime != NULL && mcap > 0) {
    snprintf(mime, mcap, "%s", e->mime);
  }
  if (preview != NULL && pcap > 0) {
    preview_of(e->text, e->len, preview, pcap);
  }
  if (size != NULL) {
    *size = e->len;
  }
  return TD_OK;
}

int td_clipboard_history_select(td_clipboard *cb, size_t index) {
  if (cb == NULL || index >= cb->hist_count) {
    return TD_ERR_INVALID;
  }
  const td_clip_hist_entry *e = &cb->hist[index];
  return set_entry(cb->entries, &cb->count, e->mime, e->text, e->len);
}

int td_clipboard_capture(td_clipboard *cb, int primary, const char *mime,
                         int fd) {
  return td_clipboard_capture_to(cb, primary, mime, fd, -1);
}

int td_clipboard_capture_to(td_clipboard *cb, int primary, const char *mime,
                            int fd, int out_fd) {
  if (cb == NULL || !mime_valid(mime) || fd < 0) {
    return TD_ERR_INVALID;
  }
  unsigned char *buf = malloc(TD_CLIPBOARD_MAX_DATA);
  if (buf == NULL) {
    return TD_ERR_NOMEM;
  }
  size_t len = 0;
  int rc = TD_OK;
  for (;;) {
    if (len == TD_CLIPBOARD_MAX_DATA) {
      /* Full: any further byte means the selection is too large to store. */
      unsigned char extra;
      ssize_t r = read(fd, &extra, 1);
      if (r > 0) {
        rc = TD_ERR_INVALID;
      } else if (r < 0) {
        rc = TD_ERR_IO;
      }
      break;
    }
    ssize_t r = read(fd, buf + len, TD_CLIPBOARD_MAX_DATA - len);
    if (r < 0) {
      rc = TD_ERR_IO;
      break;
    }
    if (r == 0) {
      break;
    }
    if (out_fd >= 0) {
      /* Forward this chunk to the destination before storing it. */
      size_t off = 0;
      while (off < (size_t)r) {
        ssize_t w = td_wl_write_nosigpipe(out_fd, buf + len + off,
                                          (size_t)r - off);
        if (w <= 0) {
          rc = TD_ERR_IO;
          break;
        }
        off += (size_t)w;
      }
      if (rc != TD_OK) {
        break;
      }
    }
    len += (size_t)r;
  }
  if (rc == TD_OK) {
    rc = td_clipboard_set(cb, primary, mime, buf, len);
  }
  free(buf);
  return rc;
}
