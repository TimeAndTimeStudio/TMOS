/* td-tml-http.c — TML launcher loopback JSON API.
 *
 * TML owns the launcher rules: what an instance id may look like, how a memory
 * string canonicalises, which Java runtime wins, what a Modrinth ref/hash may
 * be, and the Microsoft device-code state machine. None of that needs the
 * network, and this image has no JDK and no downloader, so the server exposes
 * the rules only. /api/health says so, and there is no install/auth route to
 * mistake for one that works.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/limits
 *   GET  /api/instance-id?value=
 *   GET  /api/instance-name?value=
 *   GET  /api/memory?value=
 *   GET  /api/memory-pair?min=&max=
 *   GET  /api/java?name=
 *   GET  /api/modrinth-ref?value=
 *   GET  /api/search-limit?limit=
 *   GET  /api/hash?kind=sha1|sha512&value=
 *   GET  /api/device-expired?now=&expiresAt=
 *   POST /api/instance-meta   {type, loader, java, port, eula}
 *   POST /api/extra-args      {args: [...]}
 *   POST /api/java-pick       {majors: [...]}
 *   POST /api/device-start    {expiresIn, interval}
 *   POST /api/device-poll     {error, interval}
 */
#include "td-tml.h"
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
#define TML_JSON_MAX_NODES 4096
#define TML_JSON_MAX_DEPTH 8
#define TML_JSON_MAX_STR 4096
#define TML_MAX_MAJORS 64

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

static void send_bool(jbuf *j, int valid) {
  jb_printf(j, "{\"valid\":%s}", valid ? "true" : "false");
}

/* --- JSON value reader (bounded, same shape as TMV/TMF/TMS) ---------- */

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
  char buf[TML_JSON_MAX_STR];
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
          /* Only the escapes that appear in practical names/args are needed;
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
  if (depth > TML_JSON_MAX_DEPTH) {
    return TD_ERR_INVALID;
  }
  if (++jp->nodes > TML_JSON_MAX_NODES) {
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

/* --- routes --------------------------------------------------------- */

