/* td-tmg-http.c — TMG game-IDE loopback JSON API.
 *
 * TMG owns two kinds of thing: path/argv rules (resolve a project-relative
 * path, name a rename, pick a TME CLI candidate, build the `<cli> build` and
 * TSL command lines) and the real build runner that spawns the project's TME.
 *
 * Only the first kind is exposed here. This image ships no TME and no TSL
 * compiler, so /api/health reports tme:false/build:false/run:false/tsl:false
 * and there is deliberately no route that would spawn a process. The argv
 * routes return the command line a build *would* use, which is the useful part
 * of the IDE without pretending the toolchain is installed.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/limits
 *   GET  /api/resolve-safe?root=&rel=
 *   GET  /api/rename-name?value=
 *   GET  /api/project-name?path=
 *   GET  /api/project-root?tmeDir=&tme=&tsl=
 *   GET  /api/tme-path?path=&index=
 *   GET  /api/build-output?path=&index=
 *   GET  /api/tool?value=
 *   POST /api/build-args   {cli}
 *   POST /api/run-args     {cli}
 *   POST /api/tsl-args     {command, file, output}
 */
#include "td-tmg.h"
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
#define HTTP_MAX_BODY (64 * 1024)
#define TMG_JSON_MAX_NODES 4096
#define TMG_JSON_MAX_DEPTH 8
#define TMG_JSON_MAX_STR 4096
#define TMG_PATH_MAX 4096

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
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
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

static void send_bool(int fd, int valid) {
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s}", valid ? "true" : "false");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

/* --- JSON value reader (bounded, same shape as TMV/TMF/TMS/TML) ------ */

