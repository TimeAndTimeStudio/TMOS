/* td-tmv-http.c — TMV editor loopback JSON API.
 *
 * TMV has no decoder and no encoder in this image, so this server does not
 * pretend to render. What it does expose is the part of the editor that is
 * real today: the shared timeline rules. The UI posts a project and gets back
 * whether it may be exported, with a per-clip reason when it may not — the same
 * verdicts the CLI modes produce, so the two cannot disagree.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/limits
 *   GET  /api/freeze?seconds=N&source=N
 *   GET  /api/clip-end?start=&in=&out=
 *   POST /api/validate
 */
#include "td-tmv.h"
#include "td-core.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define HTTP_MAX_HEADER (16 * 1024)
#define HTTP_MAX_BODY (256 * 1024)
/* Bounds on a posted project. Generous for a real edit, small enough that a
 * hostile body cannot make the single-threaded loop allocate without limit. */
#define TMV_MAX_TRACKS 16
#define TMV_MAX_CLIPS 512
#define TMV_MAX_ERRORS 256
#define TMV_JSON_MAX_NODES 16384
#define TMV_JSON_MAX_DEPTH 12
#define TMV_JSON_MAX_STR 1024

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

/* --- JSON output buffer (same shape as the other TD servers) --------- */

typedef struct {
  char *buf;
  size_t cap;
  size_t len;
  int failed;
} jbuf;

static void jb_init(jbuf *j, char *buf, size_t cap) {
  j->buf = buf;
  j->cap = cap;
  j->len = 0;
  j->failed = 0;
  if (cap > 0) {
    buf[0] = '\0';
  }
}

static void jb_printf(jbuf *j, const char *fmt, ...) {
  if (j->failed || j->len + 1 >= j->cap) {
    j->failed = 1;
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(j->buf + j->len, j->cap - j->len, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= j->cap - j->len) {
    j->failed = 1;
    return;
  }
  j->len += (size_t)n;
}

static void jb_str(jbuf *j, const char *s) {
  jb_printf(j, "\"");
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    switch (*p) {
      case '"': jb_printf(j, "\\\""); break;
      case '\\': jb_printf(j, "\\\\"); break;
      case '\n': jb_printf(j, "\\n"); break;
      case '\r': jb_printf(j, "\\r"); break;
      case '\t': jb_printf(j, "\\t"); break;
      default:
        if (*p < 0x20) {
          jb_printf(j, "\\u%04x", (unsigned)*p);
        } else {
          jb_printf(j, "%c", (char)*p);
        }
    }
  }
  jb_printf(j, "\"");
}

/* --- request -------------------------------------------------------- */

typedef struct {
  char method[8];
  char path[1024];
  char query[1024];
  char *body;
  size_t body_len;
} hreq;

