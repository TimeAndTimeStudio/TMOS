/* td-tmf-http.c — TMF file-manager loopback JSON API.
 *
 * The native UI talks to this, not to the filesystem: every path is resolved
 * through td_tmf_resolve_within() against one configured root, so a request
 * cannot address anything outside it even if it escapes via `..` or a symlink-
 * free absolute path.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/list?path=REL
 *   GET  /api/kind?path=REL
 *   GET  /api/search?path=REL&q=NAME&limit=N
 *   POST /api/mkdir                 {"parent":"REL","name":"dir"}
 *   POST /api/touch                 {"parent":"REL","name":"file"}
 *   POST /api/rename                {"from":"REL","to":"REL"}
 *   POST /api/remove                {"path":"REL","recursive":true}
 *   GET  /api/archive-kind?path=REL
 *   GET  /api/disks                 (mountability classes per fstype)
 */
#include "td-tmf.h"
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
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define HTTP_MAX_HEADER (16 * 1024)
#define HTTP_MAX_BODY (64 * 1024)
#define HTTP_MAX_ENTRIES 2048
#define HTTP_MAX_HITS 512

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
    case 201: return "Created";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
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

/* --- tiny JSON reader (one-level object, string/bool/number) -------- */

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
        default: return TD_ERR_INVALID;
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

/* Find a top-level string member. Returns TD_ERR_NOTFOUND when absent. */
static int js_get_string(const char *body, const char *key, char *out,
                         size_t cap) {
  const char *p = js_ws(body);
  if (js_expect(&p, '{') != TD_OK) {
    return TD_ERR_INVALID;
  }
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      return TD_ERR_NOTFOUND;
    }
    char name[64];
    if (js_string(&p, name, sizeof(name)) != TD_OK) {
      return TD_ERR_INVALID;
    }
    if (js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    if (strcmp(name, key) == 0) {
      return js_string(&p, out, cap);
    }
    if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
    } else if (*p != '}') {
      return TD_ERR_INVALID;
    }
  }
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
        /* %XX decoding; a bare '+' stays '+', because file names may contain
         * it and the UI percent-encodes spaces as %20. */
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

/* Resolve a client-supplied relative path inside `root` and reject escapes
 * before any syscall sees it. */
static int resolve_request_path(const char *root, const char *rel, char *out,
                                size_t cap) {
  if (rel == NULL || rel[0] == '\0') {
    snprintf(out, cap, "%s", root);
    return TD_OK;
  }
  return td_tmf_resolve_within(root, rel, out, cap);
}

static int status_for(int rc) {
  switch (rc) {
    case TD_OK: return 200;
    case TD_ERR_NOTFOUND: return 404;
    case TD_ERR_INVALID: return 400;
    case TD_ERR_NOMEM: return 500;
    default: return 500;
  }
}

static int send_list(int fd, const char *root, const char *rel) {
  char dir[4096];
  if (resolve_request_path(root, rel, dir, sizeof(dir)) != TD_OK) {
    send_error(fd, 403, "OUTSIDE_ROOT");
    return TD_OK;
  }
  static td_tmf_entry entries[HTTP_MAX_ENTRIES];
  size_t count = 0;
  int rc = td_tmf_list_dir(dir, entries, HTTP_MAX_ENTRIES, &count);
  if (rc != TD_OK) {
    send_error(fd, status_for(rc), rc == TD_ERR_NOTFOUND ? "NOT_FOUND" : "IO");
    return TD_OK;
  }
  char *out = malloc(256 + count * 512);
  if (out == NULL) {
    send_error(fd, 500, "NOMEM");
    return TD_OK;
  }
  jbuf j;
  jb_init(&j, out, 256 + count * 512);
  jb_printf(&j, "{\"path\":");
  jb_str(&j, dir);
  jb_printf(&j, ",\"entries\":[");
  for (size_t i = 0; i < count; i++) {
    const td_tmf_entry *e = &entries[i];
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"name\":");
    jb_str(&j, e->name);
    jb_printf(&j, ",\"kind\":");
    jb_str(&j, td_tmf_file_kind(e->name, e->is_dir));
    jb_printf(&j, ",\"dir\":%s,\"symlink\":%s,\"broken\":%s,\"size\":%llu}",
              e->is_dir ? "true" : "false", e->is_symlink ? "true" : "false",
              e->broken ? "true" : "false", e->size);
  }
  jb_printf(&j, "]}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
  free(out);
  return TD_OK;
}

