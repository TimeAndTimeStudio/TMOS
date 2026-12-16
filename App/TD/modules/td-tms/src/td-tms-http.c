/* td-tms-http.c — TMS stream-studio loopback JSON API.
 *
 * TMS is an FFmpeg/scrcpy controller, and this image has neither binary, so the
 * server never starts a process. What it does expose is the decision layer the
 * UI actually needs: normalising an RTMP URL, validating a VAAPI device and an
 * encoder configuration, and turning a job description into the exact argv TMS
 * would run. The argv is the same one the CLI prints, from the same functions,
 * so the plan shown in the UI and the plan the CLI produces cannot drift.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/limits
 *   GET  /api/rtmp?url=
 *   GET  /api/vaapi?device=
 *   GET  /api/stream-config?encoder=&width=&height=&fps=&bitrate=
 *   GET  /api/phone
 *   POST /api/phone            normalise/clamp a scene
 *   POST /api/overlay          validate an overlay layer
 *   POST /api/recording        validate a probe result
 *   POST /api/plan             {kind, ...} -> argv
 */
#include "td-tms.h"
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
#define TMS_JSON_MAX_NODES 4096
#define TMS_JSON_MAX_DEPTH 8
#define TMS_JSON_MAX_STR 4096
/* Worst case a plan is TD_TMS_ARGV_MAX arguments of TD_TMS_ARG_MAX bytes, but
 * real plans are ~50 short strings; 64 KiB is comfortably above the largest. */
#define TMS_RESP_MAX (64 * 1024)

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

