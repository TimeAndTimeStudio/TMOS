/* td-tmc-http.c — TMC native loopback JSON API.
 *
 * Routes:
 *   GET  /api/health
 *   GET  /api/apps                     (App Center catalog, blacklist applied)
 *   POST /api/launch                   {"id":"..."} -> spawn plan (not executed)
 *   GET/POST /api/blacklist            {"ids":["..."]}
 *   GET  /api/mirrors
 *   POST /api/mirrors/plan             {"preset":"official"}
 *   GET  /api/wallpapers               (catalog + saved config)
 *   POST /api/wallpapers/desktop       {"assignments":[{"displayId","id","fit"}]}
 */
#include "td-tmc.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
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
#define HTTP_MAX_BODY (1024 * 1024)
#define STATE_MAX_FILE (1024 * 1024)

static volatile sig_atomic_t g_stop;
static const char *g_web_root;

static int serve_static(int fd, const char *path);
static const char *content_type_for(const char *path);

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
  char query[512];
  char host[256];
  char origin[256];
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
        if (ci_equal(line, "Host")) {
          snprintf(req->host, sizeof(req->host), "%.*s",
                   (int)(sizeof(req->host) - 1), value);
        } else if (ci_equal(line, "Origin")) {
          snprintf(req->origin, sizeof(req->origin), "%.*s",
                   (int)(sizeof(req->origin) - 1), value);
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
    case 202: return "Accepted";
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

/* --- state files --------------------------------------------------- */

static char *read_file_all(const char *path, size_t max, size_t *len_out) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return NULL;
  }
  char *buf = malloc(max + 1);
  if (buf == NULL) {
    fclose(f);
    return NULL;
  }
  size_t n = fread(buf, 1, max, f);
  int failed = ferror(f);
  fclose(f);
  if (failed) {
    free(buf);
    return NULL;
  }
  buf[n] = '\0';
  if (len_out != NULL) {
    *len_out = n;
  }
  return buf;
}

