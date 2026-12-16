/* td-wallpaper.c — wallpaper player model (phase M6, plan 4.6.5).
 *
 * Wallpapers are registered with a mode (gdm/lock/desktop), a colour-scheme
 * (dark/light) and a kind (still/animated); animated ones must fit the 1280x720
 * decode budget.  The player picks one per mode+scheme with an optional
 * per-monitor override.  This is the pure model: no image decoding, no GL, no
 * config file I/O.  Pure and testable.
 */
#include "td-widget.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static const char *const k_kind_names[] = {
    [TD_WALLPAPER_STILL] = "still",
    [TD_WALLPAPER_ANIMATED] = "animated",
};
static const char *const k_mode_names[] = {
    [TD_WALLPAPER_GDM] = "gdm",
    [TD_WALLPAPER_LOCK] = "lock",
    [TD_WALLPAPER_DESKTOP] = "desktop",
};
static const char *const k_scheme_names[] = {
    [TD_WALLPAPER_DARK] = "dark",
    [TD_WALLPAPER_LIGHT] = "light",
};

const char *td_wallpaper_kind_name(int kind) {
  if (kind < 0 || kind > TD_WALLPAPER_ANIMATED) {
    return NULL;
  }
  return k_kind_names[kind];
}
const char *td_wallpaper_mode_name(int mode) {
  if (mode < 0 || mode > TD_WALLPAPER_DESKTOP) {
    return NULL;
  }
  return k_mode_names[mode];
}
const char *td_wallpaper_scheme_name(int scheme) {
  if (scheme < 0 || scheme > TD_WALLPAPER_LIGHT) {
    return NULL;
  }
  return k_scheme_names[scheme];
}

static int parse_code(const char *code, const char *const *names, int count) {
  if (code == NULL) {
    return -1;
  }
  for (int i = 0; i < count; i++) {
    const char *n = names[i];
    size_t j = 0;
    for (; n[j] != '\0' && code[j] != '\0'; j++) {
      char a = n[j];
      char b = code[j];
      if (a >= 'A' && a <= 'Z') {
        a = (char)(a - 'A' + 'a');
      }
      if (b >= 'A' && b <= 'Z') {
        b = (char)(b - 'A' + 'a');
      }
      if (a != b) {
        break;
      }
    }
    if (n[j] == '\0' && code[j] == '\0') {
      return i;
    }
  }
  return -1;
}

int td_wallpaper_kind_parse(const char *code, int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int v = parse_code(code, k_kind_names, 2);
  if (v < 0) {
    return TD_ERR_INVALID;
  }
  *out = v;
  return TD_OK;
}
int td_wallpaper_mode_parse(const char *code, int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int v = parse_code(code, k_mode_names, 3);
  if (v < 0) {
    return TD_ERR_INVALID;
  }
  *out = v;
  return TD_OK;
}
int td_wallpaper_scheme_parse(const char *code, int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int v = parse_code(code, k_scheme_names, 2);
  if (v < 0) {
    return TD_ERR_INVALID;
  }
  *out = v;
  return TD_OK;
}

int td_wallpaper_within_decode_limit(int kind, int32_t width, int32_t height) {
  if (kind != TD_WALLPAPER_STILL && kind != TD_WALLPAPER_ANIMATED) {
    return 0;
  }
  if (kind == TD_WALLPAPER_STILL) {
    return 1;
  }
  return width > 0 && height > 0 && width <= TD_WALLPAPER_DECODE_W &&
         height <= TD_WALLPAPER_DECODE_H;
}

struct td_wallpaper {
  char *name;
  char *path;
  int mode;
  int scheme;
  int kind;
  int32_t width;
  int32_t height;
};

struct td_assign {
  uint32_t monitor;
  int index;
};

struct td_wallpapers {
  struct td_wallpaper *items;
  uint32_t count;
  uint32_t cap;

  struct td_assign *assigns;
  uint32_t assign_count;
  uint32_t assign_cap;
};

td_wallpapers *td_wallpapers_create(void) { return calloc(1, sizeof(td_wallpapers)); }