enum { J_NULL = 0, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct jval {
  int type;
  double num;
  int boolean;
  char *str;
  struct jval *items;
  char **keys;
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
  char buf[TMG_JSON_MAX_STR];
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
  if (depth > TMG_JSON_MAX_DEPTH) {
    return TD_ERR_INVALID;
  }
  if (++jp->nodes > TMG_JSON_MAX_NODES) {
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

/* Small helper: read a query int, falling back to `dflt` when absent and
 * rejecting garbage rather than silently accepting it as 0. */
static int query_int(const char *query, const char *key, int dflt, int *out) {
  char text[32];
  if (query_get(query, key, text, sizeof(text)) != TD_OK) {
    *out = dflt;
    return TD_OK;
  }
  char *end = NULL;
  long v = strtol(text, &end, 10);
  if (end == text || *end != '\0' || v < -2147483648L || v > 2147483647L) {
    return TD_ERR_INVALID;
  }
  *out = (int)v;
  return TD_OK;
}

/* --- argv output ---------------------------------------------------- */

static void send_argv(int fd, const char *field, const td_tmg_argv *args) {
  char body[TD_TMG_ARGV_MAX * TD_TMG_ARG_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":true,\"%s\":[", field);
  for (size_t i = 0; i < args->argc; i++) {
    if (i > 0) {
      jb_printf(&j, ",");
    }
    jb_str(&j, args->argv[i]);
  }
  jb_printf(&j, "]}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

/* --- routes --------------------------------------------------------- */

static int send_health(int fd) {
  char body[384];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"ok\":true,\"name\":\"tmg\",\"version\":\"%s\",",
            TD_MODULE_VERSION);
  /* The image has no TME, no TSL compiler and no way to run a game, so the IDE
   * must not render Build/Run/Compile as enabled. */
  jb_printf(&j,
            "\"tme\":false,\"build\":false,\"run\":false,\"tsl\":false,"
            "\"models\":true}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_limits(int fd) {
  char body[768];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j,
            "{\"argvMax\":%d,\"argMax\":%d,\"tools\":[\"map\",\"pixel\","
            "\"tileset\"],\"tmeCandidates\":[\"TME/tme/bin/tme\","
            "\"TME/tme/bin/tme.cmd\",\"tme/bin/tme\",\"tme/bin/tme.cmd\"],"
            "\"buildOutputs\":[\"build/index.html\",\"dist/index.html\","
            "\"out/index.html\"],\"tslCommands\":[\"build\",\"check\",\"run\"],"
            "\"buildCaptureMax\":%u,\"buildTimeoutSec\":300}",
            TD_TMG_ARGV_MAX, TD_TMG_ARG_MAX, TD_TMG_BUILD_OUTPUT_MAX);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_resolve_safe(int fd, const hreq *req) {
  char root[1024];
  char rel[1024];
  if (query_get(req->query, "root", root, sizeof(root)) != TD_OK ||
      query_get(req->query, "rel", rel, sizeof(rel)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char out[TMG_PATH_MAX];
  int rc = td_tmg_resolve_safe(root, rel, out, sizeof(out));
  char body[TMG_PATH_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s", rc == TD_OK ? "true" : "false");
  if (rc == TD_OK) {
    jb_printf(&j, ",\"path\":");
    jb_str(&j, out);
  } else if (rc == TD_ERR_NOMEM) {
    /* Escaping the root and exceeding a buffer are different answers; the UI
     * shows "outside project" for one and "path too long" for the other. */
    jb_printf(&j, ",\"reason\":\"TOO_LONG\"");
  }
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_rename_name(int fd, const hreq *req) {
  char value[1024];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  send_bool(fd, td_tmg_rename_name_valid(value));
  return TD_OK;
}

static int send_project_name(int fd, const hreq *req) {
  char path[1024];
  if (query_get(req->query, "path", path, sizeof(path)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char name[1024];
  int rc = td_tmg_project_name(path, name, sizeof(name));
  char body[1152];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s", rc == TD_OK ? "true" : "false");
  if (rc == TD_OK) {
    jb_printf(&j, ",\"name\":");
    jb_str(&j, name);
  }
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_project_root(int fd, const hreq *req) {
  int tme_dir = 0;
  int tme = 0;
  int tsl = 0;
  if (query_int(req->query, "tmeDir", 0, &tme_dir) != TD_OK ||
      query_int(req->query, "tme", 0, &tme) != TD_OK ||
      query_int(req->query, "tsl", 0, &tsl) != TD_OK) {
    send_error(fd, 400, "BAD_VALUE");
    return TD_OK;
  }
  send_bool(fd, td_tmg_is_project_root(tme_dir, tme, tsl));
  return TD_OK;
}

static int send_candidate(int fd, const hreq *req, int which) {
  char path[1024];
  int index = 0;
  if (query_get(req->query, "path", path, sizeof(path)) != TD_OK ||
      query_int(req->query, "index", 0, &index) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char out[TMG_PATH_MAX];
  int rc = which == 0 ? td_tmg_tme_path(path, index, out, sizeof(out))
                      : td_tmg_build_output(path, index, out, sizeof(out));
  char body[TMG_PATH_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s", rc == TD_OK ? "true" : "false");
  if (rc == TD_OK) {
    jb_printf(&j, ",\"path\":");
    jb_str(&j, out);
  }
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_tool(int fd, const hreq *req) {
  char value[64];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  send_bool(fd, td_tmg_tool_valid(value));
  return TD_OK;
}

static int post_build_or_run(int fd, const jval *root, int build) {
  const char *cli = jobj_str(root, "cli");
  td_tmg_argv args;
  int rc = build ? td_tmg_build_args(&args, cli) : td_tmg_run_args(&args, cli);
  if (rc != TD_OK) {
    char body[64];
    jbuf j;
    jb_init(&j, body, sizeof(body));
    jb_printf(&j, "{\"valid\":false,\"reason\":\"NO_CLI\"}");
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
    return TD_OK;
  }
  send_argv(fd, "argv", &args);
  return TD_OK;
}

static int post_tsl(int fd, const jval *root) {
  const char *command = jobj_str(root, "command");
  const char *file = jobj_str(root, "file");
  const char *output = jobj_str(root, "output");
  td_tmg_argv args;
  int rc = td_tmg_tsl_args(&args, command, file, output);
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  if (rc == TD_OK) {
    send_argv(fd, "argv", &args);
    return TD_OK;
  }
  const char *reason = "BAD_ARGS";
  if (file == NULL || strchr(file, '.') == NULL) {
    reason = "NO_FILE";
  } else if (file != NULL && strlen(file) >= 4) {
    const char *tail = file + strlen(file) - 4;
    if (!(tail[0] == '.' &&
          tolower((unsigned char)tail[1]) == 't' &&
          tolower((unsigned char)tail[2]) == 's' &&
          tolower((unsigned char)tail[3]) == 'l')) {
      reason = "NOT_TSL";
    }
  }
  if (command == NULL) {
    reason = "NO_COMMAND";
  }
  jb_printf(&j, "{\"valid\":false,\"reason\":\"%s\"}", reason);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int is_get_route(const char *path) {
  return strcmp(path, "/api/health") == 0 || strcmp(path, "/api/limits") == 0 ||
         strcmp(path, "/api/resolve-safe") == 0 ||
         strcmp(path, "/api/rename-name") == 0 ||
         strcmp(path, "/api/project-name") == 0 ||
         strcmp(path, "/api/project-root") == 0 ||
         strcmp(path, "/api/tme-path") == 0 ||
         strcmp(path, "/api/build-output") == 0 ||
         strcmp(path, "/api/tool") == 0;
}

static int is_post_route(const char *path) {
  return strcmp(path, "/api/build-args") == 0 ||
         strcmp(path, "/api/run-args") == 0 ||
         strcmp(path, "/api/tsl-args") == 0;
}

/* Path first, then verb: a POST to a GET-only route must be 405, not 404. */
static int handle_request(const hreq *req, int fd) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TMG_WEB_DIR");
    if (web != NULL && td_http_static_serve(fd, web, req->path) == TD_OK) {
      return TD_OK;
    }
    send_error(fd, 404, "NOT_FOUND");
    return TD_OK;
  }
  int get_route = is_get_route(req->path);
  int post_route = is_post_route(req->path);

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
    if (strcmp(req->path, "/api/resolve-safe") == 0) {
      return send_resolve_safe(fd, req);
    }
    if (strcmp(req->path, "/api/rename-name") == 0) {
      return send_rename_name(fd, req);
    }
    if (strcmp(req->path, "/api/project-name") == 0) {
      return send_project_name(fd, req);
    }
    if (strcmp(req->path, "/api/project-root") == 0) {
      return send_project_root(fd, req);
    }
    if (strcmp(req->path, "/api/tme-path") == 0) {
      return send_candidate(fd, req, 0);
    }
    if (strcmp(req->path, "/api/build-output") == 0) {
      return send_candidate(fd, req, 1);
    }
    return send_tool(fd, req);
  }

  if (!post_route) {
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
  if (strcmp(req->path, "/api/build-args") == 0) {
    (void)post_build_or_run(fd, &root, 1);
  } else if (strcmp(req->path, "/api/run-args") == 0) {
    (void)post_build_or_run(fd, &root, 0);
  } else {
    (void)post_tsl(fd, &root);
  }
  jval_free(&root);
  return TD_OK;
}

int td_tmg_http_open(unsigned port, unsigned *bound) {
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

int td_tmg_http_run(int listen_fd) {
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
