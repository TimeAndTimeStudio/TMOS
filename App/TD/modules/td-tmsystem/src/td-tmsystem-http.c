/* td-tmsystem-http.c — TMSystem native loopback JSON API (files + startup).
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/startup
 *   POST /api/startup                 {"name","command","cwd"}
 *   POST /api/startup/<id>/run
 *   GET  /api/files?path=REL
 *   GET  /api/files/content?path=REL
 *   POST /api/files/create            {"path","content"}
 *   POST /api/files/save              {"path","content"}
 *   POST /api/files/mkdir             {"path"}
 *   POST /api/files/rename            {"path","newName"}
 *   DELETE /api/files?path=REL
 *   POST /api/files/upload?path=DIR[&overwrite=1]  multipart/form-data
 *
 * Every request must arrive on loopback and carry a loopback Host header; a
 * present Origin must also be loopback. No request reads a caller-supplied
 * absolute path: the files root is fixed by the process.
 */
#include "td-tmsystem.h"

#include <arpa/inet.h>
#include <ctype.h>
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
#define HTTP_MAX_BODY (8 * 1024 * 1024)
#define HTTP_JSON_MAX (64 * 1024)
#define HTTP_READ_MAX (1024 * 1024)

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

/* --- request ------------------------------------------------------- */

typedef struct {
  char method[8];
  char path[1024];
  char query[1024];
  char host[256];
  char origin[256];
  char ctype[160];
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
    if (end == NULL || end == line) {
      break; /* blank line: end of headers */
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

static const char *reason_for(int status) {
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 411: return "Length Required";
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

/* --- loopback guards ------------------------------------------------ */

static int host_is_loopback(const char *host) {
  if (host == NULL || host[0] == '\0') {
    return 0;
  }
  char name[256];
  snprintf(name, sizeof(name), "%s", host);
  if (name[0] == '[') {
    char *end = strchr(name, ']');
    if (end == NULL) {
      return 0;
    }
    *end = '\0';
    return strcmp(name + 1, "::1") == 0;
  }
  char *colon = strrchr(name, ':');
  if (colon != NULL) {
    *colon = '\0';
  }
  return strcmp(name, "127.0.0.1") == 0 || strcmp(name, "localhost") == 0;
}

static int origin_is_loopback(const char *origin) {
  if (origin == NULL || origin[0] == '\0') {
    return 1; /* non-browser clients omit Origin */
  }
  const char *prefixes[] = {"http://127.0.0.1", "http://localhost",
                            "https://127.0.0.1", "https://localhost"};
  for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
    size_t n = strlen(prefixes[i]);
    if (strncmp(origin, prefixes[i], n) == 0 &&
        (origin[n] == '\0' || origin[n] == ':')) {
      return 1;
    }
  }
  return 0;
}

/* --- query helpers -------------------------------------------------- */

static int url_decode(const char *in, char *out, size_t cap) {
  size_t used = 0;
  for (const char *p = in; *p != '\0'; p++) {
    char c = *p;
    if (c == '%' && isxdigit((unsigned char)p[1]) &&
        isxdigit((unsigned char)p[2])) {
      int hi = isdigit((unsigned char)p[1]) ? p[1] - '0'
                                            : tolower((unsigned char)p[1]) - 'a' + 10;
      int lo = isdigit((unsigned char)p[2]) ? p[2] - '0'
                                            : tolower((unsigned char)p[2]) - 'a' + 10;
      c = (char)((hi << 4) | lo);
      p += 2;
    }
    if (used + 1 >= cap) {
      return TD_ERR_INVALID;
    }
    out[used++] = c;
  }
  out[used] = '\0';
  return TD_OK;
}

static int query_value(const char *query, const char *key, char *out,
                       size_t cap) {
  size_t klen = strlen(key);
  const char *p = query;
  while (p != NULL && *p != '\0') {
    const char *amp = strchr(p, '&');
    const char *end = amp != NULL ? amp : p + strlen(p);
    if ((size_t)(end - p) > klen && strncmp(p, key, klen) == 0 &&
        p[klen] == '=') {
      char raw[1024];
      size_t n = (size_t)(end - p) - klen - 1;
      if (n >= sizeof(raw)) {
        return TD_ERR_INVALID;
      }
      memcpy(raw, p + klen + 1, n);
      raw[n] = '\0';
      return url_decode(raw, out, cap);
    }
    p = amp != NULL ? amp + 1 : NULL;
  }
  out[0] = '\0';
  return TD_OK;
}

/* --- tiny JSON body reader (startup add) ---------------------------- */

static const char *js_ws(const char *p) {
  while (*p != '\0' && isspace((unsigned char)*p)) {
    p++;
  }
  return p;
}

static int js_string(const char **pp, char *out, size_t cap) {
  const char *p = js_ws(*pp);
  if (*p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  size_t used = 0;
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
        case 'u':
          p += 4;
          if (*p == '\0') {
            return TD_ERR_INVALID;
          }
          c = '?';
          break;
        default:
          return TD_ERR_INVALID;
      }
    }
    p++;
    if (used + 1 < cap) {
      out[used++] = c;
    } else {
      return TD_ERR_INVALID;
    }
  }
  if (*p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  out[used] = '\0';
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

/* --- routes --------------------------------------------------------- */

static void send_listing(int fd, const char *files_root, const char *rel) {
  td_tmsys_listing listing;
  char err[128];
  if (td_tmsys_list_dir(files_root, rel, &listing, err, sizeof(err)) != TD_OK) {
    int status = strcmp(err, "not found") == 0 ? 404 : 400;
    send_error(fd, status, status == 404 ? "NOT_FOUND" : "INVALID_PATH");
    return;
  }
  char *body = malloc(256 + listing.count * 512);
  if (body == NULL) {
    td_tmsys_listing_free(&listing);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jbuf j;
  jb_init(&j, body, 256 + listing.count * 512);
  char abs[4096];
  char resolved[TD_TMSYS_PATH_MAX + 1];
  (void)td_tmsys_path_resolve(files_root, rel, 0, 0, abs, sizeof(abs), resolved,
                              sizeof(resolved));
  char parent[TD_TMSYS_PATH_MAX + 1];
  parent[0] = '\0';
  if (resolved[0] != '\0') {
    snprintf(parent, sizeof(parent), "%s", resolved);
    char *slash = strrchr(parent, '/');
    if (slash == NULL) {
      parent[0] = '\0';
    } else if (slash == parent) {
      parent[1] = '\0';
    } else {
      *slash = '\0';
    }
  }
  jb_printf(&j, "{\"path\":");
  jb_str(&j, resolved);
  jb_printf(&j, ",\"parent\":");
  jb_str(&j, parent);
  jb_printf(&j, ",\"truncated\":%s,\"entries\":[",
            listing.truncated ? "true" : "false");
  for (size_t i = 0; i < listing.count; i++) {
    const td_tmsys_entry *e = &listing.entries[i];
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"name\":");
    jb_str(&j, e->name);
    jb_printf(&j, ",\"type\":");
    jb_str(&j, e->type);
    jb_printf(&j, ",\"isSymlink\":%s,\"size\":", e->is_symlink ? "true" : "false");
    if (e->has_size) {
      jb_printf(&j, "%llu", e->size);
    } else {
      jb_printf(&j, "null");
    }
    jb_printf(&j, ",\"mtime\":%lld}", e->mtime);
  }
  jb_printf(&j, "]}");
  td_tmsys_listing_free(&listing);
  if (j.failed) {
    free(body);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 200, body);
  free(body);
}

static void send_file_content(int fd, const char *files_root, const char *rel) {
  char *data = NULL;
  size_t len = 0;
  char err[128];
  int rc = td_tmsys_read_file(files_root, rel, HTTP_READ_MAX, &data, &len, err,
                              sizeof(err));
  if (rc != TD_OK) {
    int status = strcmp(err, "not found") == 0 ? 404 : 400;
    if (strstr(err, "larger") != NULL) {
      status = 413;
    }
    send_error(fd, status, status == 404 ? "NOT_FOUND"
                                         : status == 413 ? "TOO_LARGE"
                                                         : "INVALID_PATH");
    return;
  }
  char abs[4096];
  char resolved[TD_TMSYS_PATH_MAX + 1];
  (void)td_tmsys_path_resolve(files_root, rel, 0, 0, abs, sizeof(abs), resolved,
                              sizeof(resolved));
  char *body = malloc(len * 6 + 512);
  if (body == NULL) {
    free(data);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jbuf j;
  jb_init(&j, body, len * 6 + 512);
  jb_printf(&j, "{\"path\":");
  jb_str(&j, resolved);
  jb_printf(&j, ",\"size\":%zu,\"content\":", len);
  jb_str(&j, data);
  jb_printf(&j, "}");
  free(data);
  if (j.failed) {
    free(body);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 200, body);
  free(body);
}


/* --- JSON request fields -------------------------------------------- */

typedef struct {
  const char *key;
  char *out;
  size_t cap;
} jfield;

static int parse_json_strings(const char *body, jfield *fields, size_t count) {
  const char *p = js_ws(body != NULL ? body : "");
  if (js_expect(&p, '{') != TD_OK) {
    return TD_ERR_INVALID;
  }
  p = js_ws(p);
  if (*p == '}') {
    return TD_OK;
  }
  for (;;) {
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    int known = 0;
    for (size_t i = 0; i < count; i++) {
      if (strcmp(key, fields[i].key) == 0) {
        if (js_string(&p, fields[i].out, fields[i].cap) != TD_OK) {
          return TD_ERR_INVALID;
        }
        known = 1;
        break;
      }
    }
    if (!known && js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      return TD_OK;
    }
    return TD_ERR_INVALID;
  }
}

static int status_for_err(const char *err) {
  if (strstr(err, "already exists") != NULL) {
    return 409;
  }
  if (strstr(err, "not found") != NULL || strstr(err, "not a directory") != NULL) {
    return 404;
  }
  return 400;
}

static const char *code_for(int status) {
  switch (status) {
    case 409: return "EXISTS";
    case 404: return "NOT_FOUND";
    default: return "INVALID_PATH";
  }
}

static void send_path_result(int fd, int status, const char *key,
                             const char *rel) {
  char body[TD_TMSYS_PATH_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"%s\":", key);
  jb_str(&j, rel);
  jb_printf(&j, "}");
  send_json(fd, status, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

static int request_json_ok(const hreq *req) {
  return req->body_len <= HTTP_JSON_MAX;
}

static void send_file_create(int fd, const char *root, const hreq *req) {
  if (!request_json_ok(req)) {
    send_error(fd, 413, "TOO_LARGE");
    return;
  }
  char path[TD_TMSYS_PATH_MAX] = "";
  char *content = malloc(HTTP_JSON_MAX + 1);
  if (content == NULL) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jfield fields[] = {{"path", path, sizeof(path)},
                     {"content", content, HTTP_JSON_MAX + 1}};
  char err[160];
  if (parse_json_strings(req->body, fields, 2) != TD_OK) {
    free(content);
    send_error(fd, 400, "INVALID");
    return;
  }
  int rc = td_tmsys_create_file(root, path, content, strlen(content), err,
                                sizeof(err));
  free(content);
  if (rc != TD_OK) {
    int status = status_for_err(err);
    send_error(fd, status, code_for(status));
    return;
  }
  send_path_result(fd, 201, "path", path);
}

static void send_file_save(int fd, const char *root, const hreq *req) {
  if (!request_json_ok(req)) {
    send_error(fd, 413, "TOO_LARGE");
    return;
  }
  char path[TD_TMSYS_PATH_MAX] = "";
  char *content = malloc(HTTP_JSON_MAX + 1);
  if (content == NULL) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jfield fields[] = {{"path", path, sizeof(path)},
                     {"content", content, HTTP_JSON_MAX + 1}};
  char err[160];
  if (parse_json_strings(req->body, fields, 2) != TD_OK) {
    free(content);
    send_error(fd, 400, "INVALID");
    return;
  }
  int rc = td_tmsys_save_file(root, path, content, strlen(content), err,
                              sizeof(err));
  free(content);
  if (rc != TD_OK) {
    int status = status_for_err(err);
    send_error(fd, status, code_for(status));
    return;
  }
  char body[TD_TMSYS_PATH_MAX + 128];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"path\":");
  jb_str(&j, path);
  jb_printf(&j, ",\"saved\":true}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

static void send_file_mkdir(int fd, const char *root, const hreq *req) {
  if (!request_json_ok(req)) {
    send_error(fd, 413, "TOO_LARGE");
    return;
  }
  char path[TD_TMSYS_PATH_MAX] = "";
  jfield fields[] = {{"path", path, sizeof(path)}};
  char err[160];
  if (parse_json_strings(req->body, fields, 1) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  if (td_tmsys_mkdir(root, path, err, sizeof(err)) != TD_OK) {
    int status = status_for_err(err);
    send_error(fd, status, code_for(status));
    return;
  }
  send_path_result(fd, 201, "path", path);
}

static void send_file_rename(int fd, const char *root, const hreq *req) {
  if (!request_json_ok(req)) {
    send_error(fd, 413, "TOO_LARGE");
    return;
  }
  char path[TD_TMSYS_PATH_MAX] = "";
  char name[TD_TMSYS_FS_NAME_MAX] = "";
  jfield fields[] = {{"path", path, sizeof(path)},
                     {"newName", name, sizeof(name)}};
  char err[160];
  if (parse_json_strings(req->body, fields, 2) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  char out[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_rename_entry(root, path, name, out, sizeof(out), err,
                            sizeof(err)) != TD_OK) {
    int status = status_for_err(err);
    send_error(fd, status, code_for(status));
    return;
  }
  send_path_result(fd, 200, "path", out);
}

static void send_file_delete(int fd, const char *root, const char *query) {
  char path[TD_TMSYS_PATH_MAX];
  char err[160];
  if (query_value(query, "path", path, sizeof(path)) != TD_OK ||
      path[0] == '\0') {
    send_error(fd, 400, "INVALID_PATH");
    return;
  }
  if (td_tmsys_delete_entry(root, path, err, sizeof(err)) != TD_OK) {
    int status = status_for_err(err);
    send_error(fd, status, code_for(status));
    return;
  }
  send_json(fd, 200, "{\"deleted\":true}");
}

/* --- multipart upload ----------------------------------------------- */

#define UPLOAD_PARTS_MAX 32

typedef struct {
  char name[TD_TMSYS_FS_NAME_MAX];
  const char *data;
  size_t len;
} upload_part;

static int boundary_from_ctype(const char *ctype, char *out, size_t cap) {
  if (strncasecmp(ctype, "multipart/form-data", 19) != 0) {
    return TD_ERR_INVALID;
  }
  const char *b = strstr(ctype, "boundary=");
  if (b == NULL) {
    return TD_ERR_INVALID;
  }
  b += 9;
  if (*b == '"') {
    b++;
    const char *end = strchr(b, '"');
    if (end == NULL || (size_t)(end - b) >= cap) {
      return TD_ERR_INVALID;
    }
    memcpy(out, b, (size_t)(end - b));
    out[end - b] = '\0';
    return TD_OK;
  }
  size_t n = strcspn(b, "; \r\n");
  if (n == 0 || n >= cap) {
    return TD_ERR_INVALID;
  }
  memcpy(out, b, n);
  out[n] = '\0';
  return TD_OK;
}

static int filename_from_headers(const char *headers, size_t len, char *out,
                                 size_t cap) {
  const char *h = headers;
  const char *end = headers + len;
  const char *found = NULL;
  while (h < end) {
    const char *eol = memmem(h, (size_t)(end - h), "\r\n", 2);
    if (eol == NULL) {
      eol = end;
    }
    if ((size_t)(eol - h) >= 19 && strncasecmp(h, "Content-Disposition:", 20) == 0) {
      found = memmem(h, (size_t)(eol - h), "filename=\"", 10);
      if (found != NULL) {
        found += 10;
        const char *quote = memchr(found, '"', (size_t)(eol - found));
        if (quote == NULL) {
          return TD_ERR_INVALID;
        }
        size_t n = (size_t)(quote - found);
        /* Keep only the basename a browser would send. */
        for (size_t i = 0; i < n; i++) {
          if (found[i] == '/') {
            found += i + 1;
            n -= i + 1;
            break;
          }
        }
        if (n == 0 || n >= cap) {
          return TD_ERR_INVALID;
        }
        memcpy(out, found, n);
        out[n] = '\0';
        return TD_OK;
      }
    }
    h = eol + 2;
  }
  return TD_ERR_INVALID;
}

static int parse_multipart(const hreq *req, upload_part *parts, size_t *count,
                           char *err, size_t errcap) {
  char boundary[96];
  if (boundary_from_ctype(req->ctype, boundary, sizeof(boundary)) != TD_OK) {
    snprintf(err, errcap, "missing multipart boundary");
    return TD_ERR_INVALID;
  }
  char delim[112];
  int dn = snprintf(delim, sizeof(delim), "--%s", boundary);
  if (dn < 0 || (size_t)dn >= sizeof(delim)) {
    snprintf(err, errcap, "boundary is too long");
    return TD_ERR_INVALID;
  }
  const char *body = req->body;
  size_t len = req->body_len;
  if (len < (size_t)dn || memcmp(body, delim, (size_t)dn) != 0) {
    snprintf(err, errcap, "malformed multipart body");
    return TD_ERR_INVALID;
  }
  size_t pos = (size_t)dn;
  *count = 0;
  for (;;) {
    if (pos + 2 <= len && memcmp(body + pos, "--", 2) == 0) {
      break; /* closing delimiter */
    }
    if (pos + 2 > len || memcmp(body + pos, "\r\n", 2) != 0) {
      snprintf(err, errcap, "malformed multipart delimiter");
      return TD_ERR_INVALID;
    }
    pos += 2;
    size_t room = len - pos;
    const char *hend = memmem(body + pos, room, "\r\n\r\n", 4);
    if (hend == NULL) {
      snprintf(err, errcap, "malformed multipart headers");
      return TD_ERR_INVALID;
    }
    size_t hlen = (size_t)(hend - (body + pos));
    const char *data = hend + 4;
    const char *next = memmem(data, len - (size_t)(data - body), delim, (size_t)dn);
    if (next == NULL || next - data < 2 ||
        memcmp(next - 2, "\r\n", 2) != 0) {
      snprintf(err, errcap, "malformed multipart part");
      return TD_ERR_INVALID;
    }
    size_t dlen = (size_t)(next - data) - 2;
    char name[TD_TMSYS_FS_NAME_MAX];
    if (filename_from_headers(body + pos, hlen, name, sizeof(name)) == TD_OK) {
      if (*count >= UPLOAD_PARTS_MAX) {
        snprintf(err, errcap, "too many upload parts");
        return TD_ERR_INVALID;
      }
      snprintf(parts[*count].name, sizeof(parts[*count].name), "%s", name);
      parts[*count].data = data;
      parts[*count].len = dlen;
      (*count)++;
    } else if (memmem(body + pos, hlen, "name=\"file\"", 11) != NULL) {
      snprintf(err, errcap, "upload part has no filename");
      return TD_ERR_INVALID;
    }
    pos = (size_t)(next - body);
    if (pos + (size_t)dn > len || memcmp(body + pos, delim, (size_t)dn) != 0) {
      snprintf(err, errcap, "malformed multipart delimiter");
      return TD_ERR_INVALID;
    }
    pos += (size_t)dn;
  }
  if (*count == 0) {
    snprintf(err, errcap, "no file parts");
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

static void send_file_upload(int fd, const char *root, const hreq *req) {
  char dir[TD_TMSYS_PATH_MAX];
  char overwrite_text[8];
  if (query_value(req->query, "path", dir, sizeof(dir)) != TD_OK ||
      query_value(req->query, "overwrite", overwrite_text,
                  sizeof(overwrite_text)) != TD_OK) {
    send_error(fd, 400, "INVALID_PATH");
    return;
  }
  int overwrite = strcmp(overwrite_text, "1") == 0;
  upload_part parts[UPLOAD_PARTS_MAX];
  size_t count = 0;
  char err[160];
  if (parse_multipart(req, parts, &count, err, sizeof(err)) != TD_OK) {
    send_error(fd, 400, "INVALID_UPLOAD");
    return;
  }
  /* Preflight names and conflicts so a request never half-commits. */
  char abs[4096];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, dir, 1, 0, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    send_error(fd, 400, "INVALID_PATH");
    return;
  }
  struct stat st;
  if (stat(abs, &st) != 0 || !S_ISDIR(st.st_mode)) {
    send_error(fd, 404, "NOT_FOUND");
    return;
  }
  for (size_t i = 0; i < count; i++) {
    if (!td_tmsys_entry_name_valid(parts[i].name)) {
      send_error(fd, 400, "INVALID_NAME");
      return;
    }
    for (size_t k = 0; k < i; k++) {
      if (strcmp(parts[k].name, parts[i].name) == 0) {
        send_error(fd, 409, "EXISTS");
        return;
      }
    }
    char target[4096];
    int n = snprintf(target, sizeof(target), "%s/%s", abs, parts[i].name);
    if (n < 0 || (size_t)n >= sizeof(target)) {
      send_error(fd, 400, "INVALID_NAME");
      return;
    }
    if (!overwrite && lstat(target, &st) == 0) {
      send_error(fd, 409, "EXISTS");
      return;
    }
  }
  for (size_t i = 0; i < count; i++) {
    if (td_tmsys_write_upload(root, dir, parts[i].name, parts[i].data,
                              parts[i].len, overwrite, err, sizeof(err)) !=
        TD_OK) {
      int status = status_for_err(err);
      send_error(fd, status, code_for(status));
      return;
    }
  }
  char *body = malloc(512 + count * 160);
  if (body == NULL) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jbuf j;
  jb_init(&j, body, 512 + count * 160);
  jb_printf(&j, "{\"uploaded\":[");
  for (size_t i = 0; i < count; i++) {
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"name\":");
    jb_str(&j, parts[i].name);
    jb_printf(&j, ",\"size\":%zu}", parts[i].len);
  }
  jb_printf(&j, "]}");
  if (j.failed) {
    free(body);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 201, body);
  free(body);
}

static int js_bool(const char **pp, int *out) {
  const char *p = js_ws(*pp);
  if (strncmp(p, "true", 4) == 0) {
    *out = 1;
    *pp = p + 4;
    return TD_OK;
  }
  if (strncmp(p, "false", 5) == 0) {
    *out = 0;
    *pp = p + 5;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

static void startup_meta(const td_tmsys_startup_entry *e, const char *tool_root,
                         char *session, size_t sesscap, int *running) {
  (void)td_tmsys_startup_session(e->id, session, sesscap);
  *running = 0;
  (void)td_tmsys_tmux_session_running(session, tool_root, running, NULL, 0);
}

static void send_startup_list(int fd, const char *data_dir,
                              const char *tool_root) {
  td_tmsys_startup startup;
  char err[128];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  size_t cap = 512 + startup.count * 1024;
  char *body = malloc(cap);
  if (body == NULL) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jbuf j;
  jb_init(&j, body, cap);
  jb_printf(&j, "{\"entries\":[");
  for (size_t i = 0; i < startup.count; i++) {
    const td_tmsys_startup_entry *e = &startup.entries[i];
    char session[TD_TMSYS_NAME_MAX];
    char attach[TD_TMSYS_NAME_MAX + 32];
    int running = 0;
    startup_meta(e, tool_root, session, sizeof(session), &running);
    snprintf(attach, sizeof(attach), "tmux -L tmsystem attach -t %s", session);
    if (i != 0) {
      jb_printf(&j, ",");
    }
    jb_printf(&j, "{\"id\":");
    jb_str(&j, e->id);
    jb_printf(&j, ",\"name\":");
    jb_str(&j, e->name);
    jb_printf(&j, ",\"command\":");
    jb_str(&j, e->command);
    jb_printf(&j, ",\"cwd\":");
    jb_str(&j, e->cwd);
    jb_printf(&j, ",\"enabled\":%s,\"running\":%s,\"created\":%lld,"
                 "\"session\":",
              e->enabled ? "true" : "false", running ? "true" : "false",
              e->created);
    jb_str(&j, session);
    jb_printf(&j, ",\"attachCommand\":");
    jb_str(&j, attach);
    jb_printf(&j, "}");
  }
  jb_printf(&j, "]}");
  if (j.failed) {
    free(body);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 200, body);
  free(body);
}

static void send_startup_add(int fd, const char *data_dir, const hreq *req) {
  char name[TD_TMSYS_NAME_MAX] = "";
  char command[TD_TMSYS_ARG_MAX * 2] = "";
  char cwd[TD_TMSYS_PATH_MAX] = "";
  const char *p = js_ws(req->body != NULL ? req->body : "");
  if (js_expect(&p, '{') != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  p = js_ws(p);
  if (*p == '}') {
    send_error(fd, 400, "INVALID");
    return;
  }
  for (;;) {
    char key[32];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      send_error(fd, 400, "INVALID");
      return;
    }
    if (strcmp(key, "name") == 0) {
      if (js_string(&p, name, sizeof(name)) != TD_OK) {
        send_error(fd, 400, "INVALID");
        return;
      }
    } else if (strcmp(key, "command") == 0) {
      if (js_string(&p, command, sizeof(command)) != TD_OK) {
        send_error(fd, 400, "INVALID");
        return;
      }
    } else if (strcmp(key, "cwd") == 0) {
      if (js_string(&p, cwd, sizeof(cwd)) != TD_OK) {
        send_error(fd, 400, "INVALID");
        return;
      }
    } else if (js_skip(&p) != TD_OK) {
      send_error(fd, 400, "INVALID");
      return;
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
    send_error(fd, 400, "INVALID");
    return;
  }
  td_tmsys_startup startup;
  char err[128];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  char id[TD_TMSYS_STARTUP_ID];
  if (td_tmsys_startup_add(&startup, name, command, cwd, id, sizeof(id)) !=
      TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  if (td_tmsys_startup_save(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"id\":");
  jb_str(&j, id);
  jb_printf(&j, "}");
  send_json(fd, 201, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

static void send_startup_run(int fd, const char *data_dir,
                             const char *files_root, const char *tool_root,
                             const char *id) {
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  if (td_tmsys_startup_find(&startup, id) < 0) {
    send_error(fd, 404, "ENTRY_NOT_FOUND");
    return;
  }
  if (td_tmsys_startup_run(&startup, id, files_root, tool_root, err,
                           sizeof(err)) != TD_OK) {
    if (strstr(err, "already running") != NULL) {
      send_error(fd, 409, "ALREADY_RUNNING");
      return;
    }
    int status = strstr(err, "not found") != NULL ? 404 : 400;
    if (strstr(err, "tmux is not available") != NULL) {
      status = 503;
    }
    send_error(fd, status, status == 404 ? "ENTRY_NOT_FOUND" : "RUN_FAILED");
    return;
  }
  char session[TD_TMSYS_NAME_MAX];
  (void)td_tmsys_startup_session(id, session, sizeof(session));
  char body[256];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"started\":true,\"session\":");
  jb_str(&j, session);
  jb_printf(&j, "}");
  send_json(fd, 201, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

static void send_startup_update(int fd, const char *data_dir,
                                const char *tool_root, const char *id,
                                const hreq *req) {
  if (!request_json_ok(req)) {
    send_error(fd, 413, "TOO_LARGE");
    return;
  }
  const char *p = js_ws(req->body != NULL ? req->body : "");
  char key[32];
  int enabled = 0;
  if (js_expect(&p, '{') != TD_OK || js_string(&p, key, sizeof(key)) != TD_OK ||
      strcmp(key, "enabled") != 0 || js_expect(&p, ':') != TD_OK ||
      js_bool(&p, &enabled) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  p = js_ws(p);
  if (*p != '}') {
    send_error(fd, 400, "INVALID");
    return;
  }
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  int idx = td_tmsys_startup_find(&startup, id);
  if (idx < 0) {
    send_error(fd, 404, "ENTRY_NOT_FOUND");
    return;
  }
  if (td_tmsys_startup_set_enabled(&startup, id, enabled) != TD_OK ||
      td_tmsys_startup_save(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  const td_tmsys_startup_entry *e = &startup.entries[idx];
  char session[TD_TMSYS_NAME_MAX];
  int running = 0;
  startup_meta(e, tool_root, session, sizeof(session), &running);
  char body[512];
  jbuf j;
  jb_init(&j, body, sizeof(body));
  jb_printf(&j, "{\"id\":");
  jb_str(&j, e->id);
  jb_printf(&j, ",\"enabled\":%s,\"running\":%s,\"session\":",
            e->enabled ? "true" : "false", running ? "true" : "false");
  jb_str(&j, session);
  jb_printf(&j, "}");
  send_json(fd, 200, j.failed ? "{\"error\":\"INTERNAL\"}" : body);
}

static void send_startup_delete(int fd, const char *data_dir, const char *id) {
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  if (td_tmsys_startup_remove(&startup, id) != TD_OK) {
    send_error(fd, 404, "ENTRY_NOT_FOUND");
    return;
  }
  if (td_tmsys_startup_save(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 200, "{\"deleted\":true}");
}

static void send_startup_stop(int fd, const char *data_dir,
                              const char *tool_root, const char *id) {
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  if (td_tmsys_startup_find(&startup, id) < 0) {
    send_error(fd, 404, "ENTRY_NOT_FOUND");
    return;
  }
  char session[TD_TMSYS_NAME_MAX];
  if (td_tmsys_startup_session(id, session, sizeof(session)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  int running = 0;
  if (td_tmsys_tmux_session_running(session, tool_root, &running, err,
                                    sizeof(err)) != TD_OK) {
    send_error(fd, 400, "INVALID");
    return;
  }
  if (!running) {
    send_error(fd, 409, "NOT_RUNNING");
    return;
  }
  td_tmsys_argv args;
  memset(&args, 0, sizeof(args));
  if (td_tmsys_tmux_kill(&args, session) != TD_OK ||
      td_tmsys_tmux_run(&args, tool_root, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "TMUX_FAILED");
    return;
  }
  send_json(fd, 200, "{\"stopped\":true}");
}

static void send_startup_output(int fd, const char *data_dir,
                                const char *tool_root, const char *id) {
  td_tmsys_startup startup;
  char err[256];
  if (td_tmsys_startup_load(data_dir, &startup, err, sizeof(err)) != TD_OK) {
    send_error(fd, 500, "INTERNAL");
    return;
  }
  if (td_tmsys_startup_find(&startup, id) < 0) {
    send_error(fd, 404, "ENTRY_NOT_FOUND");
    return;
  }
  char *text = NULL;
  size_t len = 0;
  if (td_tmsys_startup_output(&startup, id, tool_root, &text, &len, err,
                              sizeof(err)) != TD_OK) {
    if (strstr(err, "not running") != NULL) {
      send_error(fd, 409, "NOT_RUNNING");
    } else if (strstr(err, "not found") != NULL) {
      send_error(fd, 404, "ENTRY_NOT_FOUND");
    } else {
      send_error(fd, 500, "TMUX_FAILED");
    }
    return;
  }
  size_t cap = 128 + len * 6;
  char *body = malloc(cap);
  if (body == NULL) {
    free(text);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  jbuf j;
  jb_init(&j, body, cap);
  jb_printf(&j, "{\"running\":true,\"text\":");
  jb_str(&j, text != NULL ? text : "");
  jb_printf(&j, "}");
  free(text);
  if (j.failed) {
    free(body);
    send_error(fd, 500, "INTERNAL");
    return;
  }
  send_json(fd, 200, body);
  free(body);
}

static void handle_client(int fd, const char *data_dir, const char *files_root,
                          const char *tool_root) {
  hreq req;
  int rc = read_request(fd, &req);
  if (rc != TD_OK) {
    send_error(fd, 400, "BAD_REQUEST");
    return;
  }
  if (!host_is_loopback(req.host) || !origin_is_loopback(req.origin)) {
    send_error(fd, 403, "FORBIDDEN");
  } else if (strcmp(req.method, "GET") == 0 &&
             strcmp(req.path, "/api/health") == 0) {
    send_json(fd, 200, "{\"ok\":true,\"files\":true,\"startup\":true}");
  } else if (strcmp(req.method, "GET") == 0 &&
             strcmp(req.path, "/api/startup") == 0) {
    send_startup_list(fd, data_dir, tool_root);
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/startup") == 0) {
    send_startup_add(fd, data_dir, &req);
  } else if (strncmp(req.path, "/api/startup/", 13) == 0) {
    const char *id = req.path + 13;
    const char *slash = strchr(id, '/');
    char ident[TD_TMSYS_STARTUP_ID];
    size_t n = slash != NULL ? (size_t)(slash - id) : strlen(id);
    if (n == 0 || n >= sizeof(ident)) {
      send_error(fd, 404, "NOT_FOUND");
    } else {
      memcpy(ident, id, n);
      ident[n] = '\0';
      if (slash == NULL && strcmp(req.method, "PATCH") == 0) {
        send_startup_update(fd, data_dir, tool_root, ident, &req);
      } else if (slash == NULL && strcmp(req.method, "DELETE") == 0) {
        send_startup_delete(fd, data_dir, ident);
      } else if (slash != NULL && strcmp(slash, "/run") == 0 &&
                 strcmp(req.method, "POST") == 0) {
        send_startup_run(fd, data_dir, files_root, tool_root, ident);
      } else if (slash != NULL && strcmp(slash, "/stop") == 0 &&
                 strcmp(req.method, "POST") == 0) {
        send_startup_stop(fd, data_dir, tool_root, ident);
      } else if (slash != NULL && strcmp(slash, "/output") == 0 &&
                 strcmp(req.method, "GET") == 0) {
        send_startup_output(fd, data_dir, tool_root, ident);
      } else {
        send_error(fd, 404, "NOT_FOUND");
      }
    }
  } else if (strcmp(req.method, "GET") == 0 &&
             strcmp(req.path, "/api/files") == 0) {
    char rel[TD_TMSYS_PATH_MAX];
    if (query_value(req.query, "path", rel, sizeof(rel)) != TD_OK) {
      send_error(fd, 400, "INVALID_PATH");
    } else {
      send_listing(fd, files_root, rel);
    }
  } else if (strcmp(req.method, "GET") == 0 &&
             strcmp(req.path, "/api/files/content") == 0) {
    char rel[TD_TMSYS_PATH_MAX];
    if (query_value(req.query, "path", rel, sizeof(rel)) != TD_OK) {
      send_error(fd, 400, "INVALID_PATH");
    } else {
      send_file_content(fd, files_root, rel);
    }
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/files/create") == 0) {
    send_file_create(fd, files_root, &req);
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/files/save") == 0) {
    send_file_save(fd, files_root, &req);
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/files/mkdir") == 0) {
    send_file_mkdir(fd, files_root, &req);
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/files/rename") == 0) {
    send_file_rename(fd, files_root, &req);
  } else if (strcmp(req.method, "DELETE") == 0 &&
             strcmp(req.path, "/api/files") == 0) {
    send_file_delete(fd, files_root, req.query);
  } else if (strcmp(req.method, "POST") == 0 &&
             strcmp(req.path, "/api/files/upload") == 0) {
    send_file_upload(fd, files_root, &req);
  } else if (strcmp(req.path, "/api/health") == 0 ||
             strcmp(req.path, "/api/startup") == 0 ||
             strncmp(req.path, "/api/startup/", 13) == 0 ||
             strcmp(req.path, "/api/files") == 0 ||
             strcmp(req.path, "/api/files/content") == 0 ||
             strcmp(req.path, "/api/files/create") == 0 ||
             strcmp(req.path, "/api/files/save") == 0 ||
             strcmp(req.path, "/api/files/mkdir") == 0 ||
             strcmp(req.path, "/api/files/rename") == 0 ||
             strcmp(req.path, "/api/files/upload") == 0) {
    send_error(fd, 405, "METHOD_NOT_ALLOWED");
  } else {
    send_error(fd, 404, "NOT_FOUND");
  }
  free(req.body);
}

int td_tmsys_http_serve(int listen_fd, const char *data_dir,
                        const char *files_root, const char *tool_root) {
  if (listen_fd < 0 || data_dir == NULL || files_root == NULL) {
    return TD_ERR_INVALID;
  }
  g_stop = 0;
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  signal(SIGPIPE, SIG_IGN);
  /* Reference server runs enabled startup entries on boot; failures are
   * per-entry and must not stop the API from serving. */
  td_tmsys_startup boot;
  if (td_tmsys_startup_load(data_dir, &boot, NULL, 0) == TD_OK && boot.count > 0) {
    td_tmsys_boot_stats stats;
    (void)td_tmsys_startup_boot_run(&boot, files_root, tool_root, &stats, NULL,
                                    0);
  }
  while (!g_stop) {
    struct pollfd pfd;
    pfd.fd = listen_fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, 500);
    if (pr <= 0) {
      continue;
    }
    int client = accept(listen_fd, NULL, NULL);
    if (client < 0) {
      continue;
    }
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    handle_client(client, data_dir, files_root,
                  tool_root != NULL && tool_root[0] != '\0' ? tool_root : NULL);
    close(client);
  }
  return TD_OK;
}