/* --- JSON value reader (bounded, same shape as TMV/TMF) -------------- */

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
  char buf[TMS_JSON_MAX_STR];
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
  if (depth > TMS_JSON_MAX_DEPTH) {
    return TD_ERR_INVALID;
  }
  if (++jp->nodes > TMS_JSON_MAX_NODES) {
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

static const char *jobj_str(const jval *obj, const char *key) {
  const jval *v = jobj_get(obj, key);
  if (v == NULL || v->type != J_STR) {
    return NULL;
  }
  return v->str;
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

/* --- helpers -------------------------------------------------------- */

/* Serialises one plan. `run` is the argv[0] the UI must show, and it is
 * deliberately not a resolved path: the server does not know where ffmpeg is
 * installed, and pretending otherwise would be the same lie as claiming it can
 * encode. */
static void send_plan(jbuf *j, const char *kind, const td_tms_argv *argv,
                      int valid, const char *code) {
  jb_printf(j, "{\"valid\":%s,\"kind\":", valid ? "true" : "false");
  jb_str(j, kind);
  /* A scrcpy plan is a scrcpy invocation, not an ffmpeg one; reporting the
   * wrong program would make the UI spawn the wrong binary. */
  jb_printf(j, ",\"run\":\"%s\",\"argv\":[",
            strcmp(kind, "scrcpy") == 0 ? "scrcpy" : "ffmpeg");
  for (size_t i = 0; i < argv->argc; i++) {
    if (i != 0) {
      jb_printf(j, ",");
    }
    jb_str(j, argv->argv[i]);
  }
  jb_printf(j, "]");
  if (code != NULL) {
    jb_printf(j, ",\"error\":");
    jb_str(j, code);
  }
  jb_printf(j, "}");
}

static const char *str_or(const jval *obj, const char *key,
                          const char *fallback) {
  const char *s = jobj_str(obj, key);
  return s != NULL ? s : fallback;
}

/* --- routes --------------------------------------------------------- */

static int send_health(int fd) {
  char body[512];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"ok\":true,\"name\":\"tms\",\"version\":\"%s\",",
            TD_MODULE_VERSION);
  /* `encode` and `scrcpy` are false because neither binary is in this image.
   * The UI reads these before it offers a Start button. */
  jb_printf(&j, "\"encode\":false,\"scrcpy\":false,\"ffmpeg\":false,"
                "\"plannedJobs\":6}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_limits(int fd) {
  char body[1024];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"fps\":[%d,60],\"streamBitrateKbps\":%d,"
                "\"scrcpyMaxBitrate\":%d,\"rtmpSchemes\":[\"rtmp\",\"rtmps\"],"
                "\"vaapiPrefix\":\"/dev/dri/renderD\",\"kinds\":[",
            TD_TMS_STREAM_FPS_MIN, TD_TMS_STREAM_BITRATE_KBPS,
            TD_TMS_SCRCPY_MAX_BITRATE);
  const char *kinds[] = {"capture", "publish", "record",
                         "remux",   "transcode", "scrcpy"};
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_str(&j, kinds[i]);
  }
  jb_printf(&j, "],\"recording\":{\"width\":1920,\"height\":1080,\"fps\":60,"
                "\"minDuration\":0.2},\"phone\":{\"bitrateMax\":%d,"
                "\"x\":[0,3840],\"y\":[0,2160],\"width\":[32,3840],"
                "\"height\":[32,2160]}}",
            TD_TMS_SCRCPY_MAX_BITRATE);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_rtmp(int fd, const hreq *req) {
  char url[TD_TMS_ARG_MAX];
  if (query_get(req->query, "url", url, sizeof(url)) != TD_OK) {
    send_error(fd, 400, "NO_URL");
    return TD_OK;
  }
  char out[TD_TMS_ARG_MAX];
  int rc = td_tms_rtmp_normalize(url, out, sizeof(out));
  char body[TD_TMS_ARG_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  if (rc == TD_OK) {
    jb_printf(&j, "{\"valid\":true,\"unset\":%s,\"rtmp\":",
              out[0] == '\0' ? "true" : "false");
    jb_str(&j, out);
    jb_printf(&j, "}");
  } else {
    jb_printf(&j, "{\"valid\":false,\"error\":");
    jb_str(&j, rc == TD_ERR_NOMEM ? "TOO_LONG" : "SCHEME");
    jb_printf(&j, "}");
  }
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_vaapi(int fd, const hreq *req) {
  char device[TD_TMS_ARG_MAX];
  if (query_get(req->query, "device", device, sizeof(device)) != TD_OK) {
    send_error(fd, 400, "NO_DEVICE");
    return TD_OK;
  }
  char body[128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s}",
            td_tms_vaapi_device_valid(device) ? "true" : "false");
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_stream_config(int fd, const hreq *req) {
  char encoder[64];
  char width[32];
  char height[32];
  char fps[32];
  char bitrate[32];
  if (query_get(req->query, "encoder", encoder, sizeof(encoder)) != TD_OK ||
      query_get(req->query, "width", width, sizeof(width)) != TD_OK ||
      query_get(req->query, "height", height, sizeof(height)) != TD_OK ||
      query_get(req->query, "fps", fps, sizeof(fps)) != TD_OK ||
      query_get(req->query, "bitrate", bitrate, sizeof(bitrate)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return TD_OK;
  }
  int ok = td_tms_stream_config_valid(encoder, atoi(width), atoi(height),
                                      atoi(fps), atoi(bitrate));
  char body[192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"encoder\":", ok ? "true" : "false");
  jb_str(&j, encoder);
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static void send_overlay_json(jbuf *j, const td_tms_overlay *o, int valid) {
  jb_printf(j, "{\"valid\":%s,\"overlay\":{\"name\":", valid ? "true" : "false");
  jb_str(j, o->name);
  jb_printf(j, ",\"url\":");
  jb_str(j, o->url);
  jb_printf(j, ",\"enabled\":%d,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,"
               "\"opacity\":%d,\"crop\":[%g,%g,%g,%g]}}",
            o->enabled ? 1 : 0, o->x, o->y, o->width, o->height, o->opacity,
            o->crop_left, o->crop_top, o->crop_right, o->crop_bottom);
}

static int send_phone(int fd) {
  td_tms_phone phone;
  td_tms_phone_defaults(&phone);
  /* Defaults are normalised before they are shown, so the UI never displays a
   * value the model would reject. */
  int ok = td_tms_phone_normalize(&phone) == TD_OK;
  char body[512];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"phone\":{\"serial\":", ok ? "true" : "false");
  jb_str(&j, phone.serial);
  jb_printf(&j, ",\"bitrate\":%d,\"x\":%d,\"y\":%d,\"width\":%d,"
                "\"height\":%d}}",
            phone.bitrate, phone.x, phone.y, phone.width, phone.height);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_phone(int fd, const jval *root) {
  td_tms_phone phone;
  td_tms_phone_defaults(&phone);
  const char *serial = jobj_str(root, "serial");
  if (serial != NULL) {
    snprintf(phone.serial, sizeof(phone.serial), "%s", serial);
  }
  double v = 0;
  if (jobj_num(root, "bitrate", &v) == TD_OK) {
    phone.bitrate = (int)v;
  }
  if (jobj_num(root, "x", &v) == TD_OK) {
    phone.x = (int)v;
  }
  if (jobj_num(root, "y", &v) == TD_OK) {
    phone.y = (int)v;
  }
  if (jobj_num(root, "width", &v) == TD_OK) {
    phone.width = (int)v;
  }
  if (jobj_num(root, "height", &v) == TD_OK) {
    phone.height = (int)v;
  }
  /* normalise() clamps an over-large bitrate before it validates, so the reply
   * shows the clamped value the caller should use. */
  int ok = td_tms_phone_normalize(&phone) == TD_OK;
  char body[512];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"phone\":{\"serial\":", ok ? "true" : "false");
  jb_str(&j, phone.serial);
  jb_printf(&j, ",\"bitrate\":%d,\"x\":%d,\"y\":%d,\"width\":%d,"
                "\"height\":%d}}",
            phone.bitrate, phone.x, phone.y, phone.width, phone.height);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_overlay(int fd, const jval *root) {
  td_tms_overlay o;
  td_tms_overlay_defaults(&o);
  const char *s = jobj_str(root, "name");
  if (s != NULL) {
    snprintf(o.name, sizeof(o.name), "%s", s);
  }
  s = jobj_str(root, "url");
  if (s != NULL) {
    snprintf(o.url, sizeof(o.url), "%s", s);
  }
  double v = 0;
  if (jobj_num(root, "enabled", &v) == TD_OK) {
    o.enabled = v != 0;
  }
  if (jobj_num(root, "x", &v) == TD_OK) {
    o.x = (int)v;
  }
  if (jobj_num(root, "y", &v) == TD_OK) {
    o.y = (int)v;
  }
  if (jobj_num(root, "width", &v) == TD_OK) {
    o.width = (int)v;
  }
  if (jobj_num(root, "height", &v) == TD_OK) {
    o.height = (int)v;
  }
  if (jobj_num(root, "opacity", &v) == TD_OK) {
    o.opacity = (int)v;
  }
  if (jobj_num(root, "cropLeft", &v) == TD_OK) {
    o.crop_left = v;
  }
  if (jobj_num(root, "cropTop", &v) == TD_OK) {
    o.crop_top = v;
  }
  if (jobj_num(root, "cropRight", &v) == TD_OK) {
    o.crop_right = v;
  }
  if (jobj_num(root, "cropBottom", &v) == TD_OK) {
    o.crop_bottom = v;
  }
  char body[8192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_overlay_json(&j, &o, td_tms_overlay_valid(&o));
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_recording(int fd, const jval *root) {
  double v = 0;
  int width = 0;
  int height = 0;
  double fps = 0;
  double duration = 0;
  int has_video = 0;
  int has_audio = 0;
  int audio_required = 0;
  const char *codec = jobj_str(root, "codec");
  if (jobj_num(root, "width", &v) == TD_OK) {
    width = (int)v;
  }
  if (jobj_num(root, "height", &v) == TD_OK) {
    height = (int)v;
  }
  if (jobj_num(root, "fps", &v) == TD_OK) {
    fps = v;
  }
  if (jobj_num(root, "duration", &v) == TD_OK) {
    duration = v;
  }
  if (jobj_num(root, "hasVideo", &v) == TD_OK) {
    has_video = v != 0;
  }
  if (jobj_num(root, "hasAudio", &v) == TD_OK) {
    has_audio = v != 0;
  }
  if (jobj_num(root, "audioRequired", &v) == TD_OK) {
    audio_required = v != 0;
  }
  int ok = td_tms_recording_valid(codec, width, height, fps, duration,
                                  has_video, has_audio, audio_required);
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"width\":%d,\"height\":%d,\"fps\":%g,"
                "\"duration\":%g}",
            ok ? "true" : "false", width, height, fps, duration);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_plan(int fd, const jval *root) {
  const char *kind = jobj_str(root, "kind");
  if (kind == NULL) {
    send_error(fd, 400, "NO_KIND");
    return TD_OK;
  }
  /* One buffer per request: the largest plan (capture with audio) is ~60 short
   * strings, far below this, but an oversized argv must fail closed rather than
   * emit truncated JSON. */
  static char out[TMS_RESP_MAX];
  jbuf j;
  jb_init(&j, out, sizeof(out));
  td_tms_argv argv;
  memset(&argv, 0, sizeof(argv));
  double v = 0;
  int audio = 1;
  if (jobj_num(root, "audio", &v) == TD_OK) {
    audio = v != 0;
  }

  int rc = TD_ERR_INVALID;
  if (strcmp(kind, "capture") == 0) {
    int width = 0;
    int height = 0;
    int fps = 0;
    int bitrate = 0;
    if (jobj_num(root, "width", &v) == TD_OK) {
      width = (int)v;
    }
    if (jobj_num(root, "height", &v) == TD_OK) {
      height = (int)v;
    }
    if (jobj_num(root, "fps", &v) == TD_OK) {
      fps = (int)v;
    }
    if (jobj_num(root, "bitrate", &v) == TD_OK) {
      bitrate = (int)v;
    }
    rc = td_tms_capture_args(&argv, width, height, fps, bitrate,
                             str_or(root, "device", ""),
                             str_or(root, "rtmp", ""), audio);
  } else if (strcmp(kind, "publish") == 0) {
    rc = td_tms_publisher_args(&argv, str_or(root, "rtmp", ""), audio);
  } else if (strcmp(kind, "record") == 0) {
    rc = td_tms_recorder_args(&argv, str_or(root, "output", ""), audio);
  } else if (strcmp(kind, "remux") == 0) {
    rc = td_tms_remux_args(&argv, str_or(root, "input", ""),
                           str_or(root, "output", ""));
  } else if (strcmp(kind, "transcode") == 0) {
    rc = td_tms_transcode_args(&argv, str_or(root, "input", ""),
                               str_or(root, "output", ""),
                               str_or(root, "device", ""));
  } else if (strcmp(kind, "scrcpy") == 0) {
    int bitrate = 0;
    int fps = 0;
    if (jobj_num(root, "bitrate", &v) == TD_OK) {
      bitrate = (int)v;
    }
    if (jobj_num(root, "fps", &v) == TD_OK) {
      fps = (int)v;
    }
    rc = td_tms_scrcpy_args(&argv, str_or(root, "serial", ""),
                            str_or(root, "remote", ""),
                            str_or(root, "scid", ""), bitrate, fps,
                            str_or(root, "version", ""));
  } else {
    send_error(fd, 400, "UNKNOWN_KIND");
    return TD_OK;
  }

  if (rc != TD_OK) {
    /* A refused plan is a 200 with valid:false: the caller's job description
     * was understood, it just cannot be run, and the UI needs the kind back. */
    send_plan(&j, kind, &argv, 0, rc == TD_ERR_NOMEM ? "TOO_LONG" : "INVALID");
  } else {
    send_plan(&j, kind, &argv, 1, NULL);
  }
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
  return TD_OK;
}

static int is_get_route(const char *path) {
  return strcmp(path, "/api/health") == 0 || strcmp(path, "/api/limits") == 0 ||
         strcmp(path, "/api/rtmp") == 0 || strcmp(path, "/api/vaapi") == 0 ||
         strcmp(path, "/api/stream-config") == 0 ||
         strcmp(path, "/api/phone") == 0;
}

static int is_post_route(const char *path) {
  return strcmp(path, "/api/phone") == 0 ||
         strcmp(path, "/api/overlay") == 0 ||
         strcmp(path, "/api/recording") == 0 ||
         strcmp(path, "/api/plan") == 0;
}

static int handle_request(const hreq *req, int fd) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TMS_WEB_DIR");
    if (web != NULL && td_http_static_serve(fd, web, req->path) == TD_OK) {
      return TD_OK;
    }
    send_error(fd, 404, "NOT_FOUND");
    return TD_OK;
  }
  int get_route = is_get_route(req->path);
  int post_route = is_post_route(req->path);

  /* An unknown path is a 404 whatever the verb; a known path with the wrong
   * verb is a 405. Checking paths before verbs instead makes "POST to a
   * GET-only route" look like a missing resource, which sends the caller in
   * the wrong direction. */
  if (!get_route && !post_route) {
    send_error(fd, 404, "NOT_FOUND");
    return TD_OK;
  }
  if (!is_get && !is_post) {
    send_error(fd, 405, "METHOD");
    return TD_OK;
  }
  if (is_get) {
    if (!get_route) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    if (strcmp(req->path, "/api/health") == 0) {
      return send_health(fd);
    }
    if (strcmp(req->path, "/api/limits") == 0) {
      return send_limits(fd);
    }
    if (strcmp(req->path, "/api/rtmp") == 0) {
      return send_rtmp(fd, req);
    }
    if (strcmp(req->path, "/api/vaapi") == 0) {
      return send_vaapi(fd, req);
    }
    if (strcmp(req->path, "/api/stream-config") == 0) {
      return send_stream_config(fd, req);
    }
    return send_phone(fd);
  }

  enum { P_NONE = 0, P_PHONE, P_OVERLAY, P_RECORDING, P_PLAN } route = P_NONE;
  if (strcmp(req->path, "/api/phone") == 0) {
    route = P_PHONE;
  } else if (strcmp(req->path, "/api/overlay") == 0) {
    route = P_OVERLAY;
  } else if (strcmp(req->path, "/api/recording") == 0) {
    route = P_RECORDING;
  } else if (strcmp(req->path, "/api/plan") == 0) {
    route = P_PLAN;
  }
  if (route == P_NONE) {
    /* POST to a GET-only route. */
    send_error(fd, 405, "METHOD");
    return TD_OK;
  }

  if (req->body_len == 0) {
    send_error(fd, 400, "EMPTY");
    return TD_OK;
  }
  jval root;
  int rc = json_parse(req->body, &root);
  if (rc != TD_OK) {
    send_error(fd, rc == TD_ERR_NOMEM ? 413 : 400, "BAD_JSON");
    return TD_OK;
  }
  if (root.type != J_OBJ) {
    jval_free(&root);
    send_error(fd, 400, "BAD_JSON");
    return TD_OK;
  }
  switch (route) {
    case P_PHONE:
      (void)post_phone(fd, &root);
      break;
    case P_OVERLAY:
      (void)post_overlay(fd, &root);
      break;
    case P_RECORDING:
      (void)post_recording(fd, &root);
      break;
    default:
      (void)post_plan(fd, &root);
      break;
  }
  jval_free(&root);
  return TD_OK;
}

int td_tms_http_open(unsigned port, unsigned *bound) {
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

int td_tms_http_run(int listen_fd) {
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
