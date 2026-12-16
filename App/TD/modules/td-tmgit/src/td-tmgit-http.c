/* td-tmgit-http.c — TMGit JSON HTTP API (loopback only).
 *
 * Routes:
 *   GET  /, /index.html, /assets/app.css, /assets/app.js   embedded UI
 *   GET  /api/health
 *   GET  /api/repos
 *   POST /api/repos                     {"name":"demo"}
 *   GET  /api/repos/<name>
 *   GET  /api/repos/<name>/history?limit=50&skip=0
 *   GET  /api/repos/<name>/files
 *   POST /api/repos/<name>/upload       {"message":"...","files":[{"path":"a.txt","content":"..."}]}
 *
 * POSTs require `X-TMGit-Request: 1`; the Host header must be loopback and a
 * present Origin must match the request host.
 */
#include "td-tmgit.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define HTTP_MAX_HEADER (16 * 1024)
#define HTTP_MAX_BODY (1024 * 1024)
#define HTTP_MAX_FILES 64

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

/* --- small JSON writer -------------------------------------------- */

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

/* --- request parsing ---------------------------------------------- */

typedef struct {
  char method[8];
  char path[1024];
  char query[512];
  char host[256];
  char origin[256];
  char ctype[256];
  int has_api_header;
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
    if (end == line) {
      line = end + 2; /* blank line: the body starts here */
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
        if (ci_equal(line, "Host")) {
          snprintf(req->host, sizeof(req->host), "%.*s",
                 (int)(sizeof(req->host) - 1), value);
        } else if (ci_equal(line, "Origin")) {
          snprintf(req->origin, sizeof(req->origin), "%.*s",
                   (int)(sizeof(req->origin) - 1), value);
        } else if (ci_equal(line, "X-TMGit-Request")) {
          req->has_api_header = strcmp(value, "1") == 0;
        } else if (ci_equal(line, "Content-Type")) {
          snprintf(req->ctype, sizeof(req->ctype), "%.*s",
                   (int)(sizeof(req->ctype) - 1), value);
        } else if (ci_equal(line, "Content-Length")) {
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

static const char *status_reason(int status) {
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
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
                   status, status_reason(status), len);
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
  (void)write_all(fd, json, len);
}

static void send_error(int fd, int status, const char *code) {
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"error\":");
  jb_str(&j, code);
  jb_printf(&j, "}");
  send_json(fd, status, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

/* --- tiny JSON reader --------------------------------------------- */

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
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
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

/* --- multipart / releases helpers ---------------------------------- */

static void send_bytes(int fd, int status, const char *ctype, const char *data,
                       size_t len) {
  char head[512];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 %d %s\r\nContent-Type: %s\r\n"
                   "Content-Length: %zu\r\nCache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                   status, status_reason(status), ctype, len);
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
  (void)write_all(fd, data, len);
}

/* Embedded UI page/asset. HTML gets a strict same-origin CSP; nothing here
 * is user data, so no escaping is involved. */
static void send_page(int fd, const char *ctype, const char *body, int html) {
  static const char csp[] =
      "Content-Security-Policy: default-src 'none'; style-src 'self'; "
      "script-src 'self'; connect-src 'self'; img-src 'self' data:; "
      "base-uri 'none'; form-action 'self'; frame-ancestors 'none'\r\n";
  char head[1024];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                   "Content-Length: %zu\r\nCache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Referrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\n"
                   "%sConnection: close\r\n\r\n",
                   ctype, strlen(body), html ? csp : "");
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
  (void)write_all(fd, body, strlen(body));
}

static const char *find_bytes(const char *hay, size_t hlen, const char *needle,
                              size_t nlen, size_t from) {
  if (nlen == 0 || hlen < nlen) {
    return NULL;
  }
  for (size_t i = from; i + nlen <= hlen; i++) {
    if (memcmp(hay + i, needle, nlen) == 0) {
      return hay + i;
    }
  }
  return NULL;
}

static int header_value(const char *headers, size_t len, const char *name,
                        char *out, size_t cap) {
  const char *p = headers;
  const char *end = headers + len;
  size_t nlen = strlen(name);
  while (p < end) {
    const char *eol = find_bytes(p, (size_t)(end - p), "\r\n", 2, 0);
    size_t line_len = eol != NULL ? (size_t)(eol - p) : (size_t)(end - p);
    if (line_len > nlen && strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
      const char *v = p + nlen + 1;
      while (v < p + line_len && (*v == ' ' || *v == '\t')) {
        v++;
      }
      size_t vlen = (size_t)(p + line_len - v);
      if (vlen >= cap) {
        vlen = cap - 1;
      }
      memcpy(out, v, vlen);
      out[vlen] = '\0';
      return TD_OK;
    }
    if (eol == NULL) {
      break;
    }
    p = eol + 2;
  }
  return TD_ERR_NOTFOUND;
}

/* Extract name/filename from a Content-Disposition header. */
static void parse_disposition(const char *raw, char *name, size_t ncap,
                              char *fname, size_t fcap) {
  name[0] = '\0';
  fname[0] = '\0';
  const char *p = raw;
  while (*p != '\0') {
    if (strncasecmp(p, "name=\"", 6) == 0) {
      p += 6;
      size_t o = 0;
      while (*p != '\0' && *p != '"' && o + 1 < ncap) {
        name[o++] = *p++;
      }
      name[o] = '\0';
      continue;
    }
    if (strncasecmp(p, "filename=\"", 10) == 0) {
      p += 10;
      size_t o = 0;
      while (*p != '\0' && *p != '"' && o + 1 < fcap) {
        fname[o++] = *p++;
      }
      fname[o] = '\0';
      continue;
    }
    p++;
  }
}

typedef struct {
  char path[TD_TMGIT_PATH_MAX];
  const char *data;
  size_t len;
} mp_file;

typedef struct {
  mp_file files[64];
  size_t count;
  char message[1024];
  int has_message;
  char filename[256];
} mp_form;

static int multipart_boundary(const char *content_type, char *out, size_t cap) {
  if (content_type == NULL ||
      strncasecmp(content_type, "multipart/form-data", 19) != 0) {
    return TD_ERR_INVALID;
  }
  const char *p = strstr(content_type, "boundary=");
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  p += 9;
  size_t o = 0;
  if (*p == '"') {
    p++;
    while (*p != '\0' && *p != '"' && o + 1 < cap) {
      out[o++] = *p++;
    }
  } else {
    while (*p != '\0' && *p != ';' && *p != ' ' && o + 1 < cap) {
      out[o++] = *p++;
    }
  }
  out[o] = '\0';
  return o > 0 ? TD_OK : TD_ERR_INVALID;
}

/* Parse multipart/form-data. `want_path` selects upload semantics (path field
 * before each file); otherwise the part filename is used (release assets). */
static int parse_multipart(const char *body, size_t len,
                           const char *content_type, int want_path,
                           mp_form *form, char *err, size_t errcap) {
  (void)err;
  (void)errcap;
  memset(form, 0, sizeof(*form));
  char boundary[128];
  if (multipart_boundary(content_type, boundary, sizeof(boundary)) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char marker[160];
  int mlen = snprintf(marker, sizeof(marker), "--%s", boundary);
  if (mlen < 0 || (size_t)mlen >= sizeof(marker)) {
    return TD_ERR_INVALID;
  }
  size_t marker_len = (size_t)mlen;
  const char *first = find_bytes(body, len, marker, marker_len, 0);
  if (first == NULL) {
    return TD_ERR_INVALID;
  }
  size_t pos = (size_t)(first - body) + marker_len;
  if (pos + 2 <= len && body[pos] == '-' && body[pos + 1] == '-') {
    return TD_ERR_INVALID;
  }
  if (pos + 2 > len || body[pos] != '\r' || body[pos + 1] != '\n') {
    return TD_ERR_INVALID;
  }
  pos += 2;
  char pending_path[TD_TMGIT_PATH_MAX];
  pending_path[0] = '\0';
  size_t total = 0;
  for (;;) {
    const char *hdr_end =
        find_bytes(body, len, "\r\n\r\n", 4, pos);
    if (hdr_end == NULL) {
      return TD_ERR_INVALID;
    }
    size_t hdr_start = pos;
    size_t hdr_len = (size_t)(hdr_end - (body + pos));
    const char *content = hdr_end + 4;
    char marker2[168];
    snprintf(marker2, sizeof(marker2), "\r\n%s", marker);
    const char *next =
        find_bytes(body, len, marker2, strlen(marker2),
                   (size_t)(content - body));
    if (next == NULL) {
      return TD_ERR_INVALID;
    }
    size_t content_len = (size_t)(next - content);
    char disp[512];
    if (header_value(body + hdr_start, hdr_len, "Content-Disposition", disp,
                     sizeof(disp)) != TD_OK) {
      return TD_ERR_INVALID;
    }
    char name[64];
    char fname[256];
    parse_disposition(disp, name, sizeof(name), fname, sizeof(fname));
    if (fname[0] == '\0') {
      if (strcmp(name, "message") == 0 && !form->has_message) {
        size_t n = content_len < sizeof(form->message) - 1
                       ? content_len
                       : sizeof(form->message) - 1;
        memcpy(form->message, content, n);
        form->message[n] = '\0';
        form->has_message = 1;
      } else if (want_path && strcmp(name, "path") == 0) {
        size_t n = content_len < sizeof(pending_path) - 1
                       ? content_len
                       : sizeof(pending_path) - 1;
        memcpy(pending_path, content, n);
        pending_path[n] = '\0';
        if (td_tmgit_validate_path(pending_path) != TD_OK) {
          return TD_ERR_INVALID;
        }
      } else if (want_path) {
        return TD_ERR_INVALID;
      }
    } else {
      if (form->count >= 64) {
        return TD_ERR_INVALID;
      }
      mp_file *f = &form->files[form->count];
      if (want_path) {
        if (pending_path[0] == '\0') {
          return TD_ERR_INVALID;
        }
        snprintf(f->path, sizeof(f->path), "%s", pending_path);
        pending_path[0] = '\0';
      } else {
        snprintf(f->path, sizeof(f->path), "%s", fname);
        snprintf(form->filename, sizeof(form->filename), "%s", fname);
      }
      f->data = content;
      f->len = content_len;
      total += content_len;
      if (total > 512ull * 1024ull * 1024ull) {
        return TD_ERR_INVALID;
      }
      form->count++;
    }
    pos = (size_t)(next - body) + strlen(marker2);
    if (pos + 2 <= len && body[pos] == '-' && body[pos + 1] == '-') {
      break;
    }
    if (pos + 2 > len || body[pos] != '\r' || body[pos + 1] != '\n') {
      return TD_ERR_INVALID;
    }
    pos += 2;
  }
  return form->count > 0 ? TD_OK : TD_ERR_INVALID;
}

static int repo_dir_for(const char *data_dir, const char *name, char *out,
                        size_t cap) {
  char root[TD_TMGIT_PATH_MAX];
  snprintf(root, sizeof(root), "%s/repos", data_dir);
  if (td_tmgit_resolve_repo(root, name, out, cap) != TD_OK) {
    return TD_ERR_INVALID;
  }
  return td_tmgit_is_repo(out) ? TD_OK : TD_ERR_NOTFOUND;
}

static void tag_key(const char *tag, char *out, size_t cap) {
  size_t o = 0;
  for (const unsigned char *p = (const unsigned char *)tag; *p != '\0'; p++) {
    if (o + 3 > cap) {
      break;
    }
    int n = snprintf(out + o, cap - o, "%02x", (unsigned)*p);
    if (n < 0) {
      break;
    }
    o += (size_t)n;
  }
  out[o] = '\0';
}

static int validate_tag(const char *raw, char *out, size_t cap) {
  if (raw == NULL) {
    return TD_ERR_INVALID;
  }
  const char *p = raw;
  while (*p == ' ' || *p == '\t') {
    p++;
  }
  size_t n = strlen(p);
  while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) {
    n--;
  }
  if (n == 0 || n > 64 || n >= cap) {
    return TD_ERR_INVALID;
  }
  if (!(isalnum((unsigned char)p[0]))) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 1; i < n; i++) {
    char c = p[i];
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' ||
          c == '/')) {
      return TD_ERR_INVALID;
    }
  }
  if (p[n - 1] == '.' || p[n - 1] == '/') {
    return TD_ERR_INVALID;
  }
  if (n >= 5 && memcmp(p + n - 5, ".lock", 5) == 0) {
    return TD_ERR_INVALID;
  }
  if (strstr(p, "..") != NULL || strstr(p, "//") != NULL) {
    return TD_ERR_INVALID;
  }
  memcpy(out, p, n);
  out[n] = '\0';
  return TD_OK;
}