static int write_file_atomic(const char *path, const char *data) {
  char dir[4096];
  snprintf(dir, sizeof(dir), "%s", path);
  char *slash = strrchr(dir, '/');
  if (slash != NULL && slash != dir) {
    *slash = '\0';
    size_t n = strlen(dir);
    for (size_t i = 1; i <= n; i++) {
      if (i != n && dir[i] != '/') {
        continue;
      }
      char c = dir[i];
      dir[i] = '\0';
      mkdir(dir, 0700);
      dir[i] = c;
    }
  }
  char temp[4096];
  int m = snprintf(temp, sizeof(temp), "%s.%ld.tmp", path, (long)getpid());
  if (m < 0 || (size_t)m >= sizeof(temp)) {
    return TD_ERR_INVALID;
  }
  int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  size_t len = strlen(data);
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, data + done, len - done);
    if (w <= 0) {
      close(fd);
      remove(temp);
      return TD_ERR_IO;
    }
    done += (size_t)w;
  }
  close(fd);
  if (rename(temp, path) != 0) {
    remove(temp);
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int path_join(char *out, size_t cap, const char *dir, const char *name) {
  size_t d = strlen(dir);
  while (d > 1 && dir[d - 1] == '/') {
    d--;
  }
  int n = snprintf(out, cap, "%.*s/%s", (int)d, dir, name);
  return n < 0 || (size_t)n >= cap ? TD_ERR_INVALID : TD_OK;
}

static size_t load_blacklist(const char *state_dir, char ids[][TD_TMC_ID_MAX],
                             size_t max) {
  char path[4096];
  if (path_join(path, sizeof(path), state_dir, "blacklist.json") != TD_OK) {
    return 0;
  }
  size_t len = 0;
  char *text = read_file_all(path, STATE_MAX_FILE, &len);
  if (text == NULL) {
    return 0;
  }
  size_t count = 0;
  (void)td_tmc_blacklist_parse(text, ids, max, &count);
  free(text);
  return count;
}

static int save_blacklist(const char *state_dir, char ids[][TD_TMC_ID_MAX],
                          size_t count) {
  char path[4096];
  if (path_join(path, sizeof(path), state_dir, "blacklist.json") != TD_OK) {
    return TD_ERR_INVALID;
  }
  jbuf j;
  char buf[8192];
  jb_init(&j, buf, sizeof(buf));
  jb_printf(&j, "[");
  for (size_t i = 0; i < count; i++) {
    if (i > 0) {
      jb_printf(&j, ",");
    }
    jb_str(&j, ids[i]);
  }
  jb_printf(&j, "]");
  if (j.failed) {
    return TD_ERR_NOMEM;
  }
  return write_file_atomic(path, buf);
}

static size_t load_catalog(const char *state_dir, td_tmc_wallpaper *items,
                           size_t max) {
  char path[4096];
  if (path_join(path, sizeof(path), state_dir, "wallpapers.json") != TD_OK) {
    return 0;
  }
  char *text = read_file_all(path, STATE_MAX_FILE, NULL);
  if (text == NULL) {
    return 0;
  }
  size_t count = 0;
  (void)td_tmc_wallpaper_catalog_parse(text, items, max, &count);
  free(text);
  return count;
}

/* Saved config assignments (id/displayId/fit) are read back for GET. */
typedef struct {
  char display_id[TD_TMC_DISPLAY_ID_MAX];
  char id[TD_TMC_WP_ID_MAX];
  char fit[8];
} saved_assign;

typedef struct {
  saved_assign items[TD_TMC_WP_MAX];
  size_t count;
} saved_config;

static void load_wallpaper_config(const char *state_dir, saved_config *cfg) {
  memset(cfg, 0, sizeof(*cfg));
  char path[4096];
  if (path_join(path, sizeof(path), state_dir, "wallpaper.json") != TD_OK) {
    return;
  }
  char *text = read_file_all(path, STATE_MAX_FILE, NULL);
  if (text == NULL) {
    return;
  }
  const char *p = js_ws(text);
  if (*p != '{') {
    free(text);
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
    if (strcmp(key, "assignments") == 0 && *p == '[') {
      p++;
      for (;;) {
        p = js_ws(p);
        if (*p == ']' || *p == '\0') {
          break;
        }
        if (*p != '{' || cfg->count >= TD_TMC_WP_MAX) {
          break;
        }
        p++;
        saved_assign *a = &cfg->items[cfg->count];
        for (;;) {
          p = js_ws(p);
          if (*p == '}') {
            p++;
            break;
          }
          char fkey[64];
          if (js_string(&p, fkey, sizeof(fkey)) != TD_OK ||
              js_expect(&p, ':') != TD_OK) {
            goto done;
          }
          p = js_ws(p);
          if (*p == '"') {
            char val[512];
            if (js_string(&p, val, sizeof(val)) != TD_OK) {
              goto done;
            }
            if (strcmp(fkey, "displayId") == 0) {
              snprintf(a->display_id, sizeof(a->display_id), "%.*s",
                       (int)(sizeof(a->display_id) - 1), val);
            } else if (strcmp(fkey, "id") == 0) {
              snprintf(a->id, sizeof(a->id), "%.*s",
                       (int)(sizeof(a->id) - 1), val);
            } else if (strcmp(fkey, "fit") == 0) {
              snprintf(a->fit, sizeof(a->fit), "%.*s",
                       (int)(sizeof(a->fit) - 1), val);
            }
          } else if (js_skip(&p) != TD_OK) {
            goto done;
          }
          p = js_ws(p);
          if (*p == ',') {
            p++;
          }
        }
        if (a->display_id[0] != '\0') {
          cfg->count++;
        }
        p = js_ws(p);
        if (*p == ',') {
          p++;
        }
      }
    } else if (js_skip(&p) != TD_OK) {
      break;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
  }
done:
  free(text);
}

/* --- App Center catalog -------------------------------------------- */

typedef struct {
  td_tmc_app *items;
  size_t count;
  size_t cap;
} app_list;

static int app_push(app_list *list, const td_tmc_app *app) {
  if (list->count == list->cap) {
    size_t cap = list->cap == 0 ? 16 : list->cap * 2;
    td_tmc_app *items = realloc(list->items, cap * sizeof(*items));
    if (items == NULL) {
      return TD_ERR_NOMEM;
    }
    list->items = items;
    list->cap = cap;
  }
  list->items[list->count++] = *app;
  return TD_OK;
}

/* add .desktop files from a directory tree */
static int scan_desktop(const char *root, const char *dir, int depth,
                        app_list *apps) {
  if (depth > 12) {
    return TD_OK;
  }
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_OK;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    char path[4096];
    if (path_join(path, sizeof(path), dir, ent->d_name) != TD_OK) {
      continue;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      int rc = scan_desktop(root, path, depth + 1, apps);
      if (rc != TD_OK) {
        closedir(d);
        return rc;
      }
      continue;
    }
    size_t n = strlen(ent->d_name);
    if (n < 8 || strcmp(ent->d_name + n - 8, ".desktop") != 0) {
      continue;
    }
    char id[192];
    if (td_tmc_desktop_id(root, path, id, sizeof(id)) != TD_OK) {
      continue;
    }
    char *text = read_file_all(path, 65536, NULL);
    if (text == NULL) {
      continue;
    }
    const char *locale = getenv("LC_MESSAGES");
    if (locale == NULL || locale[0] == '\0') {
      locale = getenv("LANG");
    }
    if (locale == NULL) {
      locale = "en";
    }
    td_tmc_app app;
    int rc = td_tmc_desktop_parse(text, strlen(text), id, locale,
                                  getenv("XDG_CURRENT_DESKTOP"), &app);
    free(text);
    if (rc == TD_OK && app_push(apps, &app) != TD_OK) {
      closedir(d);
      return TD_ERR_NOMEM;
    }
  }
  closedir(d);
  return TD_OK;
}

static int cmp_app(const void *a, const void *b) {
  return strcmp(((const td_tmc_app *)a)->id, ((const td_tmc_app *)b)->id);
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

/* --- body parsers -------------------------------------------------- */

static int parse_id_body(const char *body, char *id, size_t cap) {
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "id") == 0 && *p == '"') {
      if (js_string(&p, id, cap) != TD_OK) {
        return TD_ERR_INVALID;
      }
      found = 1;
    } else if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return found ? TD_OK : TD_ERR_INVALID;
}