static int send_search(int fd, const char *root, const char *rel,
                       const char *query, const char *limit_text) {
  char dir[4096];
  if (resolve_request_path(root, rel, dir, sizeof(dir)) != TD_OK) {
    send_error(fd, 403, "OUTSIDE_ROOT");
    return TD_OK;
  }
  size_t limit = limit_text != NULL ? (size_t)strtoul(limit_text, NULL, 10)
                                    : 200;
  if (limit == 0 || limit > HTTP_MAX_HITS) {
    limit = HTTP_MAX_HITS;
  }
  static td_tmf_hit hits[HTTP_MAX_HITS];
  size_t count = 0;
  int truncated = 0;
  int rc = td_tmf_search(dir, query, limit, 16, hits, HTTP_MAX_HITS, &count,
                         &truncated);
  if (rc != TD_OK) {
    send_error(fd, status_for(rc), rc == TD_ERR_NOTFOUND ? "NOT_FOUND" : "IO");
    return TD_OK;
  }
  char *out = malloc(256 + count * 4200);
  if (out == NULL) {
    send_error(fd, 500, "NOMEM");
    return TD_OK;
  }
  jbuf j;
  jb_init(&j, out, 256 + count * 4200);
  jb_printf(&j, "{\"hits\":[");
  for (size_t i = 0; i < count; i++) {
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"path\":");
    jb_str(&j, hits[i].path);
    jb_printf(&j, ",\"dir\":%s,\"size\":%llu}",
              hits[i].is_dir ? "true" : "false", hits[i].size);
  }
  jb_printf(&j, "],\"truncated\":%s}", truncated ? "true" : "false");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : out);
  free(out);
  return TD_OK;
}