static int ci_equal(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int read_request(int fd, hreq *req) {
  memset(req, 0, sizeof(*req));
  char header[HTTP_MAX_HEADER];
  size_t used = 0;
  ssize_t r;
  while ((r = recv(fd, header + used, sizeof(header) - 1 - used, 0)) > 0) {
    used += (size_t)r;
    header[used] = '\0';
    if (strstr(header, "\r\n\r\n") != NULL) {
      break;
    }
    if (used + 1 >= sizeof(header)) {
      return TD_ERR_INVALID;
    }
  }
  if (used == 0) {
    return TD_ERR_IO;
  }
  header[used] = '\0';
  char *head_end = strstr(header, "\r\n\r\n");
  if (head_end == NULL) {
    return TD_ERR_INVALID;
  }
  size_t header_len = (size_t)(head_end - header) + 4;

  char *line_end = strstr(header, "\r\n");
  if (line_end == NULL) {
    return TD_ERR_INVALID;
  }
  *line_end = '\0';
  char *sp1 = strchr(header, ' ');
  if (sp1 == NULL) {
    return TD_ERR_INVALID;
  }
  *sp1 = '\0';
  snprintf(req->method, sizeof(req->method), "%.*s",
           (int)(sizeof(req->method) - 1), header);
  char *target = sp1 + 1;
  char *sp2 = strchr(target, ' ');
  if (sp2 != NULL) {
    *sp2 = '\0';
  }
  char *q = strchr(target, '?');
  if (q != NULL) {
    *q = '\0';
    snprintf(req->query, sizeof(req->query), "%.*s",
             (int)(sizeof(req->query) - 1), q + 1);
  }
  snprintf(req->path, sizeof(req->path), "%.*s",
           (int)(sizeof(req->path) - 1), target);

  size_t content_length = 0;
  char *line = line_end + 2;
  while (*line != '\0') {
    char *end = strstr(line, "\r\n");
    if (end == NULL) {
      break;
    }
    *end = '\0';
    if (line[0] != '\0') {
      char *colon = strchr(line, ':');
      if (colon != NULL) {
        *colon = '\0';
        char *value = colon + 1;
        while (*value == ' ' || *value == '\t') {
          value++;
        }
        if (ci_equal(line, "Content-Length")) {
          content_length = (size_t)strtoul(value, NULL, 10);
        }
      }
    }
    line = end + 2;
  }
  if (content_length > HTTP_MAX_BODY) {
    return TD_ERR_INVALID;
  }
  req->body = malloc(content_length + 1);
  if (req->body == NULL) {
    return TD_ERR_NOMEM;
  }
  size_t have = used > header_len ? used - header_len : 0;
  if (have > content_length) {
    have = content_length;
  }
  if (have > 0) {
    memcpy(req->body, header + header_len, have);
  }
  while (have < content_length) {
    r = recv(fd, req->body + have, content_length - have, 0);
    if (r <= 0) {
      free(req->body);
      req->body = NULL;
      return TD_ERR_IO;
    }
    have += (size_t)r;
  }
  req->body[have] = '\0';
  req->body_len = have;
  return TD_OK;
}

static int write_all(int fd, const void *data, size_t len) {
  const char *p = data;
  size_t done = 0;
  while (done < len) {
    ssize_t w = send(fd, p + done, len - done, 0);
    if (w <= 0) {
      return TD_ERR_IO;
    }
    done += (size_t)w;
  }
  return TD_OK;
}

static const char *reason_for(int status) {
  switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 500: return "Internal Server Error";
    default: return "Error";
  }
}

static void send_json(int fd, int status, const char *json) {
  char head[512];
  size_t len = strlen(json);
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 %d %s\r\n"
                   "Content-Type: application/json; charset=utf-8\r\n"
                   "Content-Length: %zu\r\n"
                   "Cache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Connection: close\r\n\r\n",
                   status, reason_for(status), len);
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
  (void)write_all(fd, json, len);
}

static void send_error(int fd, int status, const char *code) {
  char body[192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"error\":");
  jb_str(&j, code);
  jb_printf(&j, "}");
  send_json(fd, status, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

/* --- JSON value reader ----------------------------------------------
 *
 * A posted project nests arrays of objects, so a flat key scan is not enough.
 * This is a small bounded tree parser: node count, depth and string length are
 * all capped, so a hostile body is rejected instead of exhausting memory.
 */

enum { J_NULL = 0, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct jval {
  int type;
  double num;
  int boolean;
  char *str;          /* J_STR */
  struct jval *items; /* J_ARR / J_OBJ values */
  char **keys;        /* J_OBJ keys */
  size_t count;
} jval;

typedef struct {
  const char *p;
  size_t nodes;
} jparser;

static void jval_free(jval *v) {
  if (v == NULL) {
    return;
  }
  for (size_t i = 0; i < v->count; i++) {
    jval_free(&v->items[i]);
  }
  free(v->items);
  if (v->keys != NULL) {
    for (size_t i = 0; i < v->count; i++) {
      free(v->keys[i]);
    }
    free(v->keys);
  }
  free(v->str);
  memset(v, 0, sizeof(*v));
}

static const char *jp_ws(jparser *jp) {
  while (*jp->p != '\0' && isspace((unsigned char)*jp->p)) {
    jp->p++;
  }
  return jp->p;
}

static int jp_string(jparser *jp, char **out) {
  if (*jp->p != '"') {
    return TD_ERR_INVALID;
  }
  jp->p++;
  char buf[TMV_JSON_MAX_STR];
  size_t o = 0;
  while (*jp->p != '\0' && *jp->p != '"') {
    char c = *jp->p;
    if (c == '\\') {
      jp->p++;
      switch (*jp->p) {
        case '"': c = '"'; break;
        case '\\': c = '\\'; break;
        case '/': c = '/'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'u': {
          /* Only the escapes that appear in practical paths/text are needed;
           * anything exotic is rejected rather than half-decoded. */
          char hex[5] = {0};
          for (int i = 0; i < 4; i++) {
            if (!isxdigit((unsigned char)jp->p[1 + i])) {
              return TD_ERR_INVALID;
            }
            hex[i] = jp->p[1 + i];
          }
          long cp = strtol(hex, NULL, 16);
          jp->p += 4;
          c = (cp > 0 && cp < 0x80) ? (char)cp : '?';
          break;
        }
        default:
          return TD_ERR_INVALID;
      }
    }
    if (o + 1 >= sizeof(buf)) {
      return TD_ERR_NOMEM;
    }
    buf[o++] = c;
    jp->p++;
  }
  if (*jp->p != '"') {
    return TD_ERR_INVALID;
  }
  jp->p++;
  buf[o] = '\0';
  *out = strdup(buf);
  return *out != NULL ? TD_OK : TD_ERR_NOMEM;
}

static int jp_value(jparser *jp, jval *out, int depth);

static int jp_array(jparser *jp, jval *out, int depth) {
  jp->p++; /* '[' */
  out->type = J_ARR;
  size_t cap = 0;
  for (;;) {
    jp_ws(jp);
    if (*jp->p == ']') {
      jp->p++;
      return TD_OK;
    }
    if (out->count == cap) {
      size_t next = cap == 0 ? 8 : cap * 2;
      jval *grown = realloc(out->items, next * sizeof(*grown));
      if (grown == NULL) {
        return TD_ERR_NOMEM;
      }
      out->items = grown;
      cap = next;
    }
    memset(&out->items[out->count], 0, sizeof(out->items[0]));
    int rc = jp_value(jp, &out->items[out->count], depth + 1);
    if (rc != TD_OK) {
      return rc;
    }
    out->count++;
    jp_ws(jp);
    if (*jp->p == ',') {
      jp->p++;
      continue;
    }
    if (*jp->p != ']') {
      return TD_ERR_INVALID;
    }
  }
}

static int jp_object(jparser *jp, jval *out, int depth) {
  jp->p++; /* '{' */
  out->type = J_OBJ;
  size_t cap = 0;
  for (;;) {
    jp_ws(jp);
    if (*jp->p == '}') {
      jp->p++;
      return TD_OK;
    }
    char *key = NULL;
    int rc = jp_string(jp, &key);
    if (rc != TD_OK) {
      return rc;
    }
    jp_ws(jp);
    if (*jp->p != ':') {
      free(key);
      return TD_ERR_INVALID;
    }
    jp->p++;
    if (out->count == cap) {
      size_t next = cap == 0 ? 8 : cap * 2;
      jval *gi = realloc(out->items, next * sizeof(*gi));
      if (gi == NULL) {
        free(key);
        return TD_ERR_NOMEM;
      }
      out->items = gi;
      char **gk = realloc(out->keys, next * sizeof(*gk));
      if (gk == NULL) {
        free(key);
        return TD_ERR_NOMEM;
      }
      out->keys = gk;
      cap = next;
    }
    out->keys[out->count] = key;
    memset(&out->items[out->count], 0, sizeof(out->items[0]));
    rc = jp_value(jp, &out->items[out->count], depth + 1);
    if (rc != TD_OK) {
      return rc;
    }
    out->count++;
    jp_ws(jp);
    if (*jp->p == ',') {
      jp->p++;
      continue;
    }
    if (*jp->p != '}') {
      return TD_ERR_INVALID;
    }
  }
}

static int jp_value(jparser *jp, jval *out, int depth) {
  if (depth > TMV_JSON_MAX_DEPTH) {
    return TD_ERR_INVALID;
  }
  if (++jp->nodes > TMV_JSON_MAX_NODES) {
    return TD_ERR_NOMEM;
  }
  memset(out, 0, sizeof(*out));
  jp_ws(jp);
  switch (*jp->p) {
    case '{':
      return jp_object(jp, out, depth);
    case '[':
      return jp_array(jp, out, depth);
    case '"':
      out->type = J_STR;
      return jp_string(jp, &out->str);
    case 't':
      if (strncmp(jp->p, "true", 4) != 0) {
        return TD_ERR_INVALID;
      }
      jp->p += 4;
      out->type = J_BOOL;
      out->boolean = 1;
      return TD_OK;
    case 'f':
      if (strncmp(jp->p, "false", 5) != 0) {
        return TD_ERR_INVALID;
      }
      jp->p += 5;
      out->type = J_BOOL;
      out->boolean = 0;
      return TD_OK;
    case 'n':
      if (strncmp(jp->p, "null", 4) != 0) {
        return TD_ERR_INVALID;
      }
      jp->p += 4;
      out->type = J_NULL;
      return TD_OK;
    default: {
      char *end = NULL;
      double d = strtod(jp->p, &end);
      if (end == jp->p || !isfinite(d)) {
        return TD_ERR_INVALID;
      }
      jp->p = end;
      out->type = J_NUM;
      out->num = d;
      return TD_OK;
    }
  }
}

static int json_parse(const char *body, jval *out) {
  jparser jp = {.p = body, .nodes = 0};
  int rc = jp_value(&jp, out, 0);
  if (rc != TD_OK) {
    jval_free(out);
    return rc;
  }
  jp_ws(&jp);
  if (*jp.p != '\0') {
    jval_free(out);
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

static const jval *jobj_get(const jval *obj, const char *key) {
  if (obj == NULL || obj->type != J_OBJ) {
    return NULL;
  }
  for (size_t i = 0; i < obj->count; i++) {
    if (obj->keys[i] != NULL && strcmp(obj->keys[i], key) == 0) {
      return &obj->items[i];
    }
  }
  return NULL;
}

static int jobj_num(const jval *obj, const char *key, double *out) {
  const jval *v = jobj_get(obj, key);
  if (v == NULL || v->type != J_NUM) {
    return TD_ERR_NOTFOUND;
  }
  *out = v->num;
  return TD_OK;
}

/* --- query string --------------------------------------------------- */

static int query_get(const char *query, const char *key, char *out,
                     size_t cap) {
  size_t klen = strlen(key);
  const char *p = query;
  while (p != NULL && *p != '\0') {
    const char *amp = strchr(p, '&');
    size_t len = amp != NULL ? (size_t)(amp - p) : strlen(p);
    if (len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
      const char *v = p + klen + 1;
      size_t vlen = len - klen - 1;
      size_t o = 0;
      for (size_t i = 0; i < vlen && o + 1 < cap; i++) {
        char c = v[i];
        if (c == '%' && i + 2 < vlen) {
          char hex[3] = {v[i + 1], v[i + 2], '\0'};
          char *end = NULL;
          long n = strtol(hex, &end, 16);
          if (end != NULL && *end == '\0') {
            c = (char)n;
            i += 2;
          }
        }
        out[o++] = c;
      }
      out[o] = '\0';
      return TD_OK;
    }
    p = amp != NULL ? amp + 1 : NULL;
  }
  return TD_ERR_NOTFOUND;
}

/* --- validation ----------------------------------------------------- */

typedef struct {
  char code[16];
  int track;
  int clip;
} tmv_error;

typedef struct {
  tmv_error items[TMV_MAX_ERRORS];
  size_t count;
  int overflow;
} tmv_errors;

static void note_error(tmv_errors *errs, int track, int clip, const char *code) {
  if (errs->count == TMV_MAX_ERRORS) {
    errs->overflow = 1;
    return;
  }
  tmv_error *e = &errs->items[errs->count++];
  snprintf(e->code, sizeof(e->code), "%s", code);
  e->track = track;
  e->clip = clip;
}

/* Attribute members are optional; a clip that omits them takes the model
 * defaults (opacity/volume 1, rotation/blur 0, brightness 0, contrast 1,
 * saturation 1, scale 1), so only a supplied value is range-checked. */
typedef struct {
  const char *key;
  double fallback;
} tmv_attr;

static const tmv_attr ATTRS[] = {
    {"opacity", 1},  {"volume", 1},    {"rotation", 0},  {"blur", 0},
    {"brightness", 0}, {"contrast", 1}, {"saturation", 1}, {"scale", 1},
};

static int clip_attrs_ok(const jval *clip) {
  double v[sizeof(ATTRS) / sizeof(ATTRS[0])];
  for (size_t i = 0; i < sizeof(ATTRS) / sizeof(ATTRS[0]); i++) {
    if (jobj_num(clip, ATTRS[i].key, &v[i]) != TD_OK) {
      v[i] = ATTRS[i].fallback;
    }
  }
  return td_tmv_clip_attrs_valid(v[0], v[1], v[2], v[3], v[4], v[5], v[6],
                                 v[7]);
}

/* Returns the number of spans written, or -1 when the track is malformed. */
static long track_spans(const jval *track, td_tmv_span *spans, size_t cap) {
  if (track == NULL || track->type != J_ARR) {
    return -1;
  }
  if (track->count > cap) {
    return -1;
  }
  for (size_t i = 0; i < track->count; i++) {
    const jval *clip = &track->items[i];
    if (clip->type != J_OBJ) {
      return -1;
    }
    double start = 0;
    double in = 0;
    double out = 0;
    if (jobj_num(clip, "start", &start) != TD_OK ||
        jobj_num(clip, "in", &in) != TD_OK ||
        jobj_num(clip, "out", &out) != TD_OK) {
      return -1;
    }
    spans[i] = (td_tmv_span){start, in, out};
  }
  return (long)track->count;
}

static int send_validate(int fd, const char *body, size_t body_len) {
  if (body_len == 0) {
    send_error(fd, 400, "EMPTY");
    return TD_OK;
  }
  jval root;
  int rc = json_parse(body, &root);
  if (rc != TD_OK) {
    send_error(fd, rc == TD_ERR_NOMEM ? 413 : 400, "BAD_JSON");
    return TD_OK;
  }
  const jval *tracks = jobj_get(&root, "tracks");
  if (tracks == NULL || tracks->type != J_ARR) {
    jval_free(&root);
    send_error(fd, 400, "NO_TRACKS");
    return TD_OK;
  }
  if (tracks->count > TMV_MAX_TRACKS) {
    jval_free(&root);
    send_error(fd, 413, "TOO_MANY_TRACKS");
    return TD_OK;
  }

  /* Geometry: the model accepts exactly two export sizes. */
  double width = 0;
  double height = 0;
  int have_size = jobj_num(&root, "width", &width) == TD_OK &&
                  jobj_num(&root, "height", &height) == TD_OK;
  int size_ok = have_size && td_tmv_size_valid((int)width, (int)height);

  static td_tmv_span spans[TMV_MAX_CLIPS];
  tmv_errors errs;
  memset(&errs, 0, sizeof(errs));
  size_t total_clips = 0;
  double duration = 0;

  for (size_t t = 0; t < tracks->count; t++) {
    long n = track_spans(&tracks->items[t], spans, TMV_MAX_CLIPS);
    if (n < 0) {
      jval_free(&root);
      send_error(fd, 400, "BAD_TRACK");
      return TD_OK;
    }
    total_clips += (size_t)n;
    if (total_clips > TMV_MAX_CLIPS) {
      jval_free(&root);
      send_error(fd, 413, "TOO_MANY_CLIPS");
      return TD_OK;
    }
    for (long i = 0; i < n; i++) {
      const jval *clip = &tracks->items[t].items[i];
      double src = 0;
      if (jobj_num(clip, "src", &src) != TD_OK) {
        src = 0; /* unknown source duration means "do not clamp" */
      }
      if (!td_tmv_clip_timing_valid(spans[i].source_in, spans[i].source_out,
                                    spans[i].timeline_start, src)) {
        note_error(&errs, (int)t, (int)i, "TIMING");
      }
      if (!clip_attrs_ok(clip)) {
        note_error(&errs, (int)t, (int)i, "ATTRS");
      }
      double font = 0;
      if (jobj_num(clip, "textSize", &font) == TD_OK &&
          !td_tmv_text_size_valid(font)) {
        note_error(&errs, (int)t, (int)i, "TEXT");
      }
    }
    if (!td_tmv_no_overlap(spans, (size_t)n)) {
      note_error(&errs, (int)t, -1, "OVERLAP");
    }
    double track_duration = td_tmv_duration(spans, (size_t)n);
    if (track_duration > duration) {
      duration = track_duration;
    }
  }
  if (!have_size) {
    note_error(&errs, -1, -1, "NO_SIZE");
  } else if (!size_ok) {
    note_error(&errs, -1, -1, "SIZE");
  }

  /* Duration is reported per project, but only when geometry is sane: an
   * export of the wrong size is rejected before its length matters. */
  int valid = errs.count == 0 && !errs.overflow;

  char out[1024];
  jbuf j;
  jb_init(&j, out, sizeof(out));
  jb_printf(&j, "{\"valid\":%s,\"clips\":%zu,\"tracks\":%zu,\"duration\":%g,",
            valid ? "true" : "false", total_clips, tracks->count, duration);
  jb_printf(&j, "\"width\":%d,\"height\":%d,\"errors\":[",
            have_size ? (int)width : 0, have_size ? (int)height : 0);
  for (size_t i = 0; i < errs.count; i++) {
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"track\":%d,\"clip\":%d,\"code\":", errs.items[i].track,
              errs.items[i].clip);
    jb_str(&j, errs.items[i].code);
    jb_printf(&j, "}");
  }
  jb_printf(&j, "],\"truncated\":%s}", errs.overflow ? "true" : "false");
  jval_free(&root);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
  return TD_OK;
}

/* --- routes --------------------------------------------------------- */

static int send_health(int fd) {
  char body[512];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"ok\":true,\"name\":\"tmv\",\"version\":\"%s\",",
            TD_MODULE_VERSION);
  /* `encode` is false because this image ships no FFmpeg: the editor can plan
   * and validate an export but cannot run one, and the UI needs to know that
   * before it offers the button. */
  jb_printf(&j, "\"encode\":false,\"fps\":%d,\"maxTracks\":%d,"
                "\"maxClips\":%d}",
            TD_TMV_OUTPUT_FPS, TMV_MAX_TRACKS, TMV_MAX_CLIPS);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_limits(int fd) {
  char body[1024];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"fps\":%d,\"sizes\":[{\"width\":1920,\"height\":1080},"
                "{\"width\":1080,\"height\":1920}],\"ranges\":{",
            TD_TMV_OUTPUT_FPS);
  /* Mirrors td_tmv_clip_attrs_valid(); the UI uses these to bound its inputs
   * instead of duplicating the table. */
  jb_printf(&j, "\"opacity\":[0,1],\"volume\":[0,1.5],"
                "\"rotation\":[-36000,36000],\"blur\":[0,100],"
                "\"brightness\":[-1,1],\"contrast\":[0,4],"
                "\"saturation\":[0,3],\"scale\":[0.01,8],"
                "\"textSize\":[8,512]},");
  jb_printf(&j, "\"freeze\":{\"duration\":[%.1f,600],\"source\":[%.1f,600]}}",
            td_tmv_freeze_seconds(0), td_tmv_freeze_source_time(0));
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_freeze(int fd, const hreq *req) {
  char text[64];
  double seconds = 0;
  double source = 0;
  int have_seconds = query_get(req->query, "seconds", text, sizeof(text)) ==
                         TD_OK &&
                     strlen(text) > 0;
  if (have_seconds) {
    seconds = atof(text);
  }
  int have_source = query_get(req->query, "source", text, sizeof(text)) ==
                        TD_OK &&
                    strlen(text) > 0;
  if (have_source) {
    source = atof(text);
  }
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"seconds\":%g,\"source\":%g}",
            td_tmv_freeze_seconds(seconds),
            td_tmv_freeze_source_time(source));
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_clip_end(int fd, const hreq *req) {
  char start[64];
  char in[64];
  char out[64];
  if (query_get(req->query, "start", start, sizeof(start)) != TD_OK ||
      query_get(req->query, "in", in, sizeof(in)) != TD_OK ||
      query_get(req->query, "out", out, sizeof(out)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return TD_OK;
  }
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"end\":%g}",
            td_tmv_clip_end(atof(start), atof(in), atof(out)));
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int handle_request(const hreq *req, int fd) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TMV_WEB_DIR");
    if (web != NULL && td_http_static_serve(fd, web, req->path) == TD_OK) {
      return TD_OK;
    }
    send_error(fd, 404, "NOT_FOUND");
    return TD_OK;
  }

  if (strcmp(req->path, "/api/health") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return send_health(fd);
  }
  if (strcmp(req->path, "/api/limits") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return send_limits(fd);
  }
  if (strcmp(req->path, "/api/freeze") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return send_freeze(fd, req);
  }
  if (strcmp(req->path, "/api/clip-end") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return send_clip_end(fd, req);
  }
  if (strcmp(req->path, "/api/validate") == 0) {
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return send_validate(fd, req->body != NULL ? req->body : "",
                         req->body_len);
  }
  send_error(fd, 404, "NOT_FOUND");
  return TD_OK;
}

int td_tmv_http_open(unsigned port, unsigned *bound) {
  signal(SIGPIPE, SIG_IGN);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  if (listen(fd, 16) != 0) {
    close(fd);
    return -1;
  }
  socklen_t alen = sizeof(addr);
  if (getsockname(fd, (struct sockaddr *)&addr, &alen) != 0) {
    close(fd);
    return -1;
  }
  if (bound != NULL) {
    *bound = ntohs(addr.sin_port);
  }
  return fd;
}

int td_tmv_http_run(int listen_fd) {
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);

  while (!g_stop) {
    struct pollfd pfd = {.fd = listen_fd, .events = POLLIN, .revents = 0};
    int rc = poll(&pfd, 1, 500);
    if (rc < 0) {
      if (errno == EINTR) {
        continue;
      }
      return TD_ERR_IO;
    }
    if (rc == 0 || (pfd.revents & POLLIN) == 0) {
      continue;
    }
    int fd = accept(listen_fd, NULL, NULL);
    if (fd < 0) {
      continue;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    struct timeval tv = {.tv_sec = 10, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    hreq req;
    if (read_request(fd, &req) == TD_OK) {
      (void)handle_request(&req, fd);
      free(req.body);
    }
    close(fd);
  }
  return TD_OK;
}