static int parse_ids_body(const char *body, char ids[][TD_TMC_ID_MAX],
                          size_t max, size_t *count) {
  *count = 0;
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "ids") == 0 && *p == '[') {
      found = 1;
      p++;
      for (;;) {
        p = js_ws(p);
        if (*p == ']') {
          p++;
          break;
        }
        char value[TD_TMC_ID_MAX];
        if (js_string(&p, value, sizeof(value)) != TD_OK) {
          return TD_ERR_INVALID;
        }
        if (*count < max) {
          snprintf(ids[*count], TD_TMC_ID_MAX, "%s", value);
          (*count)++;
        }
        p = js_ws(p);
        if (*p == ',') {
          p++;
        }
      }
    } else if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return found ? TD_OK : TD_ERR_INVALID;
}

static int parse_preset_body(const char *body, char *preset, size_t cap) {
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "preset") == 0 && *p == '"') {
      if (js_string(&p, preset, cap) != TD_OK) {
        return TD_ERR_INVALID;
      }
      found = 1;
    } else if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return found ? TD_OK : TD_ERR_INVALID;
}

/* {"assignments":[{"displayId":"DP-1","id":"...","fit":"cover"}]} */
static int parse_assign_body(const char *body, td_tmc_assignment_input *inputs,
                             char display_storage[][TD_TMC_DISPLAY_ID_MAX],
                             char id_storage[][TD_TMC_WP_ID_MAX],
                             char fit_storage[][8], size_t max,
                             size_t *count) {
  *count = 0;
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "assignments") == 0 && *p == '[') {
      found = 1;
      p++;
      for (;;) {
        p = js_ws(p);
        if (*p == ']') {
          p++;
          break;
        }
        if (*p != '{' || *count >= max) {
          return TD_ERR_INVALID;
        }
        p++;
        size_t index = *count;
        display_storage[index][0] = '\0';
        id_storage[index][0] = '\0';
        fit_storage[index][0] = '\0';
        for (;;) {
          p = js_ws(p);
          if (*p == '}') {
            p++;
            break;
          }
          char fkey[64];
          if (js_string(&p, fkey, sizeof(fkey)) != TD_OK ||
              js_expect(&p, ':') != TD_OK) {
            return TD_ERR_INVALID;
          }
          p = js_ws(p);
          if (*p == '"') {
            char val[256];
            if (js_string(&p, val, sizeof(val)) != TD_OK) {
              return TD_ERR_INVALID;
            }
            if (strcmp(fkey, "displayId") == 0) {
              snprintf(display_storage[index], TD_TMC_DISPLAY_ID_MAX, "%.*s",
                       TD_TMC_DISPLAY_ID_MAX - 1, val);
            } else if (strcmp(fkey, "id") == 0) {
              snprintf(id_storage[index], TD_TMC_WP_ID_MAX, "%.*s",
                       TD_TMC_WP_ID_MAX - 1, val);
            } else if (strcmp(fkey, "fit") == 0) {
              snprintf(fit_storage[index], 8, "%.*s", 7, val);
            }
          } else if (js_skip(&p) != TD_OK) {
            return TD_ERR_INVALID;
          }
          p = js_ws(p);
          if (*p == ',') {
            p++;
          }
        }
        inputs[*count].display_id = display_storage[index];
        inputs[*count].id = id_storage[index];
        inputs[*count].fit =
            fit_storage[index][0] != '\0' ? fit_storage[index] : NULL;
        (*count)++;
        p = js_ws(p);
        if (*p == ',') {
          p++;
        }
      }
    } else if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return found ? TD_OK : TD_ERR_INVALID;
}

/* --- stop execution ------------------------------------------------- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* Re-read /proc and confirm uid + classification before signalling. */
static int revalidate_target(int pid, unsigned long uid,
                             const td_tmc_app_def *app, const char *kind,
                             td_tmc_proc_info *info_out) {
  td_tmc_proc proc;
  if (td_tmc_read_proc(pid, uid, &proc) != TD_OK) {
    return 0;
  }
  td_tmc_proc_info info;
  info.args = proc.arg_ptrs;
  info.argc = proc.argc;
  snprintf(info.exe, sizeof(info.exe), "%s", proc.exe);
  snprintf(info.cwd, sizeof(info.cwd), "%s", proc.cwd);
  const char *found = td_tmc_identify(&info, app);
  if (found == NULL || strcmp(found, kind) != 0) {
    return 0;
  }
  if (info_out != NULL) {
    *info_out = info;
  }
  return 1;
}

/* Safety scope: only manage processes that live under this catalog root.
 * This keeps a test/alternate instance from signalling the live desktop's
 * installation. */
static int prefix_inside(const char *root, const char *path) {
  size_t rl = strlen(root);
  while (rl > 1 && root[rl - 1] == '/') {
    rl--;
  }
  if (strncmp(path, root, rl) != 0) {
    return 0;
  }
  return path[rl] == '\0' || path[rl] == '/';
}

static int target_in_apps_dir(const td_tmc_proc_info *info,
                              const char *apps_dir) {
  if (prefix_inside(apps_dir, info->exe) || prefix_inside(apps_dir, info->cwd)) {
    return 1;
  }
  for (size_t i = 0; i < info->argc; i++) {
    const char *arg = info->args[i];
    char candidate[4096];
    if (arg == NULL) {
      continue;
    }
    if (arg[0] == '/') {
      snprintf(candidate, sizeof(candidate), "%s", arg);
    } else {
      snprintf(candidate, sizeof(candidate), "%s/%s", info->cwd, arg);
    }
    if (prefix_inside(apps_dir, candidate)) {
      return 1;
    }
  }
  return 0;
}