static int post_create(int fd, const char *root, const hreq *req,
                       int is_dir) {
  char parent_rel[2048];
  char name[256];
  if (js_get_string(req->body, "parent", parent_rel, sizeof(parent_rel)) !=
          TD_OK ||
      js_get_string(req->body, "name", name, sizeof(name)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return TD_OK;
  }
  char parent[4096];
  if (resolve_request_path(root, parent_rel, parent, sizeof(parent)) != TD_OK) {
    send_error(fd, 403, "OUTSIDE_ROOT");
    return TD_OK;
  }
  char made[4096];
  int rc = is_dir ? td_tmf_mkdir(parent, name, made, sizeof(made))
                  : td_tmf_touch(parent, name, made, sizeof(made));
  if (rc != TD_OK) {
    send_error(fd, status_for(rc), rc == TD_ERR_NOTFOUND ? "NOT_FOUND"
                                                         : "REJECTED");
    return TD_OK;
  }
  char body[4200];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"path\":");
  jb_str(&j, made);
  jb_printf(&j, "}");
  send_json(fd, 201, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_rename(int fd, const char *root, const hreq *req) {
  char from_rel[2048];
  char to_rel[2048];
  if (js_get_string(req->body, "from", from_rel, sizeof(from_rel)) != TD_OK ||
      js_get_string(req->body, "to", to_rel, sizeof(to_rel)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return TD_OK;
  }
  char from[4096];
  char to[4096];
  if (resolve_request_path(root, from_rel, from, sizeof(from)) != TD_OK ||
      resolve_request_path(root, to_rel, to, sizeof(to)) != TD_OK) {
    send_error(fd, 403, "OUTSIDE_ROOT");
    return TD_OK;
  }
  char made[4096];
  int rc = td_tmf_rename(from, to, made, sizeof(made));
  if (rc != TD_OK) {
    send_error(fd, status_for(rc), rc == TD_ERR_NOTFOUND ? "NOT_FOUND"
                                                         : "REJECTED");
    return TD_OK;
  }
  char body[4200];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"path\":");
  jb_str(&j, made);
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
  return TD_OK;
}

static int post_remove(int fd, const char *root, const hreq *req) {
  char rel[2048];
  if (js_get_string(req->body, "path", rel, sizeof(rel)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return TD_OK;
  }
  /* Recursion is opt-in in the body; a missing flag means "files only". */
  int recursive = strstr(req->body, "\"recursive\":true") != NULL;
  char path[4096];
  if (resolve_request_path(root, rel, path, sizeof(path)) != TD_OK) {
    send_error(fd, 403, "OUTSIDE_ROOT");
    return TD_OK;
  }
  /* Deleting the root itself would leave the service without a workspace. */
  if (strcmp(path, root) == 0) {
    send_error(fd, 403, "ROOT");
    return TD_OK;
  }
  int rc = td_tmf_remove(path, recursive);
  if (rc != TD_OK) {
    send_error(fd, status_for(rc), rc == TD_ERR_NOTFOUND ? "NOT_FOUND"
                                                         : "REJECTED");
    return TD_OK;
  }
  send_json(fd, 200, "{\"ok\":true}");
  return TD_OK;
}

static int handle_request(const char *root, const hreq *req, int fd) {
  int is_get = strcmp(req->method, "GET") == 0;
  int is_post = strcmp(req->method, "POST") == 0;

  /* Static bundle UI: anything outside /api is served from the app's web/
   * directory (GET only); unknown paths are a clean 404. */
  if (is_get && strncmp(req->path, "/api/", 5) != 0) {
    const char *web = getenv("TD_TMF_WEB_DIR");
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
    char body[512];
    jbuf j;
    jb_init(&j, body, sizeof(body));
    jb_printf(&j, "{\"ok\":true,\"name\":\"tmf\",\"version\":\"%s\",",
              TD_MODULE_VERSION);
    jb_printf(&j, "\"root\":");
    jb_str(&j, root);
    jb_printf(&j, ",\"files\":true}");
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/list") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    char rel[2048];
    if (query_get(req->query, "path", rel, sizeof(rel)) != TD_OK) {
      rel[0] = '\0';
    }
    return send_list(fd, root, rel);
  }

  if (strcmp(req->path, "/api/kind") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    char rel[2048];
    char path[4096];
    if (query_get(req->query, "path", rel, sizeof(rel)) != TD_OK ||
        resolve_request_path(root, rel, path, sizeof(path)) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
      send_error(fd, 404, "NOT_FOUND");
      return TD_OK;
    }
    const char *base = strrchr(path, '/');
    base = base != NULL ? base + 1 : path;
    char body[1024];
    jbuf j;
    jb_init(&j, body, sizeof(body));
    jb_printf(&j, "{\"kind\":");
    jb_str(&j, td_tmf_file_kind(base, S_ISDIR(st.st_mode) ? 1 : 0));
    jb_printf(&j, ",\"dir\":%s,\"symlink\":%s,\"size\":%lld}",
              S_ISDIR(st.st_mode) ? "true" : "false",
              S_ISLNK(st.st_mode) ? "true" : "false", (long long)st.st_size);
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/search") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    char rel[2048];
    char query[256];
    char limit[32];
    if (query_get(req->query, "path", rel, sizeof(rel)) != TD_OK) {
      rel[0] = '\0';
    }
    if (query_get(req->query, "q", query, sizeof(query)) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    if (query_get(req->query, "limit", limit, sizeof(limit)) != TD_OK) {
      limit[0] = '\0';
    }
    return send_search(fd, root, rel, query, limit[0] != '\0' ? limit : NULL);
  }

  if (strcmp(req->path, "/api/archive-kind") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    char rel[2048];
    if (query_get(req->query, "path", rel, sizeof(rel)) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return TD_OK;
    }
    const char *kind = td_tmf_archive_kind(rel);
    char folder[1024];
    char body[1600];
    jbuf j;
    jb_init(&j, body, sizeof(body));
    jb_printf(&j, "{\"kind\":");
    jb_str(&j, kind != NULL ? kind : "none");
    jb_printf(&j, ",\"folder\":");
    if (td_tmf_archive_folder(rel, folder, sizeof(folder)) == TD_OK) {
      jb_str(&j, folder);
    } else {
      jb_str(&j, "");
    }
    jb_printf(&j, "}");
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
    return TD_OK;
  }

  /* Filesystem classes the disk UI needs before offering a mount action. */
  if (strcmp(req->path, "/api/disks") == 0) {
    if (!is_get) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    static const char *types[] = {"ext4", "xfs",  "btrfs", "vfat",   "exfat",
                                  "ntfs", "f2fs", "udf",   "iso9660"};
    char body[2048];
    jbuf j;
    jb_init(&j, body, sizeof(body));
    jb_printf(&j, "{\"fstypes\":[");
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
      if (i != 0) {
        jb_printf(&j, ",");
      }
      jb_printf(&j, "{\"name\":");
      jb_str(&j, types[i]);
      jb_printf(&j, ",\"autoMount\":%s,\"uidGid\":%s,\"rootOwned\":%s}",
                td_tmf_fs_auto_mount(types[i]) ? "true" : "false",
                td_tmf_fs_mount_uid_gid(types[i]) ? "true" : "false",
                td_tmf_fs_root_ownership(types[i]) ? "true" : "false");
    }
    jb_printf(&j, "]}");
    send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
    return TD_OK;
  }

  if (strcmp(req->path, "/api/mkdir") == 0 ||
      strcmp(req->path, "/api/touch") == 0) {
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return post_create(fd, root, req, req->path[6] == 'm');
  }

  if (strcmp(req->path, "/api/rename") == 0) {
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return post_rename(fd, root, req);
  }

  if (strcmp(req->path, "/api/remove") == 0) {
    if (!is_post) {
      send_error(fd, 405, "METHOD");
      return TD_OK;
    }
    return post_remove(fd, root, req);
  }

  send_error(fd, 404, "NOT_FOUND");
  return TD_OK;
}

int td_tmf_http_open(const char *root, unsigned port, unsigned *bound) {
  (void)root;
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

int td_tmf_http_run(int listen_fd, const char *root) {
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
    /* A stuck client must not wedge the single-threaded loop. */
    struct timeval tv = {.tv_sec = 10, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    hreq req;
    if (read_request(fd, &req) == TD_OK) {
      (void)handle_request(root, &req, fd);
      free(req.body);
    }
    close(fd);
  }
  return TD_OK;
}