void td_wallpapers_destroy(td_wallpapers *ws) {
  if (ws == NULL) {
    return;
  }
  for (uint32_t i = 0; i < ws->count; i++) {
    free(ws->items[i].name);
    free(ws->items[i].path);
  }
  free(ws->items);
  free(ws->assigns);
  free(ws);
}

static char *dup_str(const char *s) {
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, s, n + 1);
  }
  return copy;
}

int td_wallpapers_add(td_wallpapers *ws, const char *name, const char *path,
                      int mode, int scheme, int kind, int32_t width,
                      int32_t height) {
  if (ws == NULL || name == NULL || name[0] == '\0' || path == NULL ||
      path[0] == '\0' || mode < 0 || mode > TD_WALLPAPER_DESKTOP || scheme < 0 ||
      scheme > TD_WALLPAPER_LIGHT || kind < 0 || kind > TD_WALLPAPER_ANIMATED) {
    return TD_ERR_INVALID;
  }
  if (!td_wallpaper_within_decode_limit(kind, width, height)) {
    return TD_ERR_INVALID;
  }
  char *nn = dup_str(name);
  char *np = dup_str(path);
  if (nn == NULL || np == NULL) {
    free(nn);
    free(np);
    return TD_ERR_NOMEM;
  }

  for (uint32_t i = 0; i < ws->count; i++) {
    if (strcmp(ws->items[i].name, name) == 0) {
      free(ws->items[i].path);
      ws->items[i].path = np;
      free(nn);
      ws->items[i].mode = mode;
      ws->items[i].scheme = scheme;
      ws->items[i].kind = kind;
      ws->items[i].width = width;
      ws->items[i].height = height;
      return TD_OK;
    }
  }

  if (ws->count == ws->cap) {
    uint32_t ncap = ws->cap == 0 ? 8 : ws->cap * 2;
    struct td_wallpaper *ni = realloc(ws->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      free(nn);
      free(np);
      return TD_ERR_NOMEM;
    }
    ws->items = ni;
    ws->cap = ncap;
  }
  ws->items[ws->count].name = nn;
  ws->items[ws->count].path = np;
  ws->items[ws->count].mode = mode;
  ws->items[ws->count].scheme = scheme;
  ws->items[ws->count].kind = kind;
  ws->items[ws->count].width = width;
  ws->items[ws->count].height = height;
  ws->count++;
  return TD_OK;
}

uint32_t td_wallpapers_count(const td_wallpapers *ws) {
  return ws != NULL ? ws->count : 0;
}

static const struct td_wallpaper *at(const td_wallpapers *ws, uint32_t i) {
  if (ws == NULL || i >= ws->count) {
    return NULL;
  }
  return &ws->items[i];
}

const char *td_wallpapers_name_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->name : NULL;
}
const char *td_wallpapers_path_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->path : NULL;
}
int td_wallpapers_mode_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->mode : -1;
}
int td_wallpapers_scheme_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->scheme : -1;
}
int td_wallpapers_kind_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->kind : -1;
}
int td_wallpapers_width_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->width : -1;
}
int td_wallpapers_height_at(const td_wallpapers *ws, uint32_t i) {
  const struct td_wallpaper *w = at(ws, i);
  return w != NULL ? w->height : -1;
}

int td_wallpapers_pick(const td_wallpapers *ws, int mode, int scheme) {
  if (ws == NULL || mode < 0 || mode > TD_WALLPAPER_DESKTOP) {
    return -1;
  }
  /* First exact match. */
  for (uint32_t i = 0; i < ws->count; i++) {
    if (ws->items[i].mode == mode && ws->items[i].scheme == scheme) {
      return (int)i;
    }
  }
  /* Else the first entry of that mode. */
  for (uint32_t i = 0; i < ws->count; i++) {
    if (ws->items[i].mode == mode) {
      return (int)i;
    }
  }
  return -1;
}