static int parse_stop_body(const char *body, char *id, size_t cap,
                           int *timeout_ms) {
  *timeout_ms = -1;
  const char *p = js_ws(body);
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  int found = 0;
  for (;;) {
    p = js_ws(p);
    if (*p == '}') {
      break;
    }
    char key[64];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (strcmp(key, "id") == 0 && *p == '"') {
      if (js_string(&p, id, cap) != TD_OK) {
        return TD_ERR_INVALID;
      }
      found = 1;
    } else if (strcmp(key, "timeoutMs") == 0) {
      char *end = NULL;
      long value = strtol(p, &end, 10);
      if (end == p) {
        return TD_ERR_INVALID;
      }
      p = end;
      if (value < 0) {
        return TD_ERR_INVALID;
      }
      *timeout_ms = (int)value;
    } else if (js_skip(&p) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      break;
    }
    return TD_ERR_INVALID;
  }
  return found ? TD_OK : TD_ERR_INVALID;
}

/* --- routing ------------------------------------------------------- */

static void append_app(jbuf *j, const td_tmc_app *app, const char *managed) {
  jb_printf(j, "{\"id\":");
  jb_str(j, app->id);
  jb_printf(j, ",\"name\":");
  jb_str(j, app->name);
  jb_printf(j, ",\"comment\":");
  jb_str(j, app->comment);
  jb_printf(j, ",\"icon\":");
  jb_str(j, app->icon);
  jb_printf(j, ",\"categories\":[");
  {
    const char *p = app->categories;
    int first = 1;
    while (*p != '\0') {
      while (*p == ';') {
        p++;
      }
      const char *start = p;
      while (*p != '\0' && *p != ';') {
        p++;
      }
      if (p == start) {
        break;
      }
      char item[128];
      size_t n = (size_t)(p - start);
      if (n >= sizeof(item)) {
        n = sizeof(item) - 1;
      }
      memcpy(item, start, n);
      item[n] = '\0';
      if (!first) {
        jb_printf(j, ",");
      }
      jb_str(j, item);
      first = 0;
    }
  }
  jb_printf(j, "],\"workingDirectory\":\"\",\"iconUrl\":null,"
               "\"terminal\":%d,\"managedAppId\":",
            app->terminal);
  if (managed != NULL) {
    jb_str(j, managed);
  } else {
    jb_printf(j, "null");
  }
  jb_printf(j, "}");
}

