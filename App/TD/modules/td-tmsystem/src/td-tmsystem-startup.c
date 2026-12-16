/* td-tmsystem-startup.c — startup entries: store, JSON, and tmux execution.
 *
 * Mirrors Server App/TMSystem/server/startup.js. Entries live in
 * <data_dir>/startup.json as {"version":1,"entries":[...]}; running an entry
 * resolves its cwd inside the files root and starts
 * `tmux -L tmsystem new-session -d -s tm-st-<id> -x 120 -y 30 -c CWD CMD`
 * with a fixed argv (the command is one argument, tmux owns the shell).
 */
#include "td-tmsystem.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define TMSYS_ABS_MAX 4096
#define TMSYS_STARTUP_MAX_FILE (256 * 1024)

static void set_err(char *err, size_t cap, const char *fmt, ...) {
  if (err == NULL || cap == 0) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, cap, fmt, ap);
  va_end(ap);
}

static void trim_copy(const char *in, char *out, size_t cap) {
  if (in == NULL) {
    out[0] = '\0';
    return;
  }
  while (*in == ' ' || *in == '\t') {
    in++;
  }
  size_t n = strlen(in);
  while (n > 0 && (in[n - 1] == ' ' || in[n - 1] == '\t')) {
    n--;
  }
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(out, in, n);
  out[n] = '\0';
}

static int random_id(char *out, size_t cap) {
  if (cap < 9) {
    return TD_ERR_INVALID;
  }
  unsigned char bytes[4];
  int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
  size_t got = 0;
  if (fd >= 0) {
    while (got < sizeof(bytes)) {
      ssize_t r = read(fd, bytes + got, sizeof(bytes) - got);
      if (r <= 0) {
        break;
      }
      got += (size_t)r;
    }
    close(fd);
  }
  if (got != sizeof(bytes)) {
    unsigned long seed = (unsigned long)time(NULL) ^ ((unsigned long)getpid() << 16);
    for (size_t i = 0; i < sizeof(bytes); i++) {
      seed = seed * 6364136223846793005UL + 1442695040888963407UL;
      bytes[i] = (unsigned char)(seed >> 33);
    }
  }
  snprintf(out, cap, "%02x%02x%02x%02x", bytes[0], bytes[1], bytes[2], bytes[3]);
  return TD_OK;
}

int td_tmsys_startup_find(const td_tmsys_startup *s, const char *id) {
  if (s == NULL || id == NULL) {
    return -1;
  }
  for (size_t i = 0; i < s->count; i++) {
    if (strcmp(s->entries[i].id, id) == 0) {
      return (int)i;
    }
  }
  return -1;
}