int td_wallpapers_assign(td_wallpapers *ws, uint32_t monitor, int index) {
  if (ws == NULL) {
    return TD_ERR_INVALID;
  }
  if (index < -1) {
    return TD_ERR_INVALID;
  }
  if (index >= 0 && (uint32_t)index >= ws->count) {
    return TD_ERR_NOTFOUND;
  }
  for (uint32_t i = 0; i < ws->assign_count; i++) {
    if (ws->assigns[i].monitor == monitor) {
      if (index < 0) {
        /* Clear: drop by moving the last entry into the hole. */
        ws->assigns[i] = ws->assigns[ws->assign_count - 1];
        ws->assign_count--;
      } else {
        ws->assigns[i].index = index;
      }
      return TD_OK;
    }
  }
  if (index < 0) {
    return TD_OK; /* clearing a non-existent assignment is a no-op */
  }
  if (ws->assign_count == ws->assign_cap) {
    uint32_t ncap = ws->assign_cap == 0 ? 4 : ws->assign_cap * 2;
    struct td_assign *na = realloc(ws->assigns, ncap * sizeof(*na));
    if (na == NULL) {
      return TD_ERR_NOMEM;
    }
    ws->assigns = na;
    ws->assign_cap = ncap;
  }
  ws->assigns[ws->assign_count].monitor = monitor;
  ws->assigns[ws->assign_count].index = index;
  ws->assign_count++;
  return TD_OK;
}

int td_wallpapers_assigned(const td_wallpapers *ws, uint32_t monitor) {
  if (ws == NULL) {
    return -1;
  }
  for (uint32_t i = 0; i < ws->assign_count; i++) {
    if (ws->assigns[i].monitor == monitor) {
      return ws->assigns[i].index;
    }
  }
  return -1;
}

int td_wallpapers_for_monitor(const td_wallpapers *ws, uint32_t monitor,
                              int mode, int scheme) {
  int idx = td_wallpapers_assigned(ws, monitor);
  if (idx >= 0) {
    return idx;
  }
  return td_wallpapers_pick(ws, mode, scheme);
}

/* --- config parsing (/etc/tmos/wallpapers/<name>.json) --- */

struct wp_fields {
  char name[128];
  char path[512];
  char mode[16];
  char scheme[16];
  char kind[16];
  long width;
  long height;
  int has_name;
  int has_path;
  int has_mode;
  int has_scheme;
  int has_kind;
};

