/* td-appgrid.c — app-grid allowlist model (phase M4, plan 4.6).
 *
 * The app grid reads `/etc/tmos/app-grid.conf` (line-oriented `key = value`):
 * `mode = allowlist|all` and a repeatable `allow = <app-id>`.  This file is the
 * pure model: parse, query and filter, testable without a display or a real
 * /etc file (the caller reads the file, if any, and hands us the text).
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_appgrid {
  td_appgrid_mode mode;
  char **allow; /* allowlist entries (app ids) */
  size_t count;
  size_t cap;
};

td_appgrid *td_appgrid_create(void) {
  td_appgrid *g = calloc(1, sizeof(*g));
  if (g == NULL) {
    return NULL;
  }
  g->mode = TD_APPGRID_MODE_ALL; /* default with no config: show everything */
  return g;
}

static void appgrid_clear(td_appgrid *g) {
  for (size_t i = 0; i < g->count; i++) {
    free(g->allow[i]);
  }
  free(g->allow);
  g->allow = NULL;
  g->count = 0;
  g->cap = 0;
}

/* Free the entries of a stack-local scratch grid (not the grid itself). */
static void appgrid_clear_local(td_appgrid *g) {
  for (size_t i = 0; i < g->count; i++) {
    free(g->allow[i]);
  }
  free(g->allow);
  g->allow = NULL;
  g->count = 0;
  g->cap = 0;
}

void td_appgrid_destroy(td_appgrid *g) {
  if (g == NULL) {
    return;
  }
  appgrid_clear(g);
  free(g);
}

static char *dup_range(const char *s, size_t n) {
  char *out = malloc(n + 1);
  if (out == NULL) {
    return NULL;
  }
  memcpy(out, s, n);
  out[n] = '\0';
  return out;
}

static int appgrid_push(td_appgrid *g, const char *s, size_t n) {
  if (g->count == g->cap) {
    size_t ncap = g->cap == 0 ? 8 : g->cap * 2;
    char **na = realloc(g->allow, ncap * sizeof(*na));
    if (na == NULL) {
      return TD_ERR_NOMEM;
    }
    g->allow = na;
    g->cap = ncap;
  }
  char *copy = dup_range(s, n);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  g->allow[g->count++] = copy;
  return TD_OK;
}

/* Trim ASCII spaces/tabs from both ends, returning the [start, len). */
static void trim(const char *s, size_t n, size_t *out_off, size_t *out_len) {
  size_t b = 0;
  while (b < n && (s[b] == ' ' || s[b] == '\t')) {
    b++;
  }
  size_t e = n;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) {
    e--;
  }
  *out_off = b;
  *out_len = e - b;
}

int td_appgrid_parse(td_appgrid *g, const char *text, size_t len) {
  if (g == NULL || (text == NULL && len != 0)) {
    return TD_ERR_INVALID;
  }
  /* Parse into a scratch grid so a malformed input leaves `g` untouched
   * (atomic reparse: no half-applied state). */
  td_appgrid scratch;
  scratch.mode = TD_APPGRID_MODE_ALL;
  scratch.allow = NULL;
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
      i++; /* skip the newline */
    }
    /* Strip a trailing CR so CRLF files work. */
    if (line_end > line_start && text[line_end - 1] == '\r') {
      line_end--;
    }

    size_t off = 0;
    size_t llen = 0;
    trim(text + line_start, line_end - line_start, &off, &llen);
    if (llen == 0) {
      continue; /* blank line */
    }
    const char *line = text + line_start + off;
    if (line[0] == '#') {
      continue; /* comment */
    }

    /* Find the '=' separator (first one). */
    size_t eq = llen;
    for (size_t k = 0; k < llen; k++) {
      if (line[k] == '=') {
        eq = k;
        break;
      }
    }
    if (eq == llen) {
      appgrid_clear_local(&scratch);
      return TD_ERR_INVALID; /* malformed: no '=' */
    }

    size_t koff = 0;
    size_t klen = 0;
    trim(line, eq, &koff, &klen);
    size_t voff = 0;
    size_t vlen = 0;
    trim(line + eq + 1, llen - eq - 1, &voff, &vlen);
    const char *key = line + koff;
    const char *val = line + eq + 1 + voff;

    if (klen == 4 && memcmp(key, "mode", 4) == 0) {
      if (vlen == 3 && memcmp(val, "all", 3) == 0) {
        scratch.mode = TD_APPGRID_MODE_ALL;
      } else if (vlen == 9 && memcmp(val, "allowlist", 9) == 0) {
        scratch.mode = TD_APPGRID_MODE_ALLOWLIST;
      } else {
        appgrid_clear_local(&scratch);
        return TD_ERR_INVALID; /* bad mode */
      }
    } else if (klen == 5 && memcmp(key, "allow", 5) == 0) {
      if (vlen == 0) {
        appgrid_clear_local(&scratch);
        return TD_ERR_INVALID; /* empty allow value */
      }
      int rc = appgrid_push(&scratch, val, vlen);
      if (rc != TD_OK) {
        appgrid_clear_local(&scratch);
        return rc;
      }
    }
    /* Unknown keys are ignored (forward-compatible). */
  }

  /* Success: replace the previous state. */
  appgrid_clear(g);
  g->mode = scratch.mode;
  g->allow = scratch.allow;
  g->count = scratch.count;
  g->cap = scratch.cap;
  return TD_OK;
}

td_appgrid_mode td_appgrid_mode_of(const td_appgrid *g) {
  return g != NULL ? g->mode : TD_APPGRID_MODE_ALL;
}

uint64_t td_appgrid_allow_count(const td_appgrid *g) {
  return g != NULL ? (uint64_t)g->count : 0;
}

const char *td_appgrid_allow_at(const td_appgrid *g, uint64_t index) {
  if (g == NULL || index >= g->count) {
    return NULL;
  }
  return g->allow[index];
}

int td_appgrid_allows(const td_appgrid *g, const char *app_id) {
  if (g == NULL || app_id == NULL) {
    return 0;
  }
  if (g->mode == TD_APPGRID_MODE_ALL) {
    return 1;
  }
  for (size_t i = 0; i < g->count; i++) {
    if (strcmp(g->allow[i], app_id) == 0) {
      return 1;
    }
  }
  return 0;
}
