/* td-tmt-http.c — TMT native loopback JSON API.
 *
 * Routes (spec §5):
 *   GET    /api/health
 *   GET    /api/config
 *   POST   /api/launch/terminal        {"cwd":"...","command":"..."}
 *   GET    /api/launch/claim
 *   POST   /api/terminal               {"cols":80,"rows":24,"cwd":"/","command":"..."}
 *   GET    /api/terminal
 *   GET    /api/terminal/<id>
 *   DELETE /api/terminal/<id>
 *   POST   /api/terminal/<id>/input    {"data":"<base64>"}
 *   POST   /api/terminal/<id>/resize   {"cols":100,"rows":40}
 *   GET    /api/terminal/<id>/stream   SSE: data is base64 output chunks,
 *                                      `id:` is the output byte offset, so
 *                                      Last-Event-ID / ?since= resumes it.
 */
#include "td-tmt.h"
#include "td-core.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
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
#define HTTP_MAX_BODY (1024 * 1024)

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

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
  char query[256];
  char *body;
  size_t body_len;
  unsigned long last_event_id;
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
        } else if (ci_equal(line, "Last-Event-ID")) {
          req->last_event_id = strtoul(value, NULL, 10);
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
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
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

static void send_empty(int fd, int status) {
  char head[256];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 %d %s\r\nContent-Length: 0\r\n"
                   "Connection: close\r\n\r\n",
                   status, reason_for(status));
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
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

/* --- JSON reader ---------------------------------------------------- */

static const char *js_ws(const char *p) {
  while (*p != '\0' && isspace((unsigned char)*p)) {
    p++;
  }
  return p;
}

static int js_string(const char **pp, char *out, size_t cap) {
  const char *p = *pp;
  if (*p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  size_t o = 0;
  while (*p != '\0' && *p != '"') {
    char c = *p;
    if (c == '\\') {
      p++;
      if (*p == '\0') {
        return TD_ERR_INVALID;
      }
      switch (*p) {
        case '"': c = '"'; break;
        case '\\': c = '\\'; break;
        case '/': c = '/'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'u':
          p += 4;
          c = '?';
          break;
        default:
          return TD_ERR_INVALID;
      }
    }
    p++;
    if (o + 1 < cap) {
      out[o++] = c;
    }
  }
  if (*p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  out[o] = '\0';
  *pp = p;
  return TD_OK;
}

static int js_int(const char **pp, long *out) {
  const char *p = *pp;
  int neg = 0;
  if (*p == '-') {
    neg = 1;
    p++;
  }
  if (!isdigit((unsigned char)*p)) {
    return TD_ERR_INVALID;
  }
  long value = 0;
  while (isdigit((unsigned char)*p)) {
    value = value * 10 + (*p - '0');
    p++;
  }
  *out = neg ? -value : value;
  *pp = p;
  return TD_OK;
}

static int js_skip(const char **pp) {
  const char *p = js_ws(*pp);
  if (*p == '"') {
    p++;
    while (*p != '\0') {
      if (*p == '\\' && p[1] != '\0') {
        p += 2;
        continue;
      }
      if (*p == '"') {
        p++;
        break;
      }
      p++;
    }
    *pp = p;
    return TD_OK;
  }
  int depth = 0;
  while (*p != '\0') {
    if (*p == '[' || *p == '{') {
      depth++;
    } else if (*p == ']' || *p == '}') {
      if (depth == 0) {
        break;
      }
      depth--;
      if (depth == 0) {
        p++;
        break;
      }
    } else if (*p == ',' && depth == 0) {
      break;
    }
    p++;
  }
  *pp = p;
  return TD_OK;
}

static int js_expect(const char **pp, char ch) {
  const char *p = js_ws(*pp);
  if (*p != ch) {
    return TD_ERR_INVALID;
  }
  *pp = p + 1;
  return TD_OK;
}

static int parse_object(const char *body,
                        int (*field)(const char *key, const char **value,
                                     void *ctx),
                        void *ctx) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  const char *p = js_ws(body);
  if (js_expect(&p, '{') != TD_OK) {
    return TD_ERR_INVALID;
  }
  p = js_ws(p);
  if (*p == '}') {
    return TD_OK;
  }
  for (;;) {
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK || js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    const char *value = js_ws(p);
    if (field(key, &value, ctx) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(value);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

typedef struct {
  int cols;
  int rows;
  int have_cols;
  int have_rows;
  char cwd[4096];
  char command[4096];
  int have_command;
} terminal_req;

static int terminal_field(const char *key, const char **value, void *ctx) {
  terminal_req *r = ctx;
  if (strcmp(key, "cols") == 0) {
    long v = 0;
    if (js_int(value, &v) != TD_OK) {
      return TD_ERR_INVALID;
    }
    r->cols = (int)v;
    r->have_cols = 1;
    return TD_OK;
  }
  if (strcmp(key, "rows") == 0) {
    long v = 0;
    if (js_int(value, &v) != TD_OK) {
      return TD_ERR_INVALID;
    }
    r->rows = (int)v;
    r->have_rows = 1;
    return TD_OK;
  }
  if (strcmp(key, "cwd") == 0) {
    return js_string(value, r->cwd, sizeof(r->cwd));
  }
  if (strcmp(key, "command") == 0) {
    int rc = js_string(value, r->command, sizeof(r->command));
    r->have_command = rc == TD_OK;
    return rc;
  }
  return js_skip(value);
}

typedef struct {
  char cwd[4096];
  char command[4096];
} launch_req;

static int launch_field(const char *key, const char **value, void *ctx) {
  launch_req *r = ctx;
  if (strcmp(key, "cwd") == 0) {
    return js_string(value, r->cwd, sizeof(r->cwd));
  }
  if (strcmp(key, "command") == 0) {
    return js_string(value, r->command, sizeof(r->command));
  }
  return js_skip(value);
}

typedef struct {
  long cols;
  long rows;
} size_req;

static int size_field(const char *key, const char **value, void *ctx) {
  size_req *r = ctx;
  if (strcmp(key, "cols") == 0) {
    return js_int(value, &r->cols);
  }
  if (strcmp(key, "rows") == 0) {
    return js_int(value, &r->rows);
  }
  return js_skip(value);
}

typedef struct {
  char data[HTTP_MAX_BODY];
  int have_data;
} input_req;

static int input_field(const char *key, const char **value, void *ctx) {
  input_req *r = ctx;
  if (strcmp(key, "data") == 0) {
    int rc = js_string(value, r->data, sizeof(r->data));
    r->have_data = rc == TD_OK;
    return rc;
  }
  return js_skip(value);
}

/* --- base64 --------------------------------------------------------- */

static int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

static int b64_decode(const char *in, unsigned char *out, size_t cap,
                      size_t *len_out) {
  size_t used = 0;
  int acc = 0;
  int bits = 0;
  for (const char *p = in; *p != '\0'; p++) {
    if (isspace((unsigned char)*p)) {
      continue;
    }
    if (*p == '=') {
      break;
    }
    int v = b64_value(*p);
    if (v < 0) {
      return TD_ERR_INVALID;
    }
    acc = (acc << 6) | v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (used >= cap) {
        return TD_ERR_NOMEM;
      }
      out[used++] = (unsigned char)((acc >> bits) & 0xFF);
    }
  }
  *len_out = used;
  return TD_OK;
}

/* Base64-encode in (length len) into out; returns the encoded length, or 0
 * when cap is too small. */
static size_t b64_encode(const unsigned char *in, size_t len, char *out,
                         size_t cap) {
  static const char table[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t need = ((len + 2) / 3) * 4;
  if (need + 1 > cap) {
    return 0;
  }
  size_t o = 0;
  for (size_t i = 0; i < len; i += 3) {
    size_t rem = len - i;
    unsigned v = (unsigned)in[i] << 16;
    if (rem > 1) {
      v |= (unsigned)in[i + 1] << 8;
    }
    if (rem > 2) {
      v |= in[i + 2];
    }
    out[o++] = table[(v >> 18) & 63];
    out[o++] = table[(v >> 12) & 63];
    out[o++] = rem > 1 ? table[(v >> 6) & 63] : '=';
    out[o++] = rem > 2 ? table[v & 63] : '=';
  }
  out[o] = '\0';
  return o;
}

/* --- responses ------------------------------------------------------ */

static void session_summary(jbuf *j, td_tmt_sessions *s, const char *id) {
  jb_printf(j, "{\"id\":");
  jb_str(j, id);
  jb_printf(j, ",\"cols\":%d,\"rows\":%d,\"pid\":%d,", td_tmt_sessions_cols(s, id),
            td_tmt_sessions_rows(s, id), td_tmt_sessions_pid(s, id));
  jb_printf(j, "\"alive\":%s}",
            td_tmt_sessions_fd(s, id) >= 0 ? "true" : "false");
}

/* Split /api/terminal/<id>[/<tail>]; returns 0 and fills id/tail. */
static int terminal_target(const char *path, char *id, size_t idcap,
                           char *tail, size_t tailcap) {
  const char *prefix = "/api/terminal/";
  size_t plen = strlen(prefix);
  if (strncmp(path, prefix, plen) != 0) {
    return TD_ERR_NOTFOUND;
  }
  const char *p = path + plen;
  const char *slash = strchr(p, '/');
  size_t idlen = slash != NULL ? (size_t)(slash - p) : strlen(p);
  if (idlen == 0 || idlen + 1 > idcap) {
    return TD_ERR_NOTFOUND;
  }
  memcpy(id, p, idlen);
  id[idlen] = '\0';
  snprintf(tail, tailcap, "%s", slash != NULL ? slash + 1 : "");
  return TD_OK;
}

/* --- SSE stream ------------------------------------------------------ */

#define SSE_IO_CHUNK 8192

/* Write every journal byte at/after *cursor as one SSE event:
 *   id: <end-sequence>\n data: <base64 bytes>\n\n
 * Returns 0 when the journal is drained (or -1 if the client vanished). */
static int stream_pending(td_tmt_sessions *s, const char *id,
                          unsigned long *cursor, int fd) {
  for (;;) {
    unsigned char chunk[SSE_IO_CHUNK];
    char encoded[(SSE_IO_CHUNK / 3 + 1) * 4 + 1];
    char event[sizeof(encoded) + 96];
    unsigned long next = *cursor;
    ssize_t n = td_tmt_sessions_output_at(s, id, *cursor, chunk, sizeof(chunk),
                                          &next);
    if (n <= 0) {
      return 0;
    }
    size_t elen = b64_encode(chunk, (size_t)n, encoded, sizeof(encoded));
    if (elen == 0) {
      return -1;
    }
    int evlen = snprintf(event, sizeof(event), "id: %lu\ndata: %s\n\n", next,
                         encoded);
    if (evlen < 0 || (size_t)evlen >= sizeof(event)) {
      return -1;
    }
    if (write_all(fd, event, (size_t)evlen) != TD_OK) {
      return -1; /* client disconnected */
    }
    *cursor = next;
  }
}

/* Serve GET /api/terminal/<id>/stream.  The HTTP loop owns the connection and
 * calls stream_tick(); handle_request only writes the SSE preamble and reports
 * that the caller must keep the fd open.  The id of each data event is the
 * absolute output byte offset after the chunk, so a reconnect can resume with
 * Last-Event-ID (or ?since=) and replay the journal from that byte. */

#define HTTP_STREAM_STARTED 1
#define HTTP_MAX_CONNS 32

typedef struct {
  int fd;
  char id[64];
  unsigned long cursor;
  uint64_t last_ping_ms;
} stream_conn;

static int send_stream_headers(int fd) {
  static const char head[] =
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/event-stream; charset=utf-8\r\n"
      "Cache-Control: no-store, no-transform\r\n"
      "Connection: close\r\n"
      "X-Accel-Buffering: no\r\n\r\n"
      "retry: 500\n\n";
  return write_all(fd, head, sizeof(head) - 1);
}

/* 0 = keep streaming, 1 = finished/closed, -1 = drop the connection. */
static int stream_tick(td_tmt_sessions *s, stream_conn *c, uint64_t now_ms) {
  td_tmt_sessions_pump(s);
  if (stream_pending(s, c->id, &c->cursor, c->fd) != 0) {
    return -1;
  }
  int exit_status = 0;
  int exited = td_tmt_sessions_poll_exit(s, c->id, &exit_status);
  if (exited < 0) {
    return -1;
  }
  if (exited == 1) {
    /* Last chance for bytes written just before the child died. */
    if (stream_pending(s, c->id, &c->cursor, c->fd) != 0) {
      return -1;
    }
    char event[160];
    int evlen = snprintf(event, sizeof(event),
                         "event: exit\ndata: {\"code\":%d,\"signal\":%s}\n\n",
                         exit_status, exit_status < 0 ? "true" : "null");
    if (evlen > 0 && (size_t)evlen < sizeof(event)) {
      (void)write_all(c->fd, event, (size_t)evlen);
    }
    return 1;
  }
  if (now_ms - c->last_ping_ms >= 1000) {
    if (write_all(c->fd, ": ping\n\n", 8) != TD_OK) {
      return -1;
    }
    c->last_ping_ms = now_ms;
  }
  return 0;
}

static int handle_request(td_tmt_sessions *s, const hreq *req, uint64_t now_ms,
                          int fd, unsigned long *stream_since) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TMT_WEB_DIR");
    if (web != NULL && td_http_static_serve(fd, web, req->path) == TD_OK) {
      return TD_OK;
    }
    send_error(fd, 404, "NOTFOUND");
    return TD_OK;
  }
  int is_delete = strcmp(req->method, "DELETE") == 0;
  char out[65536];
  jbuf j;
  jb_init(&j, out, sizeof(out));

  if (strcmp(req->path, "/api/health") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    jb_printf(&j, "{\"ok\":true,\"name\":\"tmt\",\"version\":\"%s\",",
              TD_MODULE_VERSION);
    jb_printf(&j, "\"pty\":true,\"sessions\":%d}",
              td_tmt_sessions_count(s));
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/config") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    jb_printf(&j,
              "{\"maxSessions\":%d,\"launchMax\":%d,\"launchTtlMs\":%u,"
              "\"cols\":[10,1000],\"rows\":[5,1000],\"scrollback\":%d}",
              TD_TMT_SESSION_MAX, TD_TMT_LAUNCH_MAX, TD_TMT_LAUNCH_TTL_MS,
              TD_TMT_HISTORY_MAX);
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/launch/terminal") == 0) {
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    launch_req lr;
    memset(&lr, 0, sizeof(lr));
    if (parse_object(req->body, launch_field, &lr) != TD_OK ||
        lr.command[0] == '\0') {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    char err[256];
    if (td_tmt_launch_push(s, lr.cwd, lr.command, now_ms, err,
                           sizeof(err)) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    send_json(fd, 202, "{\"queued\":true}");
    return TD_OK;
  }

  if (strcmp(req->path, "/api/launch/claim") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    char cwd[4096];
    char command[4096];
    if (td_tmt_launch_claim(s, now_ms, cwd, sizeof(cwd), command,
                            sizeof(command)) != TD_OK) {
      send_empty(fd, 204);
      return TD_OK;
    }
    jb_printf(&j, "{\"cwd\":");
    jb_str(&j, cwd);
    jb_printf(&j, ",\"command\":");
    jb_str(&j, command);
    jb_printf(&j, "}");
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/terminal") == 0) {
    if (is_get) {
      int count = td_tmt_sessions_count(s);
      jb_printf(&j, "{\"sessions\":[");
      for (int i = 0; i < count; i++) {
        const char *id = td_tmt_sessions_id_at(s, i);
        if (id == NULL) {
          continue;
        }
        if (i > 0) {
          jb_printf(&j, ",");
        }
        session_summary(&j, s, id);
      }
      jb_printf(&j, "]}");
      send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
      return TD_OK;
    }
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    terminal_req tr;
    memset(&tr, 0, sizeof(tr));
    tr.cols = 80;
    tr.rows = 24;
    if (parse_object(req->body, terminal_field, &tr) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    char command[4096];
    snprintf(command, sizeof(command), "%s",
             tr.have_command && tr.command[0] != '\0' ? tr.command : "exec /bin/sh");
    char *argv[] = {"/bin/sh", "-c", command, NULL};
    char id[32];
    char err[256];
    int rc = td_tmt_sessions_spawn(s, tr.cwd[0] != '\0' ? tr.cwd : NULL, argv,
                                   tr.cols, tr.rows, id, sizeof(id), err,
                                   sizeof(err));
    if (rc != TD_OK) {
      send_error(fd, rc == TD_ERR_BUSY ? 409 : 400,
                 rc == TD_ERR_BUSY ? "LIMIT" : "INVALID");
      return TD_OK;
    }
    jb_init(&j, out, sizeof(out));
    session_summary(&j, s, id);
    send_json(fd, 201, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
    return TD_OK;
  }

  char id[64];
  char tail[64];
  if (terminal_target(req->path, id, sizeof(id), tail, sizeof(tail)) == TD_OK) {
    if (td_tmt_sessions_find(s, id) != TD_OK) {
      send_error(fd, 404, "NOTFOUND");
      return TD_OK;
    }
    if (tail[0] == '\0') {
      if (is_get) {
        jb_init(&j, out, sizeof(out));
        session_summary(&j, s, id);
        send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
        return TD_OK;
      }
      if (is_delete) {
        td_tmt_sessions_close(s, id);
        char body[128];
        jbuf del;
        jb_init(&del, body, sizeof(body));
        jb_printf(&del, "{\"closed\":");
        jb_str(&del, id);
        jb_printf(&del, "}");
        send_json(fd, 200, del.failed ? "{\"error\":\"INTERNAL\"}" : body);
        return TD_OK;
      }
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    if (strcmp(tail, "input") == 0) {
      if (!is_post) {
        send_error(fd, 405, "METHOD");
        return TD_OK;
      }
      input_req ir;
      memset(&ir, 0, sizeof(ir));
      if (parse_object(req->body, input_field, &ir) != TD_OK ||
          !ir.have_data) {
        send_error(fd, 400, "INVALID");
        return TD_OK;
      }
      unsigned char decoded[HTTP_MAX_BODY];
      size_t decoded_len = 0;
      if (b64_decode(ir.data, decoded, sizeof(decoded), &decoded_len) != TD_OK) {
        send_error(fd, 400, "INVALID");
        return TD_OK;
      }
      ssize_t w = td_tmt_sessions_write(s, id, decoded, decoded_len);
      if (w < 0) {
        send_error(fd, 400, "WRITE_FAILED");
        return TD_OK;
      }
      jb_init(&j, out, sizeof(out));
      jb_printf(&j, "{\"written\":%zd}", w);
      send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
      return TD_OK;
    }
    if (strcmp(tail, "resize") == 0) {
      if (!is_post) {
        send_error(fd, 405, "METHOD");
        return TD_OK;
      }
      size_req sr;
      memset(&sr, 0, sizeof(sr));
      if (parse_object(req->body, size_field, &sr) != TD_OK) {
        send_error(fd, 400, "INVALID");
        return TD_OK;
      }
      int rc = td_tmt_sessions_resize(s, id, (int)sr.cols, (int)sr.rows);
      if (rc != TD_OK) {
        send_error(fd, 400, "INVALID");
        return TD_OK;
      }
      jb_init(&j, out, sizeof(out));
      jb_printf(&j, "{\"id\":");
      jb_str(&j, id);
      jb_printf(&j, ",\"cols\":%d,\"rows\":%d}",
                td_tmt_sessions_cols(s, id), td_tmt_sessions_rows(s, id));
      send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
      return TD_OK;
    }
    if (strcmp(tail, "stream") == 0) {
      if (!is_get) {
        send_error(fd, 405, "METHOD");
        return TD_OK;
      }
      unsigned long since = req->last_event_id;
      if (strncmp(req->query, "since=", 6) == 0) {
        since = strtoul(req->query + 6, NULL, 10);
      }
      if (send_stream_headers(fd) != TD_OK) {
        return TD_OK;
      }
      if (stream_since != NULL) {
        *stream_since = since;
      }
      return HTTP_STREAM_STARTED;
    }
    send_error(fd, 404, "NOTFOUND");
    return TD_OK;
  }

  send_error(fd, 404, "NOTFOUND");
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* Server                                                             */

int td_tmt_http_open(unsigned port, unsigned *bound) {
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

static uint64_t mono_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (uint64_t)tv.tv_sec * 1000u + (uint64_t)(tv.tv_usec / 1000);
}

static void stream_conn_close(stream_conn *c) {
  if (c->fd >= 0) {
    close(c->fd);
  }
  memset(c, 0, sizeof(*c));
  c->fd = -1;
}

/* Multiplexed accept/stream loop: one poll() covers the listen socket and every
 * open SSE stream, and stream ticks interleave with normal requests, so a
 * client can POST input/resize (or open another terminal) while a stream is
 * open.  Requests are still one per connection. */
int td_tmt_http_run(int listen_fd, td_tmt_sessions *s) {
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);

  stream_conn conns[HTTP_MAX_CONNS];
  for (int i = 0; i < HTTP_MAX_CONNS; i++) {
    conns[i].fd = -1;
  }

  while (!g_stop) {
    struct pollfd pfds[1 + HTTP_MAX_CONNS];
    int map[1 + HTTP_MAX_CONNS];
    pfds[0].fd = listen_fd;
    pfds[0].events = POLLIN;
    pfds[0].revents = 0;
    int n = 1;
    int active = 0;
    for (int i = 0; i < HTTP_MAX_CONNS; i++) {
      if (conns[i].fd < 0) {
        continue;
      }
      pfds[n].fd = conns[i].fd;
      pfds[n].events = POLLIN;
      pfds[n].revents = 0;
      map[n] = i;
      n++;
      active++;
    }
    int timeout = active > 0 ? 50 : -1;
    int rc = poll(pfds, (nfds_t)n, timeout);
    if (rc < 0) {
      if (errno == EINTR) {
        continue;
      }
      return TD_ERR_IO;
    }

    if ((pfds[0].revents & POLLIN) != 0) {
      int fd = accept(listen_fd, NULL, NULL);
      if (fd >= 0) {
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        struct timeval tv;
        tv.tv_sec = 5;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        hreq req;
        int rr = read_request(fd, &req);
        if (rr == TD_OK) {
          unsigned long since = 0;
          int hr = handle_request(s, &req, mono_ms(), fd, &since);
          if (hr == HTTP_STREAM_STARTED) {
            char id[64];
            char tail[64];
            if (terminal_target(req.path, id, sizeof(id), tail, sizeof(tail)) ==
                TD_OK) {
              stream_conn *slot = NULL;
              for (int i = 0; i < HTTP_MAX_CONNS; i++) {
                if (conns[i].fd < 0) {
                  slot = &conns[i];
                  break;
                }
              }
              if (slot != NULL) {
                slot->fd = fd;
                snprintf(slot->id, sizeof(slot->id), "%s", id);
                slot->cursor = since;
                slot->last_ping_ms = mono_ms();
                fd = -1; /* owned by the stream slot now */
              }
            }
          }
          free(req.body);
        }
        if (fd >= 0) {
          close(fd);
        }
      }
    }

    if (rc > 0) {
      for (int j = 1; j < n; j++) {
        stream_conn *c = &conns[map[j]];
        if (c->fd < 0) {
          continue;
        }
        if ((pfds[j].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
          stream_conn_close(c);
          continue;
        }
        if ((pfds[j].revents & POLLIN) != 0) {
          char junk[64];
          ssize_t r = recv(c->fd, junk, sizeof(junk), MSG_DONTWAIT);
          if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
                         errno != EINTR)) {
            stream_conn_close(c);
          }
        }
      }
    }

    uint64_t now = mono_ms();
    for (int i = 0; i < HTTP_MAX_CONNS; i++) {
      if (conns[i].fd >= 0 && stream_tick(s, &conns[i], now) != 0) {
        stream_conn_close(&conns[i]);
      }
    }
  }

  for (int i = 0; i < HTTP_MAX_CONNS; i++) {
    if (conns[i].fd >= 0) {
      stream_conn_close(&conns[i]);
    }
  }
  return TD_OK;
}