static void handle_client(int fd, const char *apps_dir, const char *state_dir) {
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
  if (!is_get && req.origin[0] != '\0' && strcmp(req.origin, "null") != 0 &&
      strncmp(req.origin, "http://127.0.0.1", 16) != 0 &&
      strncmp(req.origin, "http://localhost", 16) != 0) {
    send_error(fd, 403, "FORBIDDEN_ORIGIN");
    free(req.body);
    return;
  }

  static char out[1024 * 1024];
  jbuf j;
  jb_init(&j, out, sizeof(out));
  int status = 200;
  int matched = 1;

  if (strcmp(req.path, "/api/health") == 0 && is_get) {
    jb_printf(&j, "{\"ok\":true}");
  } else if (strcmp(req.path, "/api/apps") == 0 && is_get) {
    app_list apps = {0};
    if (scan_desktop(apps_dir, apps_dir, 0, &apps) != TD_OK) {
      free(apps.items);
      send_error(fd, 500, "CATALOG_FAILED");
      free(req.body);
      return;
    }
    qsort(apps.items, apps.count, sizeof(*apps.items), cmp_app);
    char blocked[TD_TMC_WP_MAX][TD_TMC_ID_MAX];
    size_t blocked_count =
        load_blacklist(state_dir, blocked, TD_TMC_WP_MAX);
    jb_printf(&j, "{\"apps\":[");
    size_t written = 0;
    for (size_t i = 0; i < apps.count; i++) {
      if (td_tmc_blacklist_contains(
              (const char(*)[TD_TMC_ID_MAX])blocked, blocked_count,
              apps.items[i].id)) {
        continue;
      }
      if (written++ > 0) {
        jb_printf(&j, ",");
      }
      const char *managed = td_tmc_managed_id(apps.items[i].exec);
      append_app(&j, &apps.items[i], managed);
    }
    jb_printf(&j, "],\"count\":%zu}", written);
    free(apps.items);
  } else if (strcmp(req.path, "/api/launch") == 0 && !is_get) {
    char id[TD_TMC_ID_MAX];
    if (parse_id_body(req.body, id, sizeof(id)) != TD_OK) {
      send_error(fd, 400, "INVALID_REQUEST");
      free(req.body);
      return;
    }
    app_list apps = {0};
    if (scan_desktop(apps_dir, apps_dir, 0, &apps) != TD_OK) {
      free(apps.items);
      send_error(fd, 500, "CATALOG_FAILED");
      free(req.body);
      return;
    }
    char blocked[TD_TMC_WP_MAX][TD_TMC_ID_MAX];
    size_t blocked_count = load_blacklist(state_dir, blocked, TD_TMC_WP_MAX);
    const td_tmc_app *found = NULL;
    for (size_t i = 0; i < apps.count; i++) {
      if (strcmp(apps.items[i].id, id) == 0) {
        found = &apps.items[i];
        break;
      }
    }
    if (found == NULL) {
      send_error(fd, 404, "APP_NOT_FOUND");
    } else if (td_tmc_blacklist_contains(
                   (const char(*)[TD_TMC_ID_MAX])blocked, blocked_count,
                   found->id)) {
      send_error(fd, 403, "BLACKLISTED");
    } else {
      char file[4096];
      char rel[512];
      snprintf(rel, sizeof(rel), "%s.desktop", found->id);
      if (path_join(file, sizeof(file), apps_dir, rel) != TD_OK) {
        send_error(fd, 500, "LAUNCH_PLAN_FAILED");
        free(apps.items);
        free(req.body);
        return;
      }
      td_tmc_launch plan;
      int prc = td_tmc_launch_plan(found, file, getenv("TERMINAL"), &plan);
      if (prc != TD_OK) {
        send_error(fd, 422, "LAUNCH_PLAN_FAILED");
      } else {
        td_tmc_desktop_env env;
        (void)td_tmc_build_desktop_env(
            getenv("XDG_RUNTIME_DIR"), (unsigned long)getuid(),
            getenv("XDG_SESSION_TYPE"), getenv("WAYLAND_DISPLAY"),
            getenv("DBUS_SESSION_BUS_ADDRESS"), &env);
        int pid = -1;
        int src = td_tmc_spawn_detached(&plan, &env, &pid);
        if (src != TD_OK || pid <= 0) {
          send_error(fd, 500, "SPAWN_FAILED");
        } else {
          jb_printf(&j, "{\"ok\":true,\"pid\":%d,\"name\":", pid);
          jb_str(&j, found->name);
          jb_printf(&j, ",\"command\":");
          jb_str(&j, plan.command);
          jb_printf(&j, ",\"args\":[");
          for (size_t i = 0; i < plan.argc; i++) {
            if (i > 0) {
              jb_printf(&j, ",");
            }
            jb_str(&j, plan.args[i]);
          }
          jb_printf(&j, "],\"cwd\":");
          jb_str(&j, plan.cwd);
          jb_printf(&j, ",\"managedAppId\":");
          if (plan.managed_id[0] != '\0') {
            jb_str(&j, plan.managed_id);
          } else {
            jb_printf(&j, "null");
          }
          jb_printf(&j, "}");
          status = 202;
        }
      }
    }
    free(apps.items);
  } else if (strcmp(req.path, "/api/blacklist") == 0 && is_get) {
    char ids[TD_TMC_WP_MAX][TD_TMC_ID_MAX];
    size_t count = load_blacklist(state_dir, ids, TD_TMC_WP_MAX);
    jb_printf(&j, "{\"ids\":[");
    for (size_t i = 0; i < count; i++) {
      if (i > 0) {
        jb_printf(&j, ",");
      }
      jb_str(&j, ids[i]);
    }
    jb_printf(&j, "]}");
  } else if (strcmp(req.path, "/api/blacklist") == 0 && !is_get) {
    char ids[TD_TMC_WP_MAX][TD_TMC_ID_MAX];
    size_t count = 0;
    if (parse_ids_body(req.body, ids, TD_TMC_WP_MAX, &count) != TD_OK) {
      send_error(fd, 400, "INVALID_REQUEST");
      free(req.body);
      return;
    }
    if (save_blacklist(state_dir, ids, count) != TD_OK) {
      send_error(fd, 500, "SAVE_FAILED");
    } else {
      jb_printf(&j, "{\"ok\":true,\"ids\":[");
      for (size_t i = 0; i < count; i++) {
        if (i > 0) {
          jb_printf(&j, ",");
        }
        jb_str(&j, ids[i]);
      }
      jb_printf(&j, "]}");
      status = 201;
    }
  } else if (strcmp(req.path, "/api/mirrors") == 0 && is_get) {
    jb_printf(&j, "{\"default\":");
    jb_str(&j, td_tmc_mirror_default());
    jb_printf(&j, ",\"mirrors\":[");
    for (size_t i = 0; i < td_tmc_mirror_count(); i++) {
      const td_tmc_mirror *m = td_tmc_mirror_at(i);
      if (i > 0) {
        jb_printf(&j, ",");
      }
      jb_printf(&j, "{\"id\":");
      jb_str(&j, m->id);
      jb_printf(&j, ",\"label\":");
      jb_str(&j, m->label);
      jb_printf(&j, "}");
    }
    jb_printf(&j, "]}");
  } else if (strcmp(req.path, "/api/mirrors/plan") == 0 && !is_get) {
    char preset[64];
    if (parse_preset_body(req.body, preset, sizeof(preset)) != TD_OK) {
      send_error(fd, 400, "INVALID_REQUEST");
      free(req.body);
      return;
    }
    static char content[16384];
    int prc = td_tmc_mirror_render(preset, content, sizeof(content));
    if (prc == TD_ERR_NOTFOUND) {
      send_error(fd, 404, "UNKNOWN_PRESET");
    } else if (prc != TD_OK) {
      send_error(fd, 500, "RENDER_FAILED");
    } else {
      jb_printf(&j, "{\"preset\":");
      jb_str(&j, preset);
      jb_printf(&j, ",\"content\":");
      jb_str(&j, content);
      jb_printf(&j, "}");
    }
  } else if (strcmp(req.path, "/api/wallpapers") == 0 && is_get) {
    td_tmc_wallpaper items[TD_TMC_WP_MAX];
    size_t item_count = load_catalog(state_dir, items, TD_TMC_WP_MAX);
    saved_config cfg;
    load_wallpaper_config(state_dir, &cfg);
    jb_printf(&j, "{\"items\":[");
    for (size_t i = 0; i < item_count; i++) {
      if (i > 0) {
        jb_printf(&j, ",");
      }
      jb_printf(&j, "{\"id\":");
      jb_str(&j, items[i].id);
      jb_printf(&j, ",\"name\":");
      jb_str(&j, items[i].name);
      jb_printf(&j, ",\"file\":");
      jb_str(&j, items[i].file);
      jb_printf(&j, ",\"kind\":");
      jb_str(&j, items[i].kind);
      jb_printf(&j, "}");
    }
    jb_printf(&j, "],\"config\":{\"assignments\":[");
    for (size_t i = 0; i < cfg.count; i++) {
      if (i > 0) {
        jb_printf(&j, ",");
      }
      jb_printf(&j, "{\"displayId\":");
      jb_str(&j, cfg.items[i].display_id);
      jb_printf(&j, ",\"id\":");
      jb_str(&j, cfg.items[i].id);
      jb_printf(&j, ",\"fit\":");
      jb_str(&j, cfg.items[i].fit[0] != '\0' ? cfg.items[i].fit : "cover");
      jb_printf(&j, "}");
    }
    jb_printf(&j, "]}}");
  } else if (strcmp(req.path, "/api/wallpapers/desktop") == 0 && !is_get) {
    td_tmc_wallpaper items[TD_TMC_WP_MAX];
    size_t item_count = load_catalog(state_dir, items, TD_TMC_WP_MAX);
    td_tmc_assignment_input inputs[TD_TMC_WP_MAX];
    char display_storage[TD_TMC_WP_MAX][TD_TMC_DISPLAY_ID_MAX];
    char id_storage[TD_TMC_WP_MAX][TD_TMC_WP_ID_MAX];
    char fit_storage[TD_TMC_WP_MAX][8];
    size_t input_count = 0;
    if (parse_assign_body(req.body, inputs, display_storage, id_storage,
                          fit_storage, TD_TMC_WP_MAX, &input_count) != TD_OK) {
      send_error(fd, 400, "INVALID_REQUEST");
      free(req.body);
      return;
    }
    td_tmc_wallpaper_config config;
    int nrc = td_tmc_wallpaper_normalize(items, item_count, inputs,
                                         input_count, &config);
    if (nrc == TD_ERR_INVALID) {
      send_error(fd, 400, "INVALID_CONFIG");
    } else if (nrc == TD_ERR_NOTFOUND) {
      send_error(fd, 404, "WALLPAPER_NOT_FOUND");
    } else if (nrc != TD_OK) {
      send_error(fd, 500, "CONFIG_FAILED");
    } else {
      char path[4096];
      unsigned long long revision = 0;
      if (path_join(path, sizeof(path), state_dir, "wallpaper.json") != TD_OK ||
          td_tmc_wallpaper_save(&config, path, 1, &revision) != TD_OK) {
        send_error(fd, 500, "SAVE_FAILED");
      } else {
        jb_printf(&j, "{\"ok\":true,\"revision\":%llu}", revision);
        status = 201;
      }
    }
  } else if (strcmp(req.path, "/api/services") == 0 && is_get) {
    size_t max = 256;
    td_tmc_proc *procs = calloc(max, sizeof(*procs));
    if (procs == NULL) {
      send_error(fd, 500, "SNAPSHOT_FAILED");
      free(req.body);
      return;
    }
    size_t proc_count = 0;
    int src = td_tmc_proc_snapshot((unsigned long)getuid(), procs, max,
                                   &proc_count);
    td_tmc_service services[TD_TMC_SERVICE_MAX];
    int grc = TD_OK;
    if (src == TD_OK) {
      grc = td_tmc_services_snapshot(procs, proc_count, services,
                                     TD_TMC_SERVICE_MAX);
    }
    free(procs);
    if (src != TD_OK || grc != TD_OK) {
      send_error(fd, 500, "SNAPSHOT_FAILED");
      free(req.body);
      return;
    }
    size_t apps = td_tmc_app_count();
    if (apps > TD_TMC_SERVICE_MAX) {
      apps = TD_TMC_SERVICE_MAX;
    }
    jb_printf(&j, "{\"services\":[");
    for (size_t i = 0; i < apps; i++) {
      td_tmc_stop_entry plan_entries[TD_TMC_SERVICE_MAX * 3];
      size_t plan_count =
          td_tmc_stop_plan(&services[i], plan_entries,
                           TD_TMC_SERVICE_MAX * 3);
      if (i > 0) {
        jb_printf(&j, ",");
      }
      jb_printf(&j, "{\"id\":");
      jb_str(&j, services[i].id);
      jb_printf(&j, ",\"running\":%d,\"pids\":[",
                services[i].running ? 1 : 0);
      for (size_t k = 0; k < plan_count; k++) {
        if (k > 0) {
          jb_printf(&j, ",");
        }
        jb_printf(&j, "%d", plan_entries[k].pid);
      }
      jb_printf(&j, "]}");
    }
    jb_printf(&j, "],\"count\":%zu}", apps);
  } else if (strcmp(req.path, "/api/services/stop") == 0 && !is_get) {
    char id[TD_TMC_ID_MAX];
    int timeout_ms = -1;
    if (parse_stop_body(req.body, id, sizeof(id), &timeout_ms) != TD_OK) {
      send_error(fd, 400, "INVALID_REQUEST");
      free(req.body);
      return;
    }
    size_t max = 256;
    td_tmc_proc *procs = calloc(max, sizeof(*procs));
    if (procs == NULL) {
      send_error(fd, 500, "SNAPSHOT_FAILED");
      free(req.body);
      return;
    }
    size_t proc_count = 0;
    int src = td_tmc_proc_snapshot((unsigned long)getuid(), procs, max,
                                   &proc_count);
    td_tmc_service services[TD_TMC_SERVICE_MAX];
    int grc = TD_OK;
    if (src == TD_OK) {
      grc = td_tmc_services_snapshot(procs, proc_count, services,
                                     TD_TMC_SERVICE_MAX);
    }
    free(procs);
    if (src != TD_OK || grc != TD_OK) {
      send_error(fd, 500, "SNAPSHOT_FAILED");
      free(req.body);
      return;
    }
    const td_tmc_app_def *app = td_tmc_app_find(id);
    long index = -1;
    size_t apps = td_tmc_app_count();
    if (apps > TD_TMC_SERVICE_MAX) {
      apps = TD_TMC_SERVICE_MAX;
    }
    for (size_t i = 0; i < apps; i++) {
      if (strcmp(services[i].id, id) == 0) {
        index = (long)i;
        break;
      }
    }
    if (app == NULL || index < 0) {
      send_error(fd, 404, "APP_NOT_FOUND");
    } else {
      td_tmc_stop_entry entries[TD_TMC_SERVICE_MAX * 3];
      size_t count = td_tmc_stop_plan(&services[index], entries,
                                      TD_TMC_SERVICE_MAX * 3);
      unsigned long uid = (unsigned long)getuid();
      int timeout = timeout_ms >= 0 ? timeout_ms : (int)app->timeout_ms;
      size_t signalled = 0;
      size_t killed = 0;
      unsigned char alive[TD_TMC_SERVICE_MAX * 3];
      memset(alive, 0, sizeof(alive));
      for (size_t k = 0; k < count; k++) {
        td_tmc_proc_info info;
        if (revalidate_target(entries[k].pid, uid, app, entries[k].kind,
                              &info) &&
            target_in_apps_dir(&info, apps_dir)) {
          if (kill(entries[k].pid, SIGTERM) == 0) {
            signalled++;
            alive[k] = 1;
          }
        }
      }
      long deadline = mono_ms() + timeout;
      for (;;) {
        size_t remaining = 0;
        for (size_t k = 0; k < count; k++) {
          if (!alive[k]) {
            continue;
          }
          td_tmc_proc_info info;
          if (!revalidate_target(entries[k].pid, uid, app, entries[k].kind,
                                 &info) ||
              !target_in_apps_dir(&info, apps_dir)) {
            alive[k] = 0;
          } else {
            remaining++;
          }
        }
        if (remaining == 0 || mono_ms() >= deadline) {
          break;
        }
        usleep(20000);
      }
      for (size_t k = 0; k < count; k++) {
        if (!alive[k]) {
          continue;
        }
        td_tmc_proc_info info;
        if (revalidate_target(entries[k].pid, uid, app, entries[k].kind,
                              &info) &&
            target_in_apps_dir(&info, apps_dir) &&
            kill(entries[k].pid, SIGKILL) == 0) {
          killed++;
        }
      }
      jb_printf(&j, "{\"appId\":");
      jb_str(&j, id);
      jb_printf(&j, ",\"pids\":[");
      for (size_t k = 0; k < count; k++) {
        if (k > 0) {
          jb_printf(&j, ",");
        }
        jb_printf(&j, "%d", entries[k].pid);
      }
      jb_printf(&j, "],\"signalled\":%zu,\"killed\":%zu}", signalled,
                killed);
    }
  } else {
    matched = 0;
  }

  (void)0;
  if (!matched) {
    if (is_get) {
      int src = serve_static(fd, req.path);
      if (src == TD_OK) {
        fprintf(stderr, "td-tmc: GET %s -> 200 (static)\n", req.path);
        free(req.body);
        return;
      }
      fprintf(stderr, "td-tmc: GET %s -> 404\n", req.path);
    }
    send_error(fd, 404, "NOT_FOUND");
  } else if (j.failed) {
    send_error(fd, 500, "RESPONSE_TOO_LARGE");
  } else {
    send_json(fd, status, out);
  }
  free(req.body);
}