static int send_health(int fd) {
  char body[384];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"ok\":true,\"name\":\"tml\",\"version\":\"%s\",",
            TD_MODULE_VERSION);
  /* These three are false because the image has no JDK, no downloader and no
   * token exchange; a launcher that claimed otherwise would hand the UI a
   * Play button that cannot work. */
  jb_printf(&j,
            "\"download\":false,\"auth\":false,\"java\":false,"
            "\"instances\":true}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_limits(int fd) {
  char body[768];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j,
            "{\"nameMax\":%d,\"idMax\":64,\"extraArgsMax\":%d,\"argMax\":%d,"
            "\"modrinthLimit\":[1,%d],\"defaultPort\":%d,"
            "\"device\":{\"expiresIn\":%d,\"interval\":%d,\"slowDownStep\":%d},"
            "\"types\":[\"client\",\"server\"],\"loaders\":[\"fabric\"],"
            "\"javas\":[\"minecraft-bundled\"]}",
            TD_TML_NAME_MAX, TD_TML_EXTRA_ARGS_MAX, TD_TML_ARG_MAX,
            TD_TML_MODRINTH_LIMIT_MAX, TD_TML_DEFAULT_PORT,
            TD_TML_DEVICE_DEFAULT_EXPIRES, TD_TML_DEVICE_DEFAULT_INTERVAL,
            TD_TML_DEVICE_SLOW_DOWN_STEP);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_instance_id(int fd, const hreq *req) {
  char value[256];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, td_tml_instance_id_valid(value));
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_instance_name(int fd, const hreq *req) {
  char value[TD_TML_NAME_MAX * 4];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char name[TD_TML_NAME_MAX + 1];
  int rc = td_tml_instance_name(value, name, sizeof(name));
  char body[TD_TML_NAME_MAX + 128];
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

static int send_memory(int fd, const hreq *req) {
  char value[64];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  unsigned long long bytes = 0;
  char canonical[32];
  int ok = td_tml_memory_parse(value, &bytes) == TD_OK &&
           td_tml_memory_normalize(value, canonical, sizeof(canonical)) ==
               TD_OK;
  char body[192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s", ok ? "true" : "false");
  if (ok) {
    jb_printf(&j, ",\"bytes\":%llu,\"canonical\":", bytes);
    jb_str(&j, canonical);
  }
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int send_memory_pair(int fd, const hreq *req) {
  char min[64];
  char max[64];
  if (query_get(req->query, "min", min, sizeof(min)) != TD_OK ||
      query_get(req->query, "max", max, sizeof(max)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, td_tml_memory_pair_valid(min, max));
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_java(int fd, const hreq *req) {
  char name[128];
  if (query_get(req->query, "name", name, sizeof(name)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  int valid = td_tml_java_name_valid(name);
  int major = td_tml_java_major(name);
  char body[192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"major\":%d}", valid ? "true" : "false",
            major);
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_modrinth_ref(int fd, const hreq *req) {
  char value[256];
  if (query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, td_tml_modrinth_ref_valid(value));
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_search_limit(int fd, const hreq *req) {
  char text[32];
  if (query_get(req->query, "limit", text, sizeof(text)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, td_tml_modrinth_search_limit_valid(atoi(text)));
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_hash(int fd, const hreq *req) {
  char kind[16];
  char value[256];
  if (query_get(req->query, "kind", kind, sizeof(kind)) != TD_OK ||
      query_get(req->query, "value", value, sizeof(value)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  int valid;
  if (strcmp(kind, "sha1") == 0) {
    valid = td_tml_sha1_valid(value);
  } else if (strcmp(kind, "sha512") == 0) {
    valid = td_tml_sha512_valid(value);
  } else {
    send_error(fd, 400, "UNKNOWN_KIND");
    return TD_OK;
  }
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, valid);
  send_json(fd, 200, body);
  return TD_OK;
}

static int send_device_expired(int fd, const hreq *req) {
  char now[32];
  char expires[32];
  if (query_get(req->query, "now", now, sizeof(now)) != TD_OK ||
      query_get(req->query, "expiresAt", expires, sizeof(expires)) != TD_OK) {
    send_error(fd, 400, "NO_VALUE");
    return TD_OK;
  }
  /* Millisecond timestamps are ~1.7e12, well inside double's exact-integer
   * range, so the JSON number path loses nothing here. */
  long long n = strtoll(now, NULL, 10);
  long long e = strtoll(expires, NULL, 10);
  char body[64];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  send_bool(&j, td_tml_device_expired(n, e));
  send_json(fd, 200, body);
  return TD_OK;
}

static int post_instance_meta(int fd, const jval *root) {
  const char *type = jobj_str(root, "type");
  const char *loader = jobj_str(root, "loader");
  const char *java = jobj_str(root, "java");
  double v = 0;
  int port = 0;
  int eula = 0;
  /* Keep the numbers as sent: coercing `eula:2` to 1 (or a fractional port to
   * an int) would report a rejected setting as accepted, and the UI would save
   * something the launcher then refuses at start time. */
  if (jobj_num(root, "port", &v) == TD_OK) {
    port = (v >= -2147483648.0 && v <= 2147483647.0) ? (int)v : 0;
  }
  if (jobj_num(root, "eula", &v) == TD_OK) {
    eula = (v >= -2147483648.0 && v <= 2147483647.0) ? (int)v : -1;
  }
  char body[192];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"port\":%d,\"eula\":%d}",
            td_tml_instance_meta_valid(type, loader, java, port, eula)
                ? "true"
                : "false",
            port, eula);
  send_json(fd, 200, body);
  return TD_OK;
}

static int post_extra_args(int fd, const jval *root) {
  const jval *args = jobj_get(root, "args");
  int ok = 0;
  size_t count = 0;
  if (args != NULL && args->type == J_ARR) {
    count = args->count;
    const char *list[TD_TML_EXTRA_ARGS_MAX];
    if (count <= TD_TML_EXTRA_ARGS_MAX) {
      int all_strings = 1;
      for (size_t i = 0; i < count; i++) {
        if (args->items[i].type != J_STR) {
          all_strings = 0;
          break;
        }
        list[i] = args->items[i].str;
      }
      if (all_strings) {
        ok = td_tml_extra_args_valid(count, list);
      }
    }
  }
  char body[128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"valid\":%s,\"count\":%zu}", ok ? "true" : "false",
            count);
  send_json(fd, 200, body);
  return TD_OK;
}

static int post_java_pick(int fd, const jval *root) {
  const jval *majors = jobj_get(root, "majors");
  unsigned list[TML_MAX_MAJORS];
  size_t count = 0;
  int ok = majors != NULL && majors->type == J_ARR;
  if (ok) {
    if (majors->count > TML_MAX_MAJORS) {
      send_error(fd, 400, "TOO_MANY");
      return TD_OK;
    }
    for (size_t i = 0; i < majors->count; i++) {
      if (majors->items[i].type != J_NUM || majors->items[i].num < 0) {
        ok = 0;
        break;
      }
      list[count++] = (unsigned)majors->items[i].num;
    }
  }
  char body[128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  if (!ok) {
    jb_printf(&j, "{\"valid\":false,\"index\":-1}");
  } else {
    long index = td_tml_java_pick(list, count);
    jb_printf(&j, "{\"valid\":%s,\"index\":%ld}", index >= 0 ? "true" : "false",
              index);
  }
  send_json(fd, 200, body);
  return TD_OK;
}

static int post_device_start(int fd, const jval *root) {
  double v = 0;
  int expires_in = 0;
  int interval = 0;
  if (jobj_num(root, "expiresIn", &v) == TD_OK) {
    expires_in = (int)v;
  }
  if (jobj_num(root, "interval", &v) == TD_OK) {
    interval = (int)v;
  }
  int out_expires = 0;
  int out_interval = 0;
  td_tml_device_start(expires_in, interval, &out_expires, &out_interval);
  char body[128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"expiresIn\":%d,\"interval\":%d}", out_expires,
            out_interval);
  send_json(fd, 200, body);
  return TD_OK;
}

static int post_device_poll(int fd, const jval *root) {
  const char *error = jobj_str(root, "error");
  double v = 0;
  int interval = 0;
  if (jobj_num(root, "interval", &v) == TD_OK) {
    interval = (int)v;
  }
  td_tml_device_status status = td_tml_device_poll(error, &interval);
  char body[160];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"status\":");
  jb_str(&j, td_tml_device_status_name(status));
  jb_printf(&j, ",\"interval\":%d}", interval);
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int is_get_route(const char *path) {
  return strcmp(path, "/api/health") == 0 || strcmp(path, "/api/limits") == 0 ||
         strcmp(path, "/api/instance-id") == 0 ||
         strcmp(path, "/api/instance-name") == 0 ||
         strcmp(path, "/api/memory") == 0 ||
         strcmp(path, "/api/memory-pair") == 0 ||
         strcmp(path, "/api/java") == 0 ||
         strcmp(path, "/api/modrinth-ref") == 0 ||
         strcmp(path, "/api/search-limit") == 0 ||
         strcmp(path, "/api/hash") == 0 ||
         strcmp(path, "/api/device-expired") == 0;
}

static int is_post_route(const char *path) {
  return strcmp(path, "/api/instance-meta") == 0 ||
         strcmp(path, "/api/extra-args") == 0 ||
         strcmp(path, "/api/java-pick") == 0 ||
         strcmp(path, "/api/device-start") == 0 ||
         strcmp(path, "/api/device-poll") == 0;
}

/* Dispatch order matters: classify the path first, then the verb. Doing it the
 * other way round turns "POST to a GET-only route" into a 404 and sends the
 * caller looking for an endpoint that exists. */
static int handle_request(const hreq *req, int fd) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TML_WEB_DIR");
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
    if (strcmp(req->path, "/api/instance-id") == 0) {
      return send_instance_id(fd, req);
    }
    if (strcmp(req->path, "/api/instance-name") == 0) {
      return send_instance_name(fd, req);
    }
    if (strcmp(req->path, "/api/memory") == 0) {
      return send_memory(fd, req);
    }
    if (strcmp(req->path, "/api/memory-pair") == 0) {
      return send_memory_pair(fd, req);
    }
    if (strcmp(req->path, "/api/java") == 0) {
      return send_java(fd, req);
    }
    if (strcmp(req->path, "/api/modrinth-ref") == 0) {
      return send_modrinth_ref(fd, req);
    }
    if (strcmp(req->path, "/api/search-limit") == 0) {
      return send_search_limit(fd, req);
    }
    if (strcmp(req->path, "/api/hash") == 0) {
      return send_hash(fd, req);
    }
    return send_device_expired(fd, req);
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
  if (strcmp(req->path, "/api/instance-meta") == 0) {
    (void)post_instance_meta(fd, &root);
  } else if (strcmp(req->path, "/api/extra-args") == 0) {
    (void)post_extra_args(fd, &root);
  } else if (strcmp(req->path, "/api/java-pick") == 0) {
    (void)post_java_pick(fd, &root);
  } else if (strcmp(req->path, "/api/device-start") == 0) {
    (void)post_device_start(fd, &root);
  } else {
    (void)post_device_poll(fd, &root);
  }
  jval_free(&root);
  return TD_OK;
}

int td_tml_http_open(unsigned port, unsigned *bound) {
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

int td_tml_http_run(int listen_fd) {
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