typedef struct {
  char filename[256];
  unsigned long long size;
} rel_asset;

typedef struct {
  int exists;
  char tag[65];
  char title[256];
  char notes[2048];
  char commit[65];
  int prerelease;
  rel_asset assets[64];
  size_t asset_count;
} rel_meta;

static int write_text_atomic(const char *path, const char *data) {
  char temp[4096];
  int n = snprintf(temp, sizeof(temp), "%s.%ld.tmp", path, (long)getpid());
  if (n < 0 || (size_t)n >= sizeof(temp)) {
    return TD_ERR_INVALID;
  }
  FILE *f = fopen(temp, "wb");
  if (f == NULL) {
    return TD_ERR_IO;
  }
  size_t len = strlen(data);
  int failed = fwrite(data, 1, len, f) != len;
  failed |= fclose(f) != 0;
  if (failed) {
    remove(temp);
    return TD_ERR_IO;
  }
  if (rename(temp, path) != 0) {
    remove(temp);
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int mkdir_p(const char *path) {
  char buf[4096];
  size_t n = strlen(path);
  if (n == 0 || n >= sizeof(buf)) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, path, n + 1);
  for (size_t i = 1; i <= n; i++) {
    if (i != n && buf[i] != '/') {
      continue;
    }
    char c = buf[i];
    buf[i] = '\0';
    mkdir(buf, 0755);
    buf[i] = c;
  }
  return TD_OK;
}

static void remove_tree_local(const char *path) {
  DIR *d = opendir(path);
  if (d == NULL) {
    remove(path);
    return;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    char child[4096];
    if (snprintf(child, sizeof(child), "%s/%s", path, ent->d_name) < 0) {
      continue;
    }
    struct stat st;
    if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
      remove_tree_local(child);
    } else {
      remove(child);
    }
  }
  closedir(d);
  rmdir(path);
}

static void meta_path(const char *repo, const char *tag, char *out,
                      size_t cap) {
  char key[256];
  tag_key(tag, key, sizeof(key));
  snprintf(out, cap, "%s/.git/tmgit-releases/meta/%s.json", repo, key);
}

static void assets_dir(const char *repo, const char *tag, char *out,
                       size_t cap) {
  char key[256];
  tag_key(tag, key, sizeof(key));
  snprintf(out, cap, "%s/.git/tmgit-releases/assets/%s", repo, key);
}