/* --- static web assets --------------------------------------------- */

static const char *content_type_for(const char *path) {
  const char *dot = strrchr(path, '.');
  if (dot == NULL) {
    return "application/octet-stream";
  }
  if (strcmp(dot, ".html") == 0 || strcmp(dot, ".htm") == 0) {
    return "text/html; charset=utf-8";
  }
  if (strcmp(dot, ".css") == 0) {
    return "text/css; charset=utf-8";
  }
  if (strcmp(dot, ".js") == 0 || strcmp(dot, ".mjs") == 0) {
    return "text/javascript; charset=utf-8";
  }
  if (strcmp(dot, ".json") == 0) {
    return "application/json; charset=utf-8";
  }
  if (strcmp(dot, ".svg") == 0) {
    return "image/svg+xml";
  }
  if (strcmp(dot, ".png") == 0) {
    return "image/png";
  }
  if (strcmp(dot, ".jpg") == 0 || strcmp(dot, ".jpeg") == 0) {
    return "image/jpeg";
  }
  if (strcmp(dot, ".webp") == 0) {
    return "image/webp";
  }
  if (strcmp(dot, ".ico") == 0) {
    return "image/x-icon";
  }
  if (strcmp(dot, ".woff2") == 0) {
    return "font/woff2";
  }
  if (strcmp(dot, ".woff") == 0) {
    return "font/woff";
  }
  if (strcmp(dot, ".txt") == 0 || strcmp(dot, ".map") == 0) {
    return "text/plain; charset=utf-8";
  }
  return "application/octet-stream";
}