static void skip_ws(const char **pp, const char *end) {
  const char *p = *pp;
  while (p < end &&
         (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    p++;
  }
  *pp = p;
}

/* Parse a JSON string with the common escapes; supports no \u. */
static int parse_jstring(const char **pp, const char *end, char *out,
                         size_t cap) {
  const char *p = *pp;
  if (p >= end || *p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  size_t n = 0;
  while (p < end && *p != '"') {
    char c = *p;
    if (c == '\\') {
      p++;
      if (p >= end) {
        return TD_ERR_INVALID;
      }
      switch (*p) {
      case '"': c = '"'; break;
      case '\\': c = '\\'; break;
      case '/': c = '/'; break;
      case 'n': c = '\n'; break;
      case 't': c = '\t'; break;
      case 'r': c = '\r'; break;
      case 'b': c = '\b'; break;
      case 'f': c = '\f'; break;
      default: return TD_ERR_INVALID;
      }
    }
    if (n + 1 >= cap) {
      return TD_ERR_INVALID;
    }
    out[n++] = c;
    p++;
  }
  if (p >= end || *p != '"') {
    return TD_ERR_INVALID;
  }
  out[n] = '\0';
  *pp = p + 1;
  return TD_OK;
}

/* Skip any JSON string (unknown keys). */
static int skip_jstring(const char **pp, const char *end) {
  const char *p = *pp;
  if (p >= end || *p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  while (p < end && *p != '"') {
    if (*p == '\\') {
      p++;
      if (p >= end) {
        return TD_ERR_INVALID;
      }
    }
    p++;
  }
  if (p >= end) {
    return TD_ERR_INVALID;
  }
  *pp = p + 1;
  return TD_OK;
}

static int parse_jint(const char **pp, const char *end, long *out) {
  const char *p = *pp;
  int neg = 0;
  if (p < end && (*p == '-' || *p == '+')) {
    neg = (*p == '-');
    p++;
  }
  if (p >= end || *p < '0' || *p > '9') {
    return TD_ERR_INVALID;
  }
  long v = 0;
  while (p < end && *p >= '0' && *p <= '9') {
    v = v * 10 + (*p - '0');
    p++;
  }
  *out = neg ? -v : v;
  *pp = p;
  return TD_OK;
}

/* Skip an unknown non-string value (number/bool/null/nested with balance). */
static int skip_jvalue(const char **pp, const char *end) {
  const char *p = *pp;
  if (p >= end) {
    return TD_ERR_INVALID;
  }
  if (*p == '"') {
    return skip_jstring(pp, end);
  }
  if (*p == '{' || *p == '[') {
    int depth = 0;
    while (p < end) {
      if (*p == '"') {
        const char *q = p;
        if (skip_jstring(&q, end) != TD_OK) {
          return TD_ERR_INVALID;
        }
        p = q;
        continue;
      }
      if (*p == '{' || *p == '[') {
        depth++;
      } else if (*p == '}' || *p == ']') {
        depth--;
        p++;
        if (depth == 0) {
          *pp = p;
          return TD_OK;
        }
        continue;
      }
      p++;
    }
    return TD_ERR_INVALID;
  }
  while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != ' ' &&
         *p != '\t' && *p != '\n' && *p != '\r') {
    p++;
  }
  *pp = p;
  return TD_OK;
}

/* Parse one {...} object into `f`. */
static int parse_object(const char **pp, const char *end, struct wp_fields *f) {
  const char *p = *pp;
  skip_ws(&p, end);
  if (p >= end || *p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  skip_ws(&p, end);
  if (p < end && *p == '}') {
    *pp = p + 1;
    return TD_OK;
  }
  for (;;) {
    skip_ws(&p, end);
    char key[64];
    if (parse_jstring(&p, end, key, sizeof(key)) != TD_OK) {
      return TD_ERR_INVALID;
    }
    skip_ws(&p, end);
    if (p >= end || *p != ':') {
      return TD_ERR_INVALID;
    }
    p++;
    skip_ws(&p, end);
    if (strcmp(key, "name") == 0) {
      if (parse_jstring(&p, end, f->name, sizeof(f->name)) != TD_OK) {
        return TD_ERR_INVALID;
      }
      f->has_name = 1;
    } else if (strcmp(key, "path") == 0) {
      if (parse_jstring(&p, end, f->path, sizeof(f->path)) != TD_OK) {
        return TD_ERR_INVALID;
      }
      f->has_path = 1;
    } else if (strcmp(key, "mode") == 0) {
      if (parse_jstring(&p, end, f->mode, sizeof(f->mode)) != TD_OK) {
        return TD_ERR_INVALID;
      }
      f->has_mode = 1;
    } else if (strcmp(key, "scheme") == 0) {
      if (parse_jstring(&p, end, f->scheme, sizeof(f->scheme)) != TD_OK) {
        return TD_ERR_INVALID;
      }
      f->has_scheme = 1;
    } else if (strcmp(key, "kind") == 0) {
      if (parse_jstring(&p, end, f->kind, sizeof(f->kind)) != TD_OK) {
        return TD_ERR_INVALID;
      }
      f->has_kind = 1;
    } else if (strcmp(key, "width") == 0) {
      if (parse_jint(&p, end, &f->width) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "height") == 0) {
      if (parse_jint(&p, end, &f->height) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (skip_jvalue(&p, end) != TD_OK) {
      return TD_ERR_INVALID;
    }
    skip_ws(&p, end);
    if (p < end && *p == ',') {
      p++;
      continue;
    }
    if (p < end && *p == '}') {
      *pp = p + 1;
      return TD_OK;
    }
    return TD_ERR_INVALID;
  }
}

static int fields_add(td_wallpapers *ws, const struct wp_fields *f) {
  if (!f->has_name || !f->has_path) {
    return TD_ERR_INVALID;
  }
  int mode = TD_WALLPAPER_DESKTOP;
  int scheme = TD_WALLPAPER_DARK;
  int kind = TD_WALLPAPER_STILL;
  if (f->has_mode && td_wallpaper_mode_parse(f->mode, &mode) != TD_OK) {
    return TD_ERR_INVALID;
  }
  if (f->has_scheme && td_wallpaper_scheme_parse(f->scheme, &scheme) != TD_OK) {
    return TD_ERR_INVALID;
  }
  if (f->has_kind && td_wallpaper_kind_parse(f->kind, &kind) != TD_OK) {
    return TD_ERR_INVALID;
  }
  return td_wallpapers_add(ws, f->name, f->path, mode, scheme, kind,
                           (int32_t)f->width, (int32_t)f->height);
}

/* Parse a [...] array of objects, adding each as it completes. */
static int parse_jarray(const char **pp, const char *end, td_wallpapers *ws) {
  const char *p = *pp;
  skip_ws(&p, end);
  if (p >= end || *p != '[') {
    return TD_ERR_INVALID;
  }
  p++;
  skip_ws(&p, end);
  if (p < end && *p == ']') {
    *pp = p + 1;
    return TD_OK;
  }
  for (;;) {
    struct wp_fields f;
    memset(&f, 0, sizeof(f));
    if (parse_object(&p, end, &f) != TD_OK) {
      return TD_ERR_INVALID;
    }
    int rc = fields_add(ws, &f);
    if (rc != TD_OK) {
      return rc;
    }
    skip_ws(&p, end);
    if (p < end && *p == ',') {
      p++;
      continue;
    }
    if (p < end && *p == ']') {
      *pp = p + 1;
      return TD_OK;
    }
    return TD_ERR_INVALID;
  }
}

int td_wallpapers_parse(td_wallpapers *ws, const char *json, size_t len) {
  if (ws == NULL || json == NULL) {
    return TD_ERR_INVALID;
  }
  const char *p = json;
  const char *end = json + len;
  skip_ws(&p, end);
  if (p >= end) {
    return TD_ERR_INVALID;
  }

  if (*p == '[') {
    int rc = parse_jarray(&p, end, ws);
    if (rc != TD_OK) {
      return rc;
    }
  } else if (*p == '{') {
    /* Either {"wallpapers": [...]} or a single wallpaper object. */
    const char *save = p;
    p++;
    skip_ws(&p, end);
    if (p < end && *p == '}') {
      p++;
      skip_ws(&p, end);
      return p == end ? TD_OK : TD_ERR_INVALID;
    }
    char key[64];
    if (parse_jstring(&p, end, key, sizeof(key)) != TD_OK) {
      return TD_ERR_INVALID;
    }
    skip_ws(&p, end);
    if (p >= end || *p != ':') {
      return TD_ERR_INVALID;
    }
    p++;
    skip_ws(&p, end);
    if (strcmp(key, "wallpapers") == 0) {
      int rc = parse_jarray(&p, end, ws);
      if (rc != TD_OK) {
        return rc;
      }
      skip_ws(&p, end);
      if (p >= end || *p != '}') {
        return TD_ERR_INVALID;
      }
      p++;
    } else {
      /* A single wallpaper object: re-parse from the top. */
      struct wp_fields f;
      memset(&f, 0, sizeof(f));
      p = save;
      if (parse_object(&p, end, &f) != TD_OK) {
        return TD_ERR_INVALID;
      }
      int rc = fields_add(ws, &f);
      if (rc != TD_OK) {
        return rc;
      }
    }
  } else {
    return TD_ERR_INVALID;
  }

  skip_ws(&p, end);
  return p == end ? TD_OK : TD_ERR_INVALID;
}

/* --- config file loader --- */

#define TD_WALLPAPER_MAX_FILE ((size_t)1 << 20) /* 1 MiB cap */

int td_wallpapers_load_file(td_wallpapers *ws, const char *path) {
  if (ws == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  FILE *fp = fopen(path, "rb");
  if (fp == NULL) {
    return TD_ERR_IO;
  }
  char *buf = malloc(TD_WALLPAPER_MAX_FILE + 1);
  if (buf == NULL) {
    fclose(fp);
    return TD_ERR_NOMEM;
  }
  size_t n = fread(buf, 1, TD_WALLPAPER_MAX_FILE + 1, fp);
  int read_err = ferror(fp);
  fclose(fp);
  if (read_err) {
    free(buf);
    return TD_ERR_IO;
  }
  if (n > TD_WALLPAPER_MAX_FILE) {
    free(buf);
    return TD_ERR_INVALID; /* file too large */
  }
  buf[n] = '\0';
  int rc = td_wallpapers_parse(ws, buf, n);
  free(buf);
  return rc;
}