static void read_meta(const char *repo, const char *tag, rel_meta *meta) {
  memset(meta, 0, sizeof(*meta));
  snprintf(meta->tag, sizeof(meta->tag), "%s", tag);
  snprintf(meta->title, sizeof(meta->title), "%s", tag);
  char path[4096];
  meta_path(repo, tag, path, sizeof(path));
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return;
  }
  static char text[1024 * 1024];
  size_t n = fread(text, 1, sizeof(text) - 1, f);
  fclose(f);
  text[n] = '\0';
  const char *p = js_ws(text);
  if (*p != '{') {
    return;
  }
  meta->exists = 1;
  p++;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      break;
    }
    p = js_ws(p);
    if (strcmp(key, "assets") == 0 && *p == '[') {
      p++;
      for (;;) {
        p = js_ws(p);
        if (*p == ']') {
          p++;
          break;
        }
        if (*p != '{' || meta->asset_count >= 64) {
          return;
        }
        p++;
        rel_asset *a = &meta->assets[meta->asset_count];
        for (;;) {
          p = js_ws(p);
          if (*p == '}') {
            p++;
            break;
          }
          char fkey[64];
          if (js_string(&p, fkey, sizeof(fkey)) != TD_OK ||
              js_expect(&p, ':') != TD_OK) {
            return;
          }
          p = js_ws(p);
          if (*p == '"') {
            char val[256];
            if (js_string(&p, val, sizeof(val)) != TD_OK) {
              return;
            }
            if (strcmp(fkey, "filename") == 0) {
              snprintf(a->filename, sizeof(a->filename), "%s", val);
            } else {
              (void)js_skip(&p);
            }
          } else {
            if (strcmp(fkey, "size") == 0) {
              a->size = strtoull(p, NULL, 10);
            }
            (void)js_skip(&p);
          }
          p = js_ws(p);
          if (*p == ',') {
            p++;
          }
        }
        if (a->filename[0] != '\0') {
          meta->asset_count++;
        }
        p = js_ws(p);
        if (*p == ',') {
          p++;
        }
      }
    } else if (*p == '"') {
      char val[2048];
      if (js_string(&p, val, sizeof(val)) != TD_OK) {
        break;
      }
      if (strcmp(key, "title") == 0) {
        snprintf(meta->title, sizeof(meta->title), "%.*s",
                 (int)(sizeof(meta->title) - 1), val);
      } else if (strcmp(key, "notes") == 0) {
        snprintf(meta->notes, sizeof(meta->notes), "%.*s",
                 (int)(sizeof(meta->notes) - 1), val);
      } else if (strcmp(key, "commit") == 0) {
        snprintf(meta->commit, sizeof(meta->commit), "%.*s",
                 (int)(sizeof(meta->commit) - 1), val);
      }
    } else if (strcmp(key, "prerelease") == 0) {
      meta->prerelease = (*p == 't');
      (void)js_skip(&p);
    } else {
      (void)js_skip(&p);
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return;
  }
}

static int write_meta(const char *repo, const rel_meta *meta) {
  char path[4096];
  char dir[4096];
  meta_path(repo, meta->tag, path, sizeof(path));
  snprintf(dir, sizeof(dir), "%s", path);
  char *slash = strrchr(dir, '/');
  if (slash != NULL) {
    *slash = '\0';
    mkdir_p(dir);
  }
  static char buf[64 * 1024];
  jbuf j;
  jb_init(&j, buf, sizeof(buf));
  jb_printf(&j, "{\"tag\":");
  jb_str(&j, meta->tag);
  jb_printf(&j, ",\"title\":");
  jb_str(&j, meta->title);
  jb_printf(&j, ",\"notes\":");
  jb_str(&j, meta->notes);
  jb_printf(&j, ",\"commit\":");
  jb_str(&j, meta->commit);
  jb_printf(&j, ",\"prerelease\":%s,\"assets\":[",
            meta->prerelease ? "true" : "false");
  for (size_t i = 0; i < meta->asset_count; i++) {
    if (i > 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"filename\":");
    jb_str(&j, meta->assets[i].filename);
    jb_printf(&j, ",\"size\":%llu}", meta->assets[i].size);
  }
  jb_printf(&j, "]}");
  if (j.failed) {
    return TD_ERR_NOMEM;
  }
  return write_text_atomic(path, buf);
}

static int tag_exists(const char *repo, const char *tag) {
  td_tmgit_argv args;
  char rev[256];
  snprintf(rev, sizeof(rev), "refs/tags/%s", tag);
  if (td_tmgit_args_rev_parse(&args, rev) != TD_OK) {
    return 0;
  }
  char out[256];
  int code = -1;
  if (td_tmgit_run_git(repo, &args, NULL, out, sizeof(out), NULL, 0, &code,
                       NULL) != TD_OK) {
    return 0;
  }
  return code == 0;
}

/* --- route helpers ------------------------------------------------- */

typedef struct {
  char path[TD_TMGIT_PATH_MAX];
  char *content;
  size_t len;
} up_file;

typedef struct {
  char name[TD_TMGIT_NAME_MAX + 1];
  char message[1024];
  int has_message;
  up_file files[HTTP_MAX_FILES];
  size_t count;
} upload_req;

static void free_upload(upload_req *up) {
  for (size_t i = 0; i < up->count; i++) {
    free(up->files[i].content);
    up->files[i].content = NULL;
  }
  up->count = 0;
}

static int parse_create(const char *body, char *name, size_t cap) {
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      p++;
      break;
    }
    char key[64];
    int rc = js_string(&p, key, sizeof(key));
    if (rc != TD_OK) {
      return rc;
    }
    if (js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "name") == 0 && *p == '"') {
      rc = js_string(&p, name, cap);
      if (rc != TD_OK) {
        return rc;
      }
      found = 1;
    } else {
      rc = js_skip(&p);
      if (rc != TD_OK) {
        return rc;
      }
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      p++;
      break;
    }
    return TD_ERR_INVALID;
  }
  return found && js_ws(p)[0] == '\0' ? TD_OK : TD_ERR_INVALID;
}

static int parse_upload(const char *body, upload_req *up) {
  memset(up, 0, sizeof(*up));
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      p++;
      break;
    }
    char key[64];
    int rc = js_string(&p, key, sizeof(key));
    if (rc != TD_OK) {
      return rc;
    }
    if (js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "message") == 0 && *p == '"') {
      rc = js_string(&p, up->message, sizeof(up->message));
      if (rc != TD_OK) {
        return rc;
      }
      up->has_message = 1;
    } else if (strcmp(key, "files") == 0 && *p == '[') {
      p++;
      for (;;) {
        p = js_ws(p);
        if (*p == ']') {
          p++;
          break;
        }
        if (*p != '{' || up->count >= HTTP_MAX_FILES) {
          return TD_ERR_INVALID;
        }
        p++;
        up_file *f = &up->files[up->count];
        f->path[0] = '\0';
        f->content = NULL;
        f->len = 0;
        for (;;) {
          p = js_ws(p);
          if (*p == '}') {
            p++;
            break;
          }
          char fkey[64];
          rc = js_string(&p, fkey, sizeof(fkey));
          if (rc != TD_OK) {
            free_upload(up);
            return rc;
          }
          if (js_expect(&p, ':') != TD_OK) {
            free_upload(up);
            return TD_ERR_INVALID;
          }
          p = js_ws(p);
          if (strcmp(fkey, "path") == 0 && *p == '"') {
            rc = js_string(&p, f->path, sizeof(f->path));
            if (rc != TD_OK) {
              free_upload(up);
              return rc;
            }
          } else if (strcmp(fkey, "content") == 0 && *p == '"') {
            size_t cap = strlen(p) + 1;
            free(f->content);
            f->content = malloc(cap);
            if (f->content == NULL) {
              free_upload(up);
              return TD_ERR_NOMEM;
            }
            rc = js_string(&p, f->content, cap);
            if (rc != TD_OK) {
              free_upload(up);
              return rc;
            }
            f->len = strlen(f->content);
          } else {
            rc = js_skip(&p);
            if (rc != TD_OK) {
              free_upload(up);
              return rc;
            }
          }
          p = js_ws(p);
          if (*p == ',') {
            p++;
            continue;
          }
          if (*p == '}') {
            p++;
            break;
          }
          free_upload(up);
          return TD_ERR_INVALID;
        }
        up->count++;
        p = js_ws(p);
        if (*p == ',') {
          p++;
          continue;
        }
        if (*p == ']') {
          p++;
          break;
        }
        free_upload(up);
        return TD_ERR_INVALID;
      }
    } else {
      rc = js_skip(&p);
      if (rc != TD_OK) {
        return rc;
      }
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      p++;
      break;
    }
    return TD_ERR_INVALID;
  }
  return js_ws(p)[0] == '\0' ? TD_OK : TD_ERR_INVALID;
}