static int serve_static(int fd, const char *path) {
  if (g_web_root == NULL || g_web_root[0] == '\0') {
    return TD_ERR_NOTFOUND;
  }
  if (strstr(path, "..") != NULL) {
    return TD_ERR_NOTFOUND;
  }
  const char *rel = path[0] == '/' ? path + 1 : path;
  char rel_buf[3000];
  size_t rel_len = strlen(rel);
  if (rel_len == 0 || rel[rel_len - 1] == '/') {
    int n = snprintf(rel_buf, sizeof(rel_buf), "%sindex.html", rel);
    if (n < 0 || (size_t)n >= sizeof(rel_buf)) {
      return TD_ERR_NOTFOUND;
    }
    rel = rel_buf;
  }

  char root_real[PATH_MAX];
  if (realpath(g_web_root, root_real) == NULL) {
    return TD_ERR_NOTFOUND;
  }
  char file[PATH_MAX];
  int n = snprintf(file, sizeof(file), "%s/%s", g_web_root, rel);
  if (n < 0 || (size_t)n >= sizeof(file)) {
    return TD_ERR_NOTFOUND;
  }
  char file_real[PATH_MAX];
  if (realpath(file, file_real) == NULL) {
    return TD_ERR_NOTFOUND;
  }
  size_t root_len = strlen(root_real);
  if (strncmp(file_real, root_real, root_len) != 0 ||
      file_real[root_len] != '/') {
    return TD_ERR_NOTFOUND;
  }

  int in = open(file_real, O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    return TD_ERR_NOTFOUND;
  }
  struct stat st;
  if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
      (unsigned long long)st.st_size > 64ull * 1024ull * 1024ull) {
    close(in);
    return TD_ERR_NOTFOUND;
  }
  size_t len = (size_t)st.st_size;
  char *body = len > 0 ? malloc(len) : NULL;
  if (len > 0 && body == NULL) {
    close(in);
    return TD_ERR_IO;
  }
  size_t got = 0;
  while (got < len) {
    ssize_t r = read(in, body + got, len - got);
    if (r <= 0) {
      break;
    }
    got += (size_t)r;
  }
  close(in);
  if (got != len) {
    free(body);
    return TD_ERR_IO;
  }

  char head[512];
  int hn = snprintf(head, sizeof(head),
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: %s\r\n"
                    "Content-Length: %zu\r\n"
                    "Cache-Control: no-cache\r\n"
                    "X-Content-Type-Options: nosniff\r\n"
                    "Connection: close\r\n\r\n",
                    content_type_for(file_real), len);
  int rc = TD_OK;
  if (hn > 0 && (size_t)hn < sizeof(head)) {
    rc = write_all(fd, head, (size_t)hn);
  }
  if (rc == TD_OK && len > 0) {
    rc = write_all(fd, body, len);
  }
  free(body);
  return rc;
}

void td_tmc_http_set_web_root(const char *dir) { g_web_root = dir; }

int td_tmc_http_open(const char *apps_dir, const char *state_dir,
                     unsigned port, unsigned *bound_port) {
  if (apps_dir == NULL || state_dir == NULL) {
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
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  return fd;
}

int td_tmc_http_run(int fd, const char *apps_dir, const char *state_dir) {
  if (fd < 0 || apps_dir == NULL || state_dir == NULL) {
    return TD_ERR_INVALID;
  }
  g_stop = 0;
  signal(SIGCHLD, SIG_IGN); /* detached launches are reaped automatically */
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
    fcntl(client, F_SETFD, FD_CLOEXEC);
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    handle_client(client, apps_dir, state_dir);
    close(client);
  }
  return TD_OK;
}

int td_tmc_http_serve(const char *apps_dir, const char *state_dir,
                      unsigned port, unsigned *bound_port) {
  int fd = td_tmc_http_open(apps_dir, state_dir, port, bound_port);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  int rc = td_tmc_http_run(fd, apps_dir, state_dir);
  close(fd);
  return rc;
}