int td_tmsys_startup_add(td_tmsys_startup *s, const char *name,
                         const char *command, const char *cwd, char *id_out,
                         size_t idcap) {
  if (s == NULL || s->count >= TD_TMSYS_STARTUP_MAX) {
    return TD_ERR_INVALID;
  }
  char clean_name[TD_TMSYS_NAME_MAX];
  char clean_cmd[TD_TMSYS_ARG_MAX * 2];
  trim_copy(name, clean_name, sizeof(clean_name));
  trim_copy(command, clean_cmd, sizeof(clean_cmd));
  if (td_tmsys_entry_validate(clean_name, clean_cmd) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char clean_cwd[TD_TMSYS_PATH_MAX];
  trim_copy(cwd, clean_cwd, sizeof(clean_cwd));
  td_tmsys_startup_entry *e = &s->entries[s->count];
  memset(e, 0, sizeof(*e));
  if (random_id(e->id, sizeof(e->id)) != TD_OK) {
    return TD_ERR_IO;
  }
  snprintf(e->name, sizeof(e->name), "%s", clean_name);
  snprintf(e->command, sizeof(e->command), "%s", clean_cmd);
  snprintf(e->cwd, sizeof(e->cwd), "%s", clean_cwd);
  e->enabled = 1;
  e->created = (long long)time(NULL);
  s->count++;
  if (id_out != NULL && idcap > 0) {
    snprintf(id_out, idcap, "%s", e->id);
  }
  return TD_OK;
}

int td_tmsys_startup_remove(td_tmsys_startup *s, const char *id) {
  int idx = td_tmsys_startup_find(s, id);
  if (idx < 0) {
    return TD_ERR_INVALID;
  }
  for (size_t i = (size_t)idx + 1; i < s->count; i++) {
    s->entries[i - 1] = s->entries[i];
  }
  s->count--;
  return TD_OK;
}

int td_tmsys_startup_session(const char *id, char *buf, size_t cap) {
  if (id == NULL || buf == NULL) {
    return TD_ERR_INVALID;
  }
  char session[TD_TMSYS_NAME_MAX];
  int n = snprintf(session, sizeof(session), "tm-st-%s", id);
  if (n < 0 || (size_t)n >= sizeof(session) ||
      !td_tmsys_session_name_valid(session)) {
    return TD_ERR_INVALID;
  }
  snprintf(buf, cap, "%s", session);
  return TD_OK;
}

/* --- JSON writer ---------------------------------------------------- */

typedef struct {
  char *buf;
  size_t cap;
  size_t len;
  int failed;
} outbuf;

static void ob_printf(outbuf *o, const char *fmt, ...) {
  if (o->failed || o->len + 1 >= o->cap) {
    o->failed = 1;
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(o->buf + o->len, o->cap - o->len, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= o->cap - o->len) {
    o->failed = 1;
    return;
  }
  o->len += (size_t)n;
}

static void ob_string(outbuf *o, const char *s) {
  ob_printf(o, "\"");
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    switch (*p) {
      case '"': ob_printf(o, "\\\""); break;
      case '\\': ob_printf(o, "\\\\"); break;
      case '\n': ob_printf(o, "\\n"); break;
      case '\r': ob_printf(o, "\\r"); break;
      case '\t': ob_printf(o, "\\t"); break;
      default:
        if (*p < 0x20) {
          ob_printf(o, "\\u%04x", (unsigned)*p);
        } else {
          ob_printf(o, "%c", (char)*p);
        }
    }
  }
  ob_printf(o, "\"");
}

int td_tmsys_startup_serialize(const td_tmsys_startup *s, char **out,
                               size_t *len, char *err, size_t errcap) {
  if (s == NULL || out == NULL || len == NULL) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  *len = 0;
  size_t cap = 4096;
  if (s->count > 0) {
    cap = 4096 + s->count * 4096;
  }
  char *buf = malloc(cap);
  if (buf == NULL) {
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  outbuf o = {.buf = buf, .cap = cap, .len = 0, .failed = 0};
  ob_printf(&o, "{\"version\":1,\"entries\":[");
  for (size_t i = 0; i < s->count; i++) {
    const td_tmsys_startup_entry *e = &s->entries[i];
    if (i != 0) {
      ob_printf(&o, ",");
    }
    ob_printf(&o, "{\"id\":");
    ob_string(&o, e->id);
    ob_printf(&o, ",\"name\":");
    ob_string(&o, e->name);
    ob_printf(&o, ",\"command\":");
    ob_string(&o, e->command);
    ob_printf(&o, ",\"cwd\":");
    ob_string(&o, e->cwd);
    ob_printf(&o, ",\"enabled\":%s,\"created\":%lld}", e->enabled ? "true" : "false",
              e->created);
  }
  ob_printf(&o, "]}\n");
  if (o.failed) {
    free(buf);
    set_err(err, errcap, "startup store is too large");
    return TD_ERR_NOMEM;
  }
  *out = buf;
  *len = o.len;
  return TD_OK;
}

/* --- JSON reader (only the startup schema) -------------------------- */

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
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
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

static int parse_entry(const char **pp, td_tmsys_startup_entry *e) {
  memset(e, 0, sizeof(*e));
  e->enabled = 1;
  if (js_expect(pp, '{') != TD_OK) {
    return TD_ERR_INVALID;
  }
  const char *p = js_ws(*pp);
  if (*p == '}') {
    *pp = p + 1;
    return TD_ERR_INVALID; /* id/name/command are required */
  }
  for (;;) {
    char key[32];
    if (js_string(pp, key, sizeof(key)) != TD_OK ||
        js_expect(pp, ':') != TD_OK) {
      return TD_ERR_INVALID;
    }
    if (strcmp(key, "id") == 0) {
      if (js_string(pp, e->id, sizeof(e->id)) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "name") == 0) {
      if (js_string(pp, e->name, sizeof(e->name)) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "command") == 0) {
      if (js_string(pp, e->command, sizeof(e->command)) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "cwd") == 0) {
      if (js_string(pp, e->cwd, sizeof(e->cwd)) != TD_OK) {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "enabled") == 0) {
      p = js_ws(*pp);
      if (strncmp(p, "true", 4) == 0) {
        e->enabled = 1;
        *pp = p + 4;
      } else if (strncmp(p, "false", 5) == 0) {
        e->enabled = 0;
        *pp = p + 5;
      } else {
        return TD_ERR_INVALID;
      }
    } else if (strcmp(key, "created") == 0) {
      p = js_ws(*pp);
      char *end = NULL;
      long long v = strtoll(p, &end, 10);
      if (end == p) {
        return TD_ERR_INVALID;
      }
      e->created = v;
      *pp = end;
    } else if (js_skip(pp) != TD_OK) {
      return TD_ERR_INVALID;
    }
    p = js_ws(*pp);
    if (*p == ',') {
      *pp = p + 1;
      continue;
    }
    if (*p == '}') {
      *pp = p + 1;
      break;
    }
    return TD_ERR_INVALID;
  }
  return (e->id[0] != '\0' && e->name[0] != '\0' && e->command[0] != '\0')
             ? TD_OK
             : TD_ERR_INVALID;
}

int td_tmsys_startup_parse(const char *json, td_tmsys_startup *s, char *err,
                           size_t errcap) {
  if (json == NULL || s == NULL) {
    return TD_ERR_INVALID;
  }
  memset(s, 0, sizeof(*s));
  const char *p = js_ws(json);
  if (js_expect(&p, '{') != TD_OK) {
    set_err(err, errcap, "startup store is not a JSON object");
    return TD_ERR_INVALID;
  }
  p = js_ws(p);
  if (*p == '}') {
    return TD_OK;
  }
  for (;;) {
    char key[32];
    if (js_string(&p, key, sizeof(key)) != TD_OK ||
        js_expect(&p, ':') != TD_OK) {
      set_err(err, errcap, "startup store JSON is malformed");
      return TD_ERR_INVALID;
    }
    if (strcmp(key, "entries") == 0) {
      if (js_expect(&p, '[') != TD_OK) {
        set_err(err, errcap, "entries is not an array");
        return TD_ERR_INVALID;
      }
      p = js_ws(p);
      if (*p == ']') {
        p++;
      } else {
        for (;;) {
          if (s->count >= TD_TMSYS_STARTUP_MAX) {
            set_err(err, errcap, "too many startup entries");
            return TD_ERR_INVALID;
          }
          if (parse_entry(&p, &s->entries[s->count]) != TD_OK) {
            set_err(err, errcap, "startup entry is malformed");
            return TD_ERR_INVALID;
          }
          s->count++;
          p = js_ws(p);
          if (*p == ',') {
            p++;
            continue;
          }
          if (*p == ']') {
            p++;
            break;
          }
          set_err(err, errcap, "startup entry list is malformed");
          return TD_ERR_INVALID;
        }
      }
    } else if (js_skip(&p) != TD_OK) {
      set_err(err, errcap, "startup store JSON is malformed");
      return TD_ERR_INVALID;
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
    set_err(err, errcap, "startup store JSON is malformed");
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

/* --- store ---------------------------------------------------------- */

static int store_path(char *out, size_t cap, const char *data_dir,
                      const char *name) {
  size_t d = strlen(data_dir);
  while (d > 1 && data_dir[d - 1] == '/') {
    d--;
  }
  int n = snprintf(out, cap, "%.*s/%s", (int)d, data_dir, name);
  return n < 0 || (size_t)n >= cap ? TD_ERR_INVALID : TD_OK;
}

static void mkdir_parents(const char *path) {
  char dir[TMSYS_ABS_MAX];
  snprintf(dir, sizeof(dir), "%s", path);
  char *slash = strrchr(dir, '/');
  if (slash == NULL || slash == dir) {
    return;
  }
  *slash = '\0';
  for (size_t i = 1; i <= strlen(dir); i++) {
    if (dir[i] != '/' && dir[i] != '\0') {
      continue;
    }
    char c = dir[i];
    dir[i] = '\0';
    mkdir(dir, 0700);
    dir[i] = c;
  }
}

int td_tmsys_startup_load(const char *data_dir, td_tmsys_startup *s, char *err,
                          size_t errcap) {
  if (data_dir == NULL || s == NULL) {
    return TD_ERR_INVALID;
  }
  memset(s, 0, sizeof(*s));
  char path[TMSYS_ABS_MAX];
  if (store_path(path, sizeof(path), data_dir, TD_TMSYS_STARTUP_FILE) != TD_OK) {
    set_err(err, errcap, "startup path is too long");
    return TD_ERR_INVALID;
  }
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    if (errno == ENOENT) {
      return TD_OK;
    }
    set_err(err, errcap, "cannot read startup store");
    return TD_ERR_IO;
  }
  char *buf = malloc(TMSYS_STARTUP_MAX_FILE + 1);
  if (buf == NULL) {
    fclose(f);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t n = fread(buf, 1, TMSYS_STARTUP_MAX_FILE, f);
  int bad = ferror(f) || !feof(f);
  fclose(f);
  if (bad) {
    free(buf);
    set_err(err, errcap, "startup store is too large or unreadable");
    return TD_ERR_IO;
  }
  buf[n] = '\0';
  int rc = td_tmsys_startup_parse(buf, s, err, errcap);
  free(buf);
  return rc;
}

int td_tmsys_startup_save(const char *data_dir, const td_tmsys_startup *s,
                          char *err, size_t errcap) {
  if (data_dir == NULL || s == NULL) {
    return TD_ERR_INVALID;
  }
  char path[TMSYS_ABS_MAX];
  if (store_path(path, sizeof(path), data_dir, TD_TMSYS_STARTUP_FILE) != TD_OK) {
    set_err(err, errcap, "startup path is too long");
    return TD_ERR_INVALID;
  }
  mkdir_parents(path);
  char *json = NULL;
  size_t len = 0;
  int rc = td_tmsys_startup_serialize(s, &json, &len, err, errcap);
  if (rc != TD_OK) {
    return rc;
  }
  char tmp[TMSYS_ABS_MAX];
  int n = snprintf(tmp, sizeof(tmp), "%s.%ld.tmp", path, (long)getpid());
  if (n < 0 || (size_t)n >= sizeof(tmp)) {
    free(json);
    set_err(err, errcap, "startup path is too long");
    return TD_ERR_INVALID;
  }
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) {
    free(json);
    set_err(err, errcap, "cannot write startup store");
    return TD_ERR_IO;
  }
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, json + done, len - done);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      close(fd);
      unlink(tmp);
      free(json);
      set_err(err, errcap, "startup write failed");
      return TD_ERR_IO;
    }
    done += (size_t)w;
  }
  if (fsync(fd) != 0) {
    close(fd);
    unlink(tmp);
    free(json);
    set_err(err, errcap, "startup sync failed");
    return TD_ERR_IO;
  }
  close(fd);
  if (rename(tmp, path) != 0) {
    unlink(tmp);
    free(json);
    set_err(err, errcap, "startup rename failed");
    return TD_ERR_IO;
  }
  free(json);
  return TD_OK;
}

int td_tmsys_startup_set_enabled(td_tmsys_startup *s, const char *id,
                                 int enabled) {
  int idx = td_tmsys_startup_find(s, id);
  if (idx < 0) {
    return TD_ERR_INVALID;
  }
  s->entries[idx].enabled = enabled ? 1 : 0;
  return TD_OK;
}

/* --- run ------------------------------------------------------------ */

int td_tmsys_startup_run(const td_tmsys_startup *s, const char *id,
                         const char *files_root, const char *tool_root,
                         char *err, size_t errcap) {
  int idx = td_tmsys_startup_find(s, id);
  if (idx < 0) {
    set_err(err, errcap, "startup entry not found");
    return TD_ERR_INVALID;
  }
  const td_tmsys_startup_entry *e = &s->entries[idx];
  if (tool_root == NULL || tool_root[0] == '\0') {
    if (access("/usr/bin/tmux", X_OK) != 0) {
      set_err(err, errcap, "tmux is not available");
      return TD_ERR_IO;
    }
  }
  char session[TD_TMSYS_NAME_MAX];
  if (td_tmsys_startup_session(e->id, session, sizeof(session)) != TD_OK) {
    set_err(err, errcap, "invalid entry id");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  const char *cwd_arg = files_root;
  if (e->cwd[0] != '\0') {
    if (td_tmsys_path_resolve(files_root, e->cwd, 1, 0, abs, sizeof(abs), rel,
                              sizeof(rel)) != TD_OK) {
      set_err(err, errcap, "cwd escapes the files root");
      return TD_ERR_INVALID;
    }
    struct stat st;
    if (stat(abs, &st) != 0 || !S_ISDIR(st.st_mode)) {
      set_err(err, errcap, "cwd is not a directory");
      return TD_ERR_INVALID;
    }
    cwd_arg = abs;
  } else {
    if (files_root == NULL || files_root[0] != '/') {
      set_err(err, errcap, "files root must be absolute");
      return TD_ERR_INVALID;
    }
  }
  int running = 0;
  if (td_tmsys_tmux_session_running(session, tool_root, &running, err,
                                    errcap) != TD_OK) {
    set_err(err, errcap, "invalid session name");
    return TD_ERR_INVALID;
  }
  if (running) {
    set_err(err, errcap, "startup entry is already running");
    return TD_ERR_BUSY;
  }
  td_tmsys_argv args;
  memset(&args, 0, sizeof(args));
  if (td_tmsys_tmux_new(&args, session, cwd_arg, e->command) != TD_OK) {
    set_err(err, errcap, "cannot build tmux command");
    return TD_ERR_INVALID;
  }
  if (td_tmsys_tmux_run(&args, tool_root, err, errcap) != TD_OK) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* --- output + boot pass -------------------------------------------- */

int td_tmsys_startup_output(const td_tmsys_startup *s, const char *id,
                            const char *tool_root, char **out, size_t *len,
                            char *err, size_t errcap) {
  if (out == NULL || len == NULL) {
    return TD_ERR_INVALID;
  }
  *out = NULL;
  *len = 0;
  int idx = td_tmsys_startup_find(s, id);
  if (idx < 0) {
    set_err(err, errcap, "startup entry not found");
    return TD_ERR_INVALID;
  }
  char session[TD_TMSYS_NAME_MAX];
  if (td_tmsys_startup_session(s->entries[idx].id, session,
                               sizeof(session)) != TD_OK) {
    set_err(err, errcap, "invalid entry id");
    return TD_ERR_INVALID;
  }
  int running = 0;
  if (td_tmsys_tmux_session_running(session, tool_root, &running, err,
                                    errcap) != TD_OK) {
    set_err(err, errcap, "invalid session name");
    return TD_ERR_INVALID;
  }
  if (!running) {
    set_err(err, errcap, "startup entry is not running");
    return TD_ERR_INVALID;
  }
  td_tmsys_argv args;
  memset(&args, 0, sizeof(args));
  if (td_tmsys_tmux_capture_args(&args, session) != TD_OK) {
    set_err(err, errcap, "cannot build capture command");
    return TD_ERR_INVALID;
  }
  if (td_tmsys_tmux_capture(&args, tool_root, out, len, err, errcap) !=
      TD_OK) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_startup_boot_run(const td_tmsys_startup *s,
                              const char *files_root, const char *tool_root,
                              td_tmsys_boot_stats *stats, char *err,
                              size_t errcap) {
  if (stats == NULL) {
    return TD_ERR_INVALID;
  }
  stats->started = 0;
  stats->skipped = 0;
  stats->disabled = 0;
  stats->failed = 0;
  if (tool_root == NULL || tool_root[0] == '\0') {
    if (access("/usr/bin/tmux", X_OK) != 0) {
      set_err(err, errcap, "tmux is not available");
      return TD_ERR_IO;
    }
  }
  for (size_t i = 0; i < s->count; i++) {
    const td_tmsys_startup_entry *e = &s->entries[i];
    if (!e->enabled) {
      stats->disabled++;
      continue;
    }
    char entry_err[256] = "";
    int rc = td_tmsys_startup_run(s, e->id, files_root, tool_root, entry_err,
                                  sizeof(entry_err));
    if (rc == TD_OK) {
      stats->started++;
    } else if (rc == TD_ERR_BUSY) {
      stats->skipped++;
    } else {
      stats->failed++;
      if (err != NULL && errcap > 0) {
        snprintf(err, errcap, "%s", entry_err);
      }
    }
  }
  return TD_OK;
}