static int query_value(const char *query, const char *key, char *out,
                      size_t cap) {
  size_t klen = strlen(key);
  const char *p = query;
  while (*p != '\0') {
    const char *end = strchr(p, '&');
    size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
    if (len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
      size_t vlen = len - klen - 1;
      if (vlen >= cap) {
        vlen = cap - 1;
      }
      memcpy(out, p + klen + 1, vlen);
      out[vlen] = '\0';
      return TD_OK;
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return TD_ERR_NOTFOUND;
}

/* Binary download with an attachment filename. */
static void send_attachment(int fd, const char *ctype, const char *filename,
                            const char *data, size_t len) {
  char head[768];
  char ascii[300];
  size_t o = 0;
  for (const char *p = filename; *p != '\0' && o + 1 < sizeof(ascii); p++) {
    unsigned char c = (unsigned char)*p;
    ascii[o++] = (c < 0x20 || c > 0x7e || c == '"' || c == '\\') ? '_' : (char)c;
  }
  ascii[o] = '\0';
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                   "Content-Disposition: attachment; filename=\"%s\"\r\n"
                   "Content-Length: %zu\r\nCache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                   ctype, ascii, len);
  if (n > 0 && (size_t)n < sizeof(head)) {
    (void)write_all(fd, head, (size_t)n);
  }
  (void)write_all(fd, data, len);
}

static void append_summary(jbuf *j, const td_tmgit_repo *s) {
  jb_printf(j, "{\"name\":");
  jb_str(j, s->name);
  jb_printf(j, ",\"commitCount\":%u,\"lastCommit\":", s->commits);
  if (!s->has_last) {
    jb_printf(j, "null}");
    return;
  }
  jb_printf(j, "{\"hash\":");
  jb_str(j, s->hash);
  jb_printf(j, ",\"shortHash\":");
  jb_str(j, s->short_hash);
  jb_printf(j, ",\"subject\":");
  jb_str(j, s->subject);
  jb_printf(j, ",\"date\":");
  jb_str(j, s->date);
  jb_printf(j, "}}");
}

static int host_allowed(const char *host) {
  if (host == NULL || host[0] == '\0') {
    return 0;
  }
  char name[256];
  snprintf(name, sizeof(name), "%s", host);
  if (name[0] == '[') {
    char *close = strchr(name, ']');
    if (close != NULL) {
      close[1] = '\0';
    }
  } else {
    char *colon = strrchr(name, ':');
    if (colon != NULL) {
      *colon = '\0';
    }
  }
  return ci_equal(name, "127.0.0.1") || ci_equal(name, "localhost") ||
         ci_equal(name, "[::1]") || ci_equal(name, "::1");
}

static size_t split_segments(const char *path, char segs[][256], size_t max) {
  size_t n = 0;
  const char *p = path;
  while (*p == '/') {
    p++;
  }
  while (*p != '\0' && n < max) {
    const char *start = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t len = (size_t)(p - start);
    if (len >= 256) {
      return 0;
    }
    memcpy(segs[n], start, len);
    segs[n][len] = '\0';
    n++;
    while (*p == '/') {
      p++;
    }
  }
  return n;
}

static unsigned query_uint(const char *query, const char *key, unsigned fallback,
                           unsigned max) {
  size_t klen = strlen(key);
  const char *p = query;
  while (*p != '\0') {
    const char *end = strchr(p, '&');
    size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
    if (len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
      unsigned long v = strtoul(p + klen + 1, NULL, 10);
      return v > max ? max : (unsigned)v;
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return fallback;
}

static void handle_client(int fd, const char *data_dir) {
  hreq req;
  int rc = read_request(fd, &req);
  if (rc != TD_OK) {
    send_error(fd, rc == TD_ERR_INVALID ? 400 : 500,
               rc == TD_ERR_INVALID ? "INVALID_REQUEST" : "READ_FAILED");
    return;
  }

  if (!host_allowed(req.host)) {
    send_error(fd, 403, "FORBIDDEN_HOST");
    free(req.body);
    return;
  }
  int is_get = strcmp(req.method, "GET") == 0;
  if (!is_get && !req.has_api_header) {
    send_error(fd, 403, "FORBIDDEN");
    free(req.body);
    return;
  }
  if (!is_get && req.origin[0] != '\0' && strcmp(req.origin, "null") != 0) {
    char self[300];
    snprintf(self, sizeof(self), "http://%s", req.host);
    if (strcmp(req.origin, self) != 0) {
      send_error(fd, 403, "FORBIDDEN_ORIGIN");
      free(req.body);
      return;
    }
  }

  char segs[8][256];
  size_t nseg = split_segments(req.path, segs, 8);
  static char out[1024 * 1024];
  jbuf j;
  jb_init(&j, out, sizeof(out));

  int status = 200;
  int matched = 1;

  /* Embedded UI: exact resources only (no filesystem, no path joining). */
  {
    const char *body = NULL;
    const char *ctype = NULL;
    int html = 0;
    int is_page_path =
        nseg == 0 ||
        (nseg == 1 && strcmp(segs[0], "index.html") == 0) ||
        (nseg == 2 && strcmp(segs[0], "assets") == 0);
    if (is_page_path && !is_get) {
      send_error(fd, 405, "METHOD_NOT_ALLOWED");
      free(req.body);
      return;
    }
    if (is_get && (nseg == 0 ||
                   (nseg == 1 && strcmp(segs[0], "index.html") == 0))) {
      body = td_tmgit_ui_index();
      ctype = "text/html; charset=utf-8";
      html = 1;
    } else if (is_get && nseg == 2 && strcmp(segs[0], "assets") == 0 &&
               strcmp(segs[1], "app.css") == 0) {
      body = td_tmgit_ui_css();
      ctype = "text/css; charset=utf-8";
    } else if (is_get && nseg == 2 && strcmp(segs[0], "assets") == 0 &&
               strcmp(segs[1], "app.js") == 0) {
      body = td_tmgit_ui_js();
      ctype = "text/javascript; charset=utf-8";
    }
    if (body != NULL) {
      send_page(fd, ctype, body, html);
      free(req.body);
      return;
    }
  }

  if (nseg == 2 && strcmp(segs[0], "api") == 0 &&
      strcmp(segs[1], "health") == 0 && is_get) {
    jb_printf(&j, "{\"ok\":true}");
  } else if (nseg >= 2 && strcmp(segs[0], "api") == 0 &&
             strcmp(segs[1], "repos") == 0) {
    if (nseg == 2 && is_get) {
      td_tmgit_repo repos[128];
      size_t count = 0;
      char err[512];
      if (td_tmgit_list_repos(data_dir, repos, 128, &count, err,
                              sizeof(err)) != TD_OK) {
        send_error(fd, 500, "LIST_FAILED");
        free(req.body);
        return;
      }
      jb_printf(&j, "{\"repos\":[");
      for (size_t i = 0; i < count; i++) {
        if (i > 0) {
          jb_printf(&j, ",");
        }
        append_summary(&j, &repos[i]);
      }
      jb_printf(&j, "]}");
    } else if (nseg == 2 && strcmp(req.method, "POST") == 0) {
      char name[TD_TMGIT_NAME_MAX + 1];
      if (parse_create(req.body, name, sizeof(name)) != TD_OK) {
        send_error(fd, 400, "INVALID_REQUEST");
        free(req.body);
        return;
      }
      char repos_root[TD_TMGIT_PATH_MAX];
      char path[TD_TMGIT_PATH_MAX];
      char existing[TD_TMGIT_PATH_MAX];
      char err[512];
      snprintf(repos_root, sizeof(repos_root), "%s/repos", data_dir);
      if (td_tmgit_resolve_repo(repos_root, name, existing,
                                sizeof(existing)) == TD_OK &&
          td_tmgit_is_repo(existing)) {
        send_error(fd, 409, "REPO_EXISTS");
        free(req.body);
        return;
      }
      int crc = td_tmgit_create_repo(repos_root, name, path, sizeof(path),
                                     err, sizeof(err));
      if (crc == TD_ERR_INVALID) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (crc == TD_ERR_NOTFOUND) {
        send_error(fd, 404, "NOT_FOUND");
        free(req.body);
        return;
      } else if (crc != TD_OK) {
        send_error(fd, 500, "CREATE_FAILED");
        free(req.body);
        return;
      } else {
        td_tmgit_repo summary;
        if (td_tmgit_repo_summary(data_dir, name, &summary, err,
                                  sizeof(err)) == TD_OK) {
          jb_printf(&j, "{\"repo\":");
          append_summary(&j, &summary);
          jb_printf(&j, "}");
          status = 201;
        } else {
          send_error(fd, 500, "SUMMARY_FAILED");
          free(req.body);
          return;
        }
      }
    } else if (nseg == 3 && is_get) {
      td_tmgit_repo summary;
      char err[512];
      int src = td_tmgit_repo_summary(data_dir, segs[2], &summary, err,
                                      sizeof(err));
      if (src == TD_ERR_INVALID) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (src == TD_ERR_NOTFOUND) {
        send_error(fd, 404, "REPO_NOT_FOUND");
        free(req.body);
        return;
      } else if (src != TD_OK) {
        send_error(fd, 500, "SUMMARY_FAILED");
        free(req.body);
        return;
      } else {
        append_summary(&j, &summary);
      }
    } else if (nseg == 4 && is_get &&
               (strcmp(segs[3], "history") == 0 ||
                strcmp(segs[3], "files") == 0)) {
      char root[TD_TMGIT_PATH_MAX];
      char dir[TD_TMGIT_PATH_MAX];
      char err[512];
      snprintf(root, sizeof(root), "%s/repos", data_dir);
      if (td_tmgit_resolve_repo(root, segs[2], dir, sizeof(dir)) != TD_OK) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (!td_tmgit_is_repo(dir)) {
        send_error(fd, 404, "REPO_NOT_FOUND");
        free(req.body);
        return;
      } else if (strcmp(segs[3], "history") == 0) {
        unsigned limit = query_uint(req.query, "limit", 50, 200);
        unsigned skip = query_uint(req.query, "skip", 0, 1000000);
        td_tmgit_commit_record commits[200];
        size_t count = 0;
        if (td_tmgit_history(dir, limit, skip, commits, 200, &count, err,
                             sizeof(err)) != TD_OK) {
          send_error(fd, 500, "HISTORY_FAILED");
          free(req.body);
          return;
        } else {
          jb_printf(&j, "{\"commits\":[");
          for (size_t i = 0; i < count; i++) {
            if (i > 0) {
              jb_printf(&j, ",");
            }
            jb_printf(&j, "{\"hash\":");
            jb_str(&j, commits[i].hash);
            jb_printf(&j, ",\"shortHash\":");
            jb_str(&j, commits[i].short_hash);
            jb_printf(&j, ",\"author\":");
            jb_str(&j, commits[i].author);
            jb_printf(&j, ",\"date\":");
            jb_str(&j, commits[i].date);
            jb_printf(&j, ",\"subject\":");
            jb_str(&j, commits[i].subject);
            jb_printf(&j, ",\"parents\":[");
            char parents[256];
            snprintf(parents, sizeof(parents), "%s", commits[i].parents);
            int first = 1;
            char *save = NULL;
            for (char *tok = strtok_r(parents, " ", &save); tok != NULL;
                 tok = strtok_r(NULL, " ", &save)) {
              if (!first) {
                jb_printf(&j, ",");
              }
              jb_str(&j, tok);
              first = 0;
            }
            jb_printf(&j, "]}");
          }
          jb_printf(&j, "]}");
        }
      } else {
        td_tmgit_file files[256];
        size_t count = 0;
        if (td_tmgit_head_files(dir, files, 256, &count, err, sizeof(err)) !=
            TD_OK) {
          send_error(fd, 500, "FILES_FAILED");
          free(req.body);
          return;
        } else {
          jb_printf(&j, "{\"files\":[");
          for (size_t i = 0; i < count; i++) {
            if (i > 0) {
              jb_printf(&j, ",");
            }
            jb_printf(&j, "{\"path\":");
            jb_str(&j, files[i].path);
            jb_printf(&j, ",\"size\":%llu,\"sha\":", files[i].size);
            jb_str(&j, files[i].sha);
            jb_printf(&j, "}");
          }
          jb_printf(&j, "]}");
        }
      }
    } else if (nseg == 4 && strcmp(req.method, "POST") == 0 &&
               strcmp(segs[3], "upload") == 0) {
      char root[TD_TMGIT_PATH_MAX];
      char dir[TD_TMGIT_PATH_MAX];
      char err[512];
      snprintf(root, sizeof(root), "%s/repos", data_dir);
      if (td_tmgit_resolve_repo(root, segs[2], dir, sizeof(dir)) != TD_OK) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (!td_tmgit_is_repo(dir)) {
        send_error(fd, 404, "REPO_NOT_FOUND");
        free(req.body);
        return;
      } else {
        upload_req up;
        if (parse_upload(req.body, &up) != TD_OK) {
          send_error(fd, 400, "INVALID_REQUEST");
          free(req.body);
          return;
        } else {
          int ok = 1;
          unsigned long long total = 0;
          unsigned long long sizes[HTTP_MAX_FILES];
          for (size_t i = 0; i < up.count; i++) {
            sizes[i] = up.files[i].len;
            total += up.files[i].len;
            if (td_tmgit_validate_path(up.files[i].path) != TD_OK ||
                td_tmgit_write_file(dir, up.files[i].path,
                                    up.files[i].content,
                                    up.files[i].len, err, sizeof(err)) !=
                    TD_OK) {
              ok = 0;
              break;
            }
          }
          if (!ok) {
            send_error(fd, 400, "INVALID_PATH");
            free(req.body);
            return;
          } else {
            td_tmgit_config cfg;
            td_tmgit_config_defaults(&cfg);
            if (td_tmgit_check_upload(&cfg, up.count, total, sizes) != TD_OK) {
              send_error(fd, 400, "UPLOAD_TOO_LARGE");
              free(req.body);
              return;
            } else if (td_tmgit_add_all(dir, err, sizeof(err)) != TD_OK) {
              send_error(fd, 500, "GIT_ADD_FAILED");
              free(req.body);
              return;
            } else {
              char message[1024];
              const char *msg = up.has_message ? up.message : NULL;
              if (td_tmgit_upload_message(msg, up.count,
                                          cfg.max_message_length, message,
                                          sizeof(message)) != TD_OK) {
                send_error(fd, 400, "MESSAGE_TOO_LONG");
                free(req.body);
                return;
              } else if (td_tmgit_commit(dir, message, err, sizeof(err)) !=
                         TD_OK) {
                send_error(fd, 500, "GIT_COMMIT_FAILED");
                free(req.body);
                return;
              } else {
                jb_printf(&j, "{\"ok\":true}");
                status = 201;
              }
            }
          }
          free_upload(&up);
        }
      }
    } else if (nseg == 4 && strcmp(segs[3], "uploads") == 0 &&
               strcmp(req.method, "POST") == 0) {
      char repo[TD_TMGIT_PATH_MAX];
      int rrc = repo_dir_for(data_dir, segs[2], repo, sizeof(repo));
      if (rrc == TD_ERR_INVALID) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (rrc == TD_ERR_NOTFOUND) {
        send_error(fd, 404, "REPO_NOT_FOUND");
        free(req.body);
        return;
      } else {
        mp_form form;
        if (parse_multipart(req.body, req.body_len, req.ctype, 1, &form, NULL,
                            0) != TD_OK) {
          send_error(fd, 400, "INVALID_REQUEST");
          free(req.body);
          return;
        } else {
          td_tmgit_config cfg;
          td_tmgit_config_defaults(&cfg);
          unsigned long long total = 0;
          int too_big = 0;
          for (size_t i = 0; i < form.count; i++) {
            total += form.files[i].len;
            if (form.files[i].len > (unsigned long long)cfg.max_file_mb * 1024 * 1024) {
              too_big = 1;
            }
          }
          if (too_big || total > (unsigned long long)cfg.max_total_mb * 1024 * 1024) {
            send_error(fd, 400, "UPLOAD_TOO_LARGE");
            free(req.body);
            return;
          } else if (form.count > cfg.max_files) {
            send_error(fd, 400, "TOO_MANY_FILES");
            free(req.body);
            return;
          } else {
            char err[512];
            int ok = 1;
            for (size_t i = 0; i < form.count; i++) {
              if (td_tmgit_write_file(repo, form.files[i].path,
                                      form.files[i].data, form.files[i].len,
                                      err, sizeof(err)) != TD_OK) {
                ok = 0;
                break;
              }
            }
            if (!ok) {
              send_error(fd, 400, "INVALID_PATH");
              free(req.body);
              return;
            } else if (td_tmgit_add_all(repo, err, sizeof(err)) != TD_OK) {
              send_error(fd, 500, "GIT_ADD_FAILED");
              free(req.body);
              return;
            } else {
              char message[1024];
              const char *msg = form.has_message ? form.message : NULL;
              if (td_tmgit_upload_message(msg, form.count,
                                          cfg.max_message_length, message,
                                          sizeof(message)) != TD_OK) {
                send_error(fd, 400, "MESSAGE_TOO_LONG");
                free(req.body);
                return;
              } else if (td_tmgit_commit(repo, message, err, sizeof(err)) !=
                         TD_OK) {
                send_error(fd, 500, "GIT_COMMIT_FAILED");
                free(req.body);
                return;
              } else {
                jb_printf(&j, "{\"ok\":true,\"fileCount\":%zu,\"message\":",
                          form.count);
                jb_str(&j, message);
                jb_printf(&j, "}");
                status = 201;
              }
            }
          }
        }
      }
    } else if (nseg >= 4 && strcmp(segs[3], "releases") == 0) {
      char repo[TD_TMGIT_PATH_MAX];
      int rrc = repo_dir_for(data_dir, segs[2], repo, sizeof(repo));
      if (rrc == TD_ERR_INVALID) {
        send_error(fd, 400, "INVALID_REPO_NAME");
        free(req.body);
        return;
      } else if (rrc == TD_ERR_NOTFOUND) {
        send_error(fd, 404, "REPO_NOT_FOUND");
        free(req.body);
        return;
      } else if (nseg == 4 && is_get) {
        td_tmgit_argv args;
        /* Build tag listing argv directly. */
        static const char *tag_argv[] = {"tag", "-l",
                                         "--format=%(refname:short) "
                                         "%(objectname:short)"};
        args.argc = 0;
        for (size_t i = 0; i < 3; i++) {
          size_t n = strlen(tag_argv[i]);
          if (args.argc >= TD_TMGIT_ARGV_MAX || n >= TD_TMGIT_ARG_MAX) {
            break;
          }
          memcpy(args.argv[args.argc], tag_argv[i], n + 1);
          args.argc++;
        }
        static char raw[512 * 1024];
        char err[512];
        int code = -1;
        size_t raw_len = 0;
        if (td_tmgit_run_git(repo, &args, NULL, raw, sizeof(raw), err,
                             sizeof(err), &code, &raw_len) != TD_OK ||
            code != 0) {
          send_error(fd, 500, "RELEASE_LIST_FAILED");
          free(req.body);
          return;
        } else {
          jb_printf(&j, "{\"releases\":[");
          size_t pos = 0;
          int first_rel = 1;
          while (pos < raw_len) {
            const char *line = raw + pos;
            size_t line_len = strlen(line);
            const char *sep = memchr(line, ' ', line_len);
            if (sep != NULL) {
              char tag[65];
              size_t tlen = (size_t)(sep - line);
              if (tlen < sizeof(tag)) {
                memcpy(tag, line, tlen);
                tag[tlen] = '\0';
                rel_meta meta;
                read_meta(repo, tag, &meta);
                char short_commit[16];
                snprintf(short_commit, sizeof(short_commit), "%s",
                         sep + 1);
                if (!first_rel) {
                  jb_printf(&j, ",");
                }
                first_rel = 0;
                jb_printf(&j, "{\"tag\":");
                jb_str(&j, tag);
                jb_printf(&j, ",\"title\":");
                jb_str(&j, meta.title);
                jb_printf(&j, ",\"notes\":");
                jb_str(&j, meta.notes);
                jb_printf(&j, ",\"commit\":");
                jb_str(&j, meta.commit[0] != '\0' ? meta.commit : sep + 1);
                jb_printf(&j, ",\"shortCommit\":");
                jb_str(&j, short_commit);
                jb_printf(&j, ",\"prerelease\":%s,\"assets\":[",
                          meta.prerelease ? "true" : "false");
                for (size_t a = 0; a < meta.asset_count; a++) {
                  if (a > 0) {
                    jb_printf(&j, ",");
                  }
                  jb_printf(&j, "{\"filename\":");
                  jb_str(&j, meta.assets[a].filename);
                  jb_printf(&j, ",\"size\":%llu}", meta.assets[a].size);
                }
                jb_printf(&j, "]}");
              }
            }
            pos += line_len + 1;
          }
          jb_printf(&j, "]}");
        }
      } else if (nseg == 4 && strcmp(req.method, "POST") == 0) {
        char tag_raw[128] = "";
        char title[256] = "";
        char notes[2048] = "";
        char target[128] = "";
        int prerelease = 0;
        int has_title = 0;
        int has_notes = 0;
        const char *p = js_ws(req.body);
        if (*p != '{') {
          send_error(fd, 400, "INVALID_REQUEST");
          free(req.body);
          return;
        }
        p++;
        while (*p != '\0') {
          p = js_ws(p);
          if (*p == '}') {
            break;
          }
          char key[64];
          if (js_string(&p, key, sizeof(key)) != TD_OK ||
              js_expect(&p, ':') != TD_OK) {
            break;
          }
          p = js_ws(p);
          if (*p == '"') {
            char val[2048];
            if (js_string(&p, val, sizeof(val)) != TD_OK) {
              break;
            }
            if (strcmp(key, "tag") == 0) {
              snprintf(tag_raw, sizeof(tag_raw), "%.*s",
                       (int)(sizeof(tag_raw) - 1), val);
            } else if (strcmp(key, "title") == 0) {
              snprintf(title, sizeof(title), "%.*s",
                       (int)(sizeof(title) - 1), val);
              has_title = 1;
            } else if (strcmp(key, "notes") == 0) {
              snprintf(notes, sizeof(notes), "%.*s",
                       (int)(sizeof(notes) - 1), val);
              has_notes = 1;
            } else if (strcmp(key, "targetCommit") == 0) {
              snprintf(target, sizeof(target), "%.*s",
                       (int)(sizeof(target) - 1), val);
            }
          } else if (strcmp(key, "prerelease") == 0) {
            prerelease = (*p == 't');
            (void)js_skip(&p);
          } else {
            (void)js_skip(&p);
          }
          p = js_ws(p);
          if (*p == ',') {
            p++;
          }
        }
        (void)has_notes;
        char tag[65];
        if (validate_tag(tag_raw, tag, sizeof(tag)) != TD_OK) {
          send_error(fd, 400, "INVALID_TAG_NAME");
          free(req.body);
          return;
        }
        if (tag_exists(repo, tag)) {
          send_error(fd, 409, "TAG_EXISTS");
          free(req.body);
          return;
        } else {
          char rev[256];
          snprintf(rev, sizeof(rev), "%s", target[0] != '\0' ? target : "HEAD");
          td_tmgit_argv args;
          char sha[128];
          int code = -1;
          if (td_tmgit_args_rev_parse(&args, rev) != TD_OK ||
              td_tmgit_run_git(repo, &args, NULL, sha, sizeof(sha), NULL, 0,
                               &code, NULL) != TD_OK ||
              code != 0) {
            send_error(fd, 422, target[0] != '\0' ? "INVALID_COMMIT"
                                                  : "REPO_NO_COMMITS");
          } else {
            char *nl = strchr(sha, '\n');
            if (nl != NULL) {
              *nl = '\0';
            }
            if (strlen(sha) != 40) {
              send_error(fd, 422, "INVALID_COMMIT");
              free(req.body);
              return;
            } else {
              char message[2304];
              const char *use_title = has_title && title[0] != '\0' ? title : tag;
              if (notes[0] != '\0') {
                snprintf(message, sizeof(message), "%s\n\n%s", use_title, notes);
              } else {
                snprintf(message, sizeof(message), "%s", use_title);
              }
              int trc = TD_ERR_INVALID;
              int tcode = -1;
              if (td_tmgit_args_tag_create(&args, tag, sha) == TD_OK) {
                trc = td_tmgit_run_git(repo, &args, message, NULL, 0, NULL, 0,
                                       &tcode, NULL);
              }
              if (trc != TD_OK || tcode != 0) {
                send_error(fd, 500, "TAG_CREATE_FAILED");
                free(req.body);
                return;
              } else {
                rel_meta meta;
                memset(&meta, 0, sizeof(meta));
                snprintf(meta.tag, sizeof(meta.tag), "%s", tag);
                snprintf(meta.title, sizeof(meta.title), "%s", use_title);
                snprintf(meta.notes, sizeof(meta.notes), "%s", notes);
                snprintf(meta.commit, sizeof(meta.commit), "%s", sha);
                meta.prerelease = prerelease;
                if (write_meta(repo, &meta) != TD_OK) {
                  send_error(fd, 500, "META_WRITE_FAILED");
                  free(req.body);
                  return;
                } else {
                  jb_printf(&j, "{\"release\":{\"tag\":");
                  jb_str(&j, tag);
                  jb_printf(&j, ",\"title\":");
                  jb_str(&j, use_title);
                  jb_printf(&j, ",\"notes\":");
                  jb_str(&j, notes);
                  jb_printf(&j, ",\"commit\":");
                  jb_str(&j, sha);
                  jb_printf(&j, ",\"prerelease\":%s,\"assets\":[]}}",
                            prerelease ? "true" : "false");
                  status = 201;
                }
              }
            }
          }
        }
      } else if (nseg == 5) {
        char tag[65];
        if (validate_tag(segs[4], tag, sizeof(tag)) != TD_OK) {
          send_error(fd, 400, "INVALID_TAG_NAME");
          free(req.body);
          return;
        } else if (!tag_exists(repo, tag)) {
          send_error(fd, 404, "RELEASE_NOT_FOUND");
          free(req.body);
          return;
        } else if (is_get) {
          rel_meta meta;
          read_meta(repo, tag, &meta);
          if (!meta.exists) {
            snprintf(meta.title, sizeof(meta.title), "%s", tag);
          }
          jb_printf(&j, "{\"release\":{\"tag\":");
          jb_str(&j, tag);
          jb_printf(&j, ",\"title\":");
          jb_str(&j, meta.title);
          jb_printf(&j, ",\"notes\":");
          jb_str(&j, meta.notes);
          jb_printf(&j, ",\"commit\":");
          jb_str(&j, meta.commit);
          jb_printf(&j, ",\"prerelease\":%s,\"assets\":[",
                    meta.prerelease ? "true" : "false");
          for (size_t a = 0; a < meta.asset_count; a++) {
            if (a > 0) {
              jb_printf(&j, ",");
            }
            jb_printf(&j, "{\"filename\":");
            jb_str(&j, meta.assets[a].filename);
            jb_printf(&j, ",\"size\":%llu}", meta.assets[a].size);
          }
          jb_printf(&j, "]}}");
        } else if (strcmp(req.method, "DELETE") == 0) {
          td_tmgit_argv args;
          int code = -1;
          if (td_tmgit_args_tag_delete(&args, tag) != TD_OK ||
              td_tmgit_run_git(repo, &args, NULL, NULL, 0, NULL, 0, &code,
                               NULL) != TD_OK ||
              code != 0) {
            send_error(fd, 500, "TAG_DELETE_FAILED");
            free(req.body);
            return;
          } else {
            char path[4096];
            meta_path(repo, tag, path, sizeof(path));
            remove(path);
            assets_dir(repo, tag, path, sizeof(path));
            remove_tree_local(path);
            jb_printf(&j, "{\"deleted\":true,\"tag\":");
            jb_str(&j, tag);
            jb_printf(&j, "}");
          }
        } else {
          send_error(fd, 405, "METHOD_NOT_ALLOWED");
        }
      } else if (nseg == 6 && strcmp(segs[5], "archive") == 0 && is_get) {
        char tag[65];
        if (validate_tag(segs[4], tag, sizeof(tag)) != TD_OK) {
          send_error(fd, 400, "INVALID_TAG_NAME");
          free(req.body);
          return;
        } else if (!tag_exists(repo, tag)) {
          send_error(fd, 404, "RELEASE_NOT_FOUND");
          free(req.body);
          return;
        } else {
          char format[16];
          int tar = query_value(req.query, "format", format, sizeof(format)) ==
                        TD_OK &&
                    strcmp(format, "tar.gz") == 0;
          const char *fmt = tar ? "tar.gz" : "zip";
          const char *ctype = tar ? "application/gzip" : "application/zip";
          char prefix[768];
          char tree[300];
          snprintf(tree, sizeof(tree), "refs/tags/%s", tag);
          char filename[768];
          snprintf(filename, sizeof(filename), "%s-%s.%s", segs[2], tag,
                   tar ? "tar.gz" : "zip");
          snprintf(prefix, sizeof(prefix), "%s-%s", segs[2], tag);
          td_tmgit_argv args;
          size_t cap = 32 * 1024 * 1024;
          char *raw = malloc(cap);
          char err[512];
          int code = -1;
          size_t raw_len = 0;
          int arc = TD_ERR_NOMEM;
          if (raw != NULL &&
              td_tmgit_args_archive(&args, fmt, prefix, tree) == TD_OK) {
            arc = td_tmgit_run_git(repo, &args, NULL, raw, cap, err,
                                   sizeof(err), &code, &raw_len);
          }
          if (raw == NULL) {
            send_error(fd, 500, "ARCHIVE_FAILED");
            free(req.body);
            return;
          } else if (arc != TD_OK || code != 0) {
            free(raw);
            send_error(fd, 500, "ARCHIVE_FAILED");
            free(req.body);
            return;
          } else if (raw_len + 1 >= cap) {
            free(raw);
            send_error(fd, 500, "ARCHIVE_TOO_LARGE");
            free(req.body);
            return;
          } else {
            send_attachment(fd, ctype, filename, raw, raw_len);
            free(raw);
            free(req.body);
            return;
          }
        }
      } else if (nseg == 6 && strcmp(segs[5], "assets") == 0 &&
                 strcmp(req.method, "POST") == 0) {
        char tag[65];
        if (validate_tag(segs[4], tag, sizeof(tag)) != TD_OK) {
          send_error(fd, 400, "INVALID_TAG_NAME");
          free(req.body);
          return;
        } else if (!tag_exists(repo, tag)) {
          send_error(fd, 404, "RELEASE_NOT_FOUND");
          free(req.body);
          return;
        } else {
          mp_form form;
          if (parse_multipart(req.body, req.body_len, req.ctype, 0, &form,
                              NULL, 0) != TD_OK ||
              form.count != 1 || form.files[0].path[0] == '\0') {
            send_error(fd, 400, "INVALID_REQUEST");
            free(req.body);
            return;
          } else {
            const char *filename = form.files[0].path;
            if (strchr(filename, '/') != NULL || strchr(filename, '\\') != NULL ||
                td_tmgit_validate_path(filename) != TD_OK) {
              send_error(fd, 400, "INVALID_PATH");
              free(req.body);
              return;
            } else {
              char dir[4096];
              assets_dir(repo, tag, dir, sizeof(dir));
              mkdir_p(dir);
              char path[4096];
              size_t dl = strlen(dir);
              size_t fl = strlen(filename);
              if (dl + 1 + fl >= sizeof(path)) {
                send_error(fd, 400, "INVALID_PATH");
                free(req.body);
                return;
              }
              memcpy(path, dir, dl);
              path[dl] = '/';
              memcpy(path + dl + 1, filename, fl + 1);
              FILE *f = fopen(path, "wb");
              if (f == NULL ||
                  fwrite(form.files[0].data, 1, form.files[0].len, f) !=
                      form.files[0].len) {
                if (f != NULL) {
                  fclose(f);
                }
                send_error(fd, 500, "ASSET_WRITE_FAILED");
                free(req.body);
                return;
              } else {
                fclose(f);
                rel_meta meta;
                read_meta(repo, tag, &meta);
                if (!meta.exists) {
                  snprintf(meta.tag, sizeof(meta.tag), "%s", tag);
                  snprintf(meta.title, sizeof(meta.title), "%s", tag);
                }
                size_t existing = meta.asset_count;
                for (size_t a = 0; a < meta.asset_count; a++) {
                  if (strcmp(meta.assets[a].filename, filename) == 0) {
                    existing = a;
                    break;
                  }
                }
                if (existing == meta.asset_count &&
                    meta.asset_count < 64) {
                  meta.asset_count++;
                }
                snprintf(meta.assets[existing].filename,
                         sizeof(meta.assets[existing].filename), "%s",
                         filename);
                meta.assets[existing].size = form.files[0].len;
                if (write_meta(repo, &meta) != TD_OK) {
                  send_error(fd, 500, "META_WRITE_FAILED");
                  free(req.body);
                  return;
                } else {
                  jb_printf(&j, "{\"asset\":{\"filename\":");
                  jb_str(&j, filename);
                  jb_printf(&j, ",\"size\":%zu}}", form.files[0].len);
                  status = 201;
                }
              }
            }
          }
        }
      } else if (nseg == 7 && strcmp(segs[5], "assets") == 0) {
        char tag[65];
        if (validate_tag(segs[4], tag, sizeof(tag)) != TD_OK) {
          send_error(fd, 400, "INVALID_TAG_NAME");
          free(req.body);
          return;
        } else if (!tag_exists(repo, tag)) {
          send_error(fd, 404, "RELEASE_NOT_FOUND");
          free(req.body);
          return;
        } else {
          char dir[4096];
          char path[4096];
          assets_dir(repo, tag, dir, sizeof(dir));
          size_t path_len = strlen(dir) + 1 + strlen(segs[6]);
          if (path_len >= sizeof(path)) {
            send_error(fd, 400, "INVALID_PATH");
            free(req.body);
            return;
          }
          memcpy(path, dir, strlen(dir));
          path[strlen(dir)] = '/';
          memcpy(path + strlen(dir) + 1, segs[6], strlen(segs[6]) + 1);
          if (strcmp(req.method, "GET") == 0) {
            FILE *f = fopen(path, "rb");
            if (f == NULL) {
              send_error(fd, 404, "ASSET_NOT_FOUND");
              free(req.body);
              return;
            } else {
              static char buf[1024 * 1024];
              size_t n = fread(buf, 1, sizeof(buf), f);
              fclose(f);
              send_bytes(fd, 200, "application/octet-stream", buf, n);
              free(req.body);
              return;
            }
          } else if (strcmp(req.method, "DELETE") == 0) {
            if (remove(path) != 0) {
              send_error(fd, 404, "ASSET_NOT_FOUND");
              free(req.body);
              return;
            } else {
              rel_meta meta;
              read_meta(repo, tag, &meta);
              for (size_t a = 0; a < meta.asset_count; a++) {
                if (strcmp(meta.assets[a].filename, segs[6]) == 0) {
                  meta.assets[a] = meta.assets[meta.asset_count - 1];
                  meta.asset_count--;
                  break;
                }
              }
              (void)write_meta(repo, &meta);
              jb_printf(&j, "{\"deleted\":true,\"filename\":");
              jb_str(&j, segs[6]);
              jb_printf(&j, "}");
            }
          } else {
            send_error(fd, 405, "METHOD_NOT_ALLOWED");
          }
        }
      } else {
        matched = 0;
      }
    } else if (nseg >= 3 && !is_get) {
      send_error(fd, 405, "METHOD_NOT_ALLOWED");
      free(req.body);
      return;
    } else {
      matched = 0;
    }
  } else {
    matched = 0;
  }

  if (!matched) {
    send_error(fd, 404, "NOT_FOUND");
    free(req.body);
    return;
  } else if (j.failed) {
    send_error(fd, 500, "RESPONSE_TOO_LARGE");
    free(req.body);
    return;
  } else {
    send_json(fd, status, out);
  }
  free(req.body);
}

int td_tmgit_http_open(const char *data_dir, unsigned port,
                       unsigned *bound_port) {
  if (data_dir == NULL) {
    return -1;
  }
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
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
  if (getsockname(fd, (struct sockaddr *)&addr, &alen) == 0 &&
      bound_port != NULL) {
    *bound_port = ntohs(addr.sin_port);
  }
  return fd;
}

int td_tmgit_http_run(int fd, const char *data_dir) {
  if (fd < 0 || data_dir == NULL) {
    return TD_ERR_INVALID;
  }
  g_stop = 0;
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);

  while (!g_stop) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, 500);
    if (pr <= 0) {
      continue;
    }
    int client = accept(fd, NULL, NULL);
    if (client < 0) {
      continue;
    }
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    handle_client(client, data_dir);
    close(client);
  }
  return TD_OK;
}

int td_tmgit_http_serve(const char *data_dir, unsigned port,
                        unsigned *bound_port) {
  int fd = td_tmgit_http_open(data_dir, port, bound_port);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  int rc = td_tmgit_http_run(fd, data_dir);
  close(fd);
  return rc;
}