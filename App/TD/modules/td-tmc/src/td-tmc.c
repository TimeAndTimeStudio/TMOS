/* td-tmc.c — TMC native models: .desktop catalog + DNF mirror rendering. */
#include "td-tmc.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* small bounded string helpers                                       */

static void copy_bounded(char *dst, size_t cap, const char *src) {
  if (cap == 0) {
    return;
  }
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static const char *skip_space(const char *s) {
  while (*s != '\0' && isspace((unsigned char)*s)) {
    s++;
  }
  return s;
}

/* Trim leading/trailing whitespace in place, returns the trimmed start. */
static char *trim(char *s) {
  s = (char *)skip_space(s);
  size_t n = strlen(s);
  while (n > 0 && isspace((unsigned char)s[n - 1])) {
    s[--n] = '\0';
  }
  return s;
}

/* Unescape a .desktop value (\s \n \r \t \\) into dst. */
static void unescape_value(const char *src, char *dst, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; src[i] != '\0' && o + 1 < cap; i++) {
    char c = src[i];
    if (c == '\\' && src[i + 1] != '\0') {
      char n = src[++i];
      switch (n) {
        case 's': c = ' '; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case '\\': c = '\\'; break;
        default: c = n; break;
      }
    }
    dst[o++] = c;
  }
  dst[o] = '\0';
}

/* Locale key prefix: LC_MESSAGES/LANG up to '.' and '_' ("th_TH.UTF-8" -> "th"). */
static void locale_prefix(const char *locale, char *out, size_t cap) {
  size_t o = 0;
  if (locale == NULL) {
    locale = "";
  }
  for (size_t i = 0; locale[i] != '\0' && locale[i] != '.' &&
                     locale[i] != '_' && locale[i] != '@' && o + 1 < cap;
       i++) {
    out[o++] = locale[i];
  }
  out[o] = '\0';
}

/* Look up `Name[locale]`, falling back to `Name`.  Values in `text` are the
 * raw (escaped) right-hand sides. */
static const char *localized(const char *text, const char *base,
                             const char *locale) {
  static char key[64];
  static char value[512];
  const char *line = text;
  size_t keylen;

  if (locale == NULL || locale[0] == '\0') {
    locale = "en";
  }
  keylen = (size_t)snprintf(key, sizeof(key), "%s[%s]", base, locale);
  if (keylen >= sizeof(key)) {
    return NULL;
  }

  while (*line != '\0') {
    const char *end = strchr(line, '\n');
    size_t n = end ? (size_t)(end - line) : strlen(line);
    if (n > keylen && strncmp(line, key, keylen) == 0 && line[keylen] == '=') {
      const char *raw = line + keylen + 1;
      size_t rawlen = n - keylen - 1;
      if (rawlen >= sizeof(value)) {
        rawlen = sizeof(value) - 1;
      }
      memcpy(value, raw, rawlen);
      value[rawlen] = '\0';
      return trim(value);
    }
    if (*end == '\0') {
      break;
    }
    line = end + 1;
  }
  (void)text;
  return NULL;
}

/* Iterate key=value pairs in the [Desktop Entry] group only. */
static const char *find_value(const char *text, const char *key) {
  static char value[512];
  const char *line = text;
  int in_entry = 0;

  while (*line != '\0') {
    const char *end = strchr(line, '\n');
    size_t n = end ? (size_t)(end - line) : strlen(line);
    char copy[512];
    if (n >= sizeof(copy)) {
      n = sizeof(copy) - 1;
    }
    memcpy(copy, line, n);
    copy[n] = '\0';

    if (copy[0] == '[') {
      in_entry = strcmp(trim(copy), "[Desktop Entry]") == 0;
    } else if (in_entry) {
      char *eq = strchr(copy, '=');
      if (eq != NULL && eq != copy) {
        *eq = '\0';
        if (strcmp(trim(copy), key) == 0) {
          copy_bounded(value, sizeof(value), trim(eq + 1));
          return value;
        }
      }
    }
    if (*end == '\0') {
      break;
    }
    line = end + 1;
  }
  return NULL;
}

/* `;`-separated list contains `item`? */
static int desktop_list_matches(const char *desktop, const char *current) {
  const char *p = current;
  while (*p != '\0') {
    while (*p == ':') {
      p++;
    }
    const char *end = strchr(p, ':');
    size_t n = end ? (size_t)(end - p) : strlen(p);
    if (n > 0 && strlen(desktop) == n && strncmp(p, desktop, n) == 0) {
      return 1;
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* .desktop parsing                                                   */

int td_tmc_desktop_id(const char *root, const char *file, char *out,
                      size_t cap) {
  if (root == NULL || file == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t rl = strlen(root);
  const char *rel = file;
  if (rl > 0 && strncmp(file, root, rl) == 0) {
    rel = file + rl;
    while (*rel == '/') {
      rel++;
    }
  }
  size_t n = strlen(rel);
  const char suffix[] = ".desktop";
  if (n >= sizeof(suffix) - 1 &&
      strcmp(rel + n - (sizeof(suffix) - 1), suffix) == 0) {
    n -= sizeof(suffix) - 1;
  }
  if (n >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, rel, n);
  out[n] = '\0';
  return TD_OK;
}

int td_tmc_desktop_parse(const char *text, size_t len, const char *file,
                         const char *locale, const char *current_desktop,
                         td_tmc_app *out) {
  if (text == NULL || out == NULL || file == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));

  /* Work on a bounded NUL-terminated copy (the parser is line based). */
  char buf[8192];
  if (len >= sizeof(buf)) {
    len = sizeof(buf) - 1;
  }
  memcpy(buf, text, len);
  buf[len] = '\0';

  const char *type = find_value(buf, "Type");
  if (type != NULL && strcmp(type, "Application") != 0) {
    return TD_ERR_NOTFOUND;
  }
  const char *hidden = find_value(buf, "Hidden");
  if (hidden != NULL && strcmp(hidden, "true") == 0) {
    return TD_ERR_NOTFOUND;
  }
  const char *nodisplay = find_value(buf, "NoDisplay");
  if (nodisplay != NULL && strcmp(nodisplay, "true") == 0) {
    return TD_ERR_NOTFOUND;
  }

  char loc[16];
  locale_prefix(locale, loc, sizeof(loc));

  const char *name = localized(buf, "Name", loc);
  if (name == NULL || name[0] == '\0') {
    name = find_value(buf, "Name");
  }
  if (name == NULL || name[0] == '\0') {
    return TD_ERR_NOTFOUND;
  }
  /* Copy now: later localized()/find_value() calls reuse their buffers. */
  char name_raw[512];
  copy_bounded(name_raw, sizeof(name_raw), name);

  const char *current = current_desktop ? current_desktop : "";
  const char *only = find_value(buf, "OnlyShowIn");
  if (only != NULL && only[0] != '\0' && current[0] != '\0') {
    int any = 0;
    const char *p = only;
    while (*p != '\0' && !any) {
      while (*p == ';') {
        p++;
      }
      const char *end = strchr(p, ';');
      size_t n = end ? (size_t)(end - p) : strlen(p);
      char item[64];
      if (n >= sizeof(item)) {
        n = sizeof(item) - 1;
      }
      memcpy(item, p, n);
      item[n] = '\0';
      any = desktop_list_matches(item, current);
      if (end == NULL) {
        break;
      }
      p = end + 1;
    }
    if (!any) {
      return TD_ERR_NOTFOUND;
    }
  }
  const char *not = find_value(buf, "NotShowIn");
  if (not != NULL && current[0] != '\0') {
    const char *p = not;
    while (*p != '\0') {
      while (*p == ';') {
        p++;
      }
      const char *end = strchr(p, ';');
      size_t n = end ? (size_t)(end - p) : strlen(p);
      char item[64];
      if (n >= sizeof(item)) {
        n = sizeof(item) - 1;
      }
      memcpy(item, p, n);
      item[n] = '\0';
      if (desktop_list_matches(item, current)) {
        return TD_ERR_NOTFOUND;
      }
      if (end == NULL) {
        break;
      }
      p = end + 1;
    }
  }

  char raw[512];
  const char *comment = localized(buf, "Comment", loc);
  if (comment == NULL) {
    comment = find_value(buf, "Comment");
  }
  if (comment != NULL) {
    unescape_value(comment, raw, sizeof(raw));
    copy_bounded(out->comment, sizeof(out->comment), raw);
  }

  const char *icon = find_value(buf, "Icon");
  if (icon != NULL) {
    unescape_value(icon, raw, sizeof(raw));
    copy_bounded(out->icon, sizeof(out->icon), raw);
  }
  const char *exec = find_value(buf, "Exec");
  if (exec != NULL) {
    unescape_value(exec, raw, sizeof(raw));
    copy_bounded(out->exec, sizeof(out->exec), raw);
  }
  const char *wd = find_value(buf, "Path");
  if (wd != NULL) {
    unescape_value(wd, raw, sizeof(raw));
    copy_bounded(out->working_directory, sizeof(out->working_directory), raw);
  }
  const char *cats = find_value(buf, "Categories");
  if (cats != NULL) {
    copy_bounded(out->categories, sizeof(out->categories), cats);
  }
  const char *terminal = find_value(buf, "Terminal");
  out->terminal = terminal != NULL && strcmp(terminal, "true") == 0;

  unescape_value(name_raw, raw, sizeof(raw));
  copy_bounded(out->name, sizeof(out->name), raw);
  (void)td_tmc_desktop_id("", file, out->id, sizeof(out->id));
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* DNF mirror presets                                                 */

static const td_tmc_mirror mirrors[] = {
    {"official", "Fedora official (dl.fedoraproject.org)",
     "https://dl.fedoraproject.org/pub/fedora/linux/releases",
     "https://dl.fedoraproject.org/pub/fedora/linux/updates",
     "https://download.fedoraproject.org/pub/fedora/linux/releases"},
    {"huawei", "Huawei Cloud (mirrors.huaweicloud.com)",
     "https://mirrors.huaweicloud.com/repository/fedora/releases",
     "https://mirrors.huaweicloud.com/repository/fedora/updates",
     "https://mirrors.huaweicloud.com/repository/fedora/releases"},
    {"freedif", "freedif (mirror.freedif.org)",
     "https://mirror.freedif.org/fedora/fedora/linux/releases",
     "https://mirror.freedif.org/fedora/fedora/linux/updates",
     "https://mirror.freedif.org/fedora/fedora/linux/releases"},
};

#define MIRROR_COUNT (sizeof(mirrors) / sizeof(mirrors[0]))

size_t td_tmc_mirror_count(void) { return MIRROR_COUNT; }

const td_tmc_mirror *td_tmc_mirror_at(size_t index) {
  return index < MIRROR_COUNT ? &mirrors[index] : NULL;
}

const td_tmc_mirror *td_tmc_mirror_find(const char *id) {
  if (id == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < MIRROR_COUNT; i++) {
    if (strcmp(mirrors[i].id, id) == 0) {
      return &mirrors[i];
    }
  }
  return NULL;
}

const char *td_tmc_mirror_default(void) { return "official"; }

static int same_urls(const char *const *a, size_t an, const char *const *b,
                     size_t bn) {
  if (an != bn) {
    return 0;
  }
  for (size_t i = 0; i < an; i++) {
    int found = 0;
    for (size_t j = 0; j < bn; j++) {
      if (strcmp(a[i], b[j]) == 0) {
        found = 1;
        break;
      }
    }
    if (!found) {
      return 0;
    }
  }
  return 1;
}

const char *td_tmc_mirror_classify(const char *const *urls, size_t count) {
  if (urls == NULL) {
    return NULL;
  }
  const char *suffix = "/$releasever/Everything/$basearch/os/";
  char canonical[3][512];
  const char *canonical_ptrs[3];
  const td_tmc_mirror *official = td_tmc_mirror_find("official");
  const td_tmc_mirror *huawei = td_tmc_mirror_find("huawei");
  const td_tmc_mirror *freedif = td_tmc_mirror_find("freedif");
  if (official == NULL || huawei == NULL || freedif == NULL) {
    return NULL;
  }
  const char *sources[3] = {official->releases, huawei->releases,
                            freedif->releases};
  for (size_t i = 0; i < 3; i++) {
    int n = snprintf(canonical[i], sizeof(canonical[i]), "%s%s", sources[i],
                     suffix);
    if (n < 0 || (size_t)n >= sizeof(canonical[i])) {
      return NULL;
    }
    canonical_ptrs[i] = canonical[i];
  }
  if (same_urls(canonical_ptrs, 3, urls, count)) {
    return "official";
  }
  for (size_t i = 1; i < MIRROR_COUNT; i++) {
    char one[512];
    int n = snprintf(one, sizeof(one), "%s%s", mirrors[i].releases, suffix);
    if (n < 0 || (size_t)n >= sizeof(one)) {
      continue;
    }
    const char *one_ptr = one;
    if (same_urls(&one_ptr, 1, urls, count)) {
      return mirrors[i].id;
    }
  }
  return NULL;
}

typedef struct {
  char *out;
  size_t cap;
  size_t used;
  int failed;
} writer;

static void w_printf(writer *w, const char *fmt, ...) {
  if (w->failed) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(w->out + w->used, w->cap - w->used, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= w->cap - w->used) {
    w->failed = 1;
    return;
  }
  w->used += (size_t)n;
}

static const char *repo_header =
    "# Managed by TMOS Control Center. Hand edits persist until the next\n"
    "# DNF mirror change overwrites this file. All servers below are listed\n"
    "# by Fedora MirrorManager for the release/arch.\n";

static void render_section(writer *w, const char *name, const char *title,
                           const char *const *bases, size_t count,
                           const char *suffix) {
  w_printf(w, "[%s]\nname=%s\n", name, title);
  for (size_t i = 0; i < count; i++) {
    w_printf(w, "baseurl=%s%s\n", bases[i], suffix);
  }
  w_printf(w,
           "enabled=1\n"
           "gpgcheck=1\n"
           "repo_gpgcheck=0\n"
           "gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-$releasever-primary\n");
}

int td_tmc_mirror_render(const char *preset, char *out, size_t cap) {
  if (preset == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  const td_tmc_mirror *selected = td_tmc_mirror_find(preset);
  if (selected == NULL) {
    return TD_ERR_NOTFOUND;
  }
  const td_tmc_mirror *official = td_tmc_mirror_find("official");
  const td_tmc_mirror *huawei = td_tmc_mirror_find("huawei");
  const td_tmc_mirror *freedif = td_tmc_mirror_find("freedif");
  if (official == NULL || huawei == NULL || freedif == NULL) {
    return TD_ERR_INVALID;
  }
  const char *releases[3];
  const char *updates[3];
  size_t count;
  if (strcmp(preset, "official") == 0) {
    releases[0] = official->releases;
    releases[1] = huawei->releases;
    releases[2] = freedif->releases;
    updates[0] = official->updates;
    updates[1] = huawei->updates;
    updates[2] = freedif->updates;
    count = 3;
  } else {
    releases[0] = selected->releases;
    updates[0] = selected->updates;
    count = 1;
  }

  writer w = {out, cap, 0, 0};
  out[0] = '\0';
  w_printf(&w, "%s", repo_header);
  render_section(&w, "fedora", "Fedora $releasever - $basearch", releases,
                 count, "/$releasever/Everything/$basearch/os/");
  w_printf(&w, "\n");
  render_section(&w, "updates", "Fedora $releasever - $basearch - Updates",
                 updates, count, "/$releasever/Everything/$basearch/");
  if (w.failed) {
    out[0] = '\0';
    return TD_ERR_NOMEM;
  }
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* launch planning                                                    */

static int push_arg(td_tmc_argv *out, const char *s) {
  if (out->argc >= TD_TMC_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(s);
  if (n >= TD_TMC_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], s, n + 1);
  out->argc++;
  return TD_OK;
}

/* Expand one argv word: `%%` -> `%`, `%i` -> `--icon <icon>`, drop words that
 * start with a field code (`%f %F %u %U %d %D %n %N %c %k %v %m`), and replace
 * embedded `%c`/`%k`.  Faithful to TMC's parseExec(). */
static int expand_word(const char *tok, const td_tmc_app *app,
                       const char *file, td_tmc_argv *out) {
  char buf[TD_TMC_ARG_MAX];
  size_t o = 0;
  for (size_t i = 0; tok[i] != '\0';) {
    if (tok[i] == '%' && tok[i + 1] == '%') {
      if (o + 2 >= sizeof(buf)) {
        return TD_ERR_NOMEM;
      }
      buf[o++] = '\x01'; /* placeholder for a literal '%' */
      i += 2;
    } else {
      if (o + 2 >= sizeof(buf)) {
        return TD_ERR_NOMEM;
      }
      buf[o++] = tok[i++];
    }
  }
  buf[o] = '\0';

  if (strcmp(buf, "%i") == 0) {
    if (app->icon[0] != '\0') {
      int rc = push_arg(out, "--icon");
      if (rc != TD_OK) {
        return rc;
      }
      return push_arg(out, app->icon);
    }
    return TD_OK;
  }
  if (buf[0] == '%' && buf[1] != '\0' && strchr("fFuUdDnNckvm", buf[1]) != NULL) {
    return TD_OK; /* field code that carries no value for spawn() */
  }

  char final[TD_TMC_ARG_MAX];
  size_t f = 0;
  for (size_t i = 0; buf[i] != '\0';) {
    if (buf[i] == '%' && buf[i + 1] == 'c') {
      size_t n = strlen(app->name);
      if (f + n + 1 > sizeof(final)) {
        return TD_ERR_NOMEM;
      }
      memcpy(final + f, app->name, n);
      f += n;
      i += 2;
    } else if (buf[i] == '%' && buf[i + 1] == 'k') {
      size_t n = strlen(file);
      if (f + n + 1 > sizeof(final)) {
        return TD_ERR_NOMEM;
      }
      memcpy(final + f, file, n);
      f += n;
      i += 2;
    } else if (buf[i] == 1) {
      if (f + 2 > sizeof(final)) {
        return TD_ERR_NOMEM;
      }
      final[f++] = '%';
      i++;
    } else {
      if (f + 2 > sizeof(final)) {
        return TD_ERR_NOMEM;
      }
      final[f++] = buf[i++];
    }
  }
  final[f] = '\0';
  return push_arg(out, final);
}

int td_tmc_exec_parse(const char *exec, const td_tmc_app *app,
                      const char *file, td_tmc_argv *out) {
  if (exec == NULL || app == NULL || file == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;

  char words[TD_TMC_ARGV_MAX][TD_TMC_ARG_MAX];
  size_t nwords = 0;
  char word[TD_TMC_ARG_MAX];
  size_t wlen = 0;
  int quote = 0;
  int escape = 0;
  int started = 0;

  for (const char *p = exec;; p++) {
    char ch = *p;
    if (ch == '\0' && !escape) {
      break;
    }
    if (escape) {
      if (wlen + 2 > sizeof(word)) {
        return TD_ERR_NOMEM;
      }
      word[wlen++] = ch;
      escape = 0;
      started = 1;
      continue;
    }
    if (ch == '\\' && quote) {
      escape = 1;
      continue;
    }
    if (ch == '"') {
      quote = !quote;
      started = 1;
      continue;
    }
    if (isspace((unsigned char)ch) && !quote) {
      if (started) {
        if (nwords >= TD_TMC_ARGV_MAX) {
          return TD_ERR_NOMEM;
        }
        word[wlen] = '\0';
        memcpy(words[nwords++], word, wlen + 1);
        wlen = 0;
        started = 0;
      }
      continue;
    }
    if (wlen + 2 > sizeof(word)) {
      return TD_ERR_NOMEM;
    }
    word[wlen++] = ch;
    started = 1;
  }
  if (escape || quote) {
    return TD_ERR_INVALID;
  }
  if (started) {
    if (nwords >= TD_TMC_ARGV_MAX) {
      return TD_ERR_NOMEM;
    }
    word[wlen] = '\0';
    memcpy(words[nwords++], word, wlen + 1);
  }
  if (nwords == 0) {
    return TD_ERR_INVALID;
  }

  for (size_t i = 0; i < nwords; i++) {
    int rc = expand_word(words[i], app, file, out);
    if (rc != TD_OK) {
      return rc;
    }
  }
  if (out->argc == 0 || out->argv[0][0] == '\0') {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

const char *td_tmc_managed_id(const char *executable) {
  static const char *ids[] = {"tmc", "tmf", "tmg", "tml",
                              "tms", "tmt", "tmssh", "tmv"};
  if (executable == NULL) {
    return NULL;
  }
  const char *base = strrchr(executable, '/');
  base = base != NULL ? base + 1 : executable;
  const char *bslash = strrchr(base, '\\');
  if (bslash != NULL) {
    base = bslash + 1;
  }

  char lower[4096];
  size_t n = strlen(executable);
  if (n >= sizeof(lower)) {
    return NULL;
  }
  for (size_t i = 0; i <= n; i++) {
    lower[i] = (char)tolower((unsigned char)executable[i]);
  }

  /* `(?:^|[\/\\])(?:app|apps)[\/\\]` */
  int has_app_dir = 0;
  const char *p = lower;
  while (*p != '\0') {
    if (*p == 'a' && (p == lower || p[-1] == '/' || p[-1] == '\\')) {
      if (strncmp(p, "apps/", 5) == 0 || strncmp(p, "apps\\", 5) == 0 ||
          strncmp(p, "app/", 4) == 0 || strncmp(p, "app\\", 4) == 0) {
        has_app_dir = 1;
        break;
      }
    }
    p++;
  }
  if (!has_app_dir) {
    return NULL;
  }

  for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
    char expected[32];
    int m = snprintf(expected, sizeof(expected), "run-%s.sh", ids[i]);
    if (m < 0 || (size_t)m >= sizeof(expected)) {
      continue;
    }
    if (strcmp(base, expected) != 0) {
      continue;
    }
    char needle[32];
    m = snprintf(needle, sizeof(needle), "/%s/", ids[i]);
    if (m < 0 || (size_t)m >= sizeof(needle)) {
      continue;
    }
    if (strstr(lower, needle) != NULL) {
      return ids[i];
    }
  }
  return NULL;
}

static void path_dirname(const char *file, char *out, size_t cap) {
  const char *slash = strrchr(file, '/');
  if (slash == NULL) {
    copy_bounded(out, cap, ".");
    return;
  }
  if (slash == file) {
    copy_bounded(out, cap, "/");
    return;
  }
  size_t n = (size_t)(slash - file);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(out, file, n);
  out[n] = '\0';
}

/* Collapse `.`/`..` segments in an absolute path (path.resolve equivalent for
 * the whole-path case).  Relative input is copied through unchanged. */
static void normalize_path(const char *in, char *out, size_t cap) {
  if (in[0] != '/') {
    copy_bounded(out, cap, in);
    return;
  }
  size_t stack[128];
  size_t depth = 0;
  size_t o = 0;
  out[0] = '\0';
  const char *p = in;
  while (*p != '\0') {
    while (*p == '/') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *s = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t n = (size_t)(p - s);
    if (n == 1 && s[0] == '.') {
      continue;
    }
    if (n == 2 && s[0] == '.' && s[1] == '.') {
      if (depth > 0) {
        o = stack[--depth];
        out[o] = '\0';
      }
      continue;
    }
    if (o + 1 + n >= cap || depth >= sizeof(stack) / sizeof(stack[0])) {
      break;
    }
    stack[depth++] = o;
    out[o++] = '/';
    memcpy(out + o, s, n);
    o += n;
    out[o] = '\0';
  }
  if (o == 0) {
    copy_bounded(out, cap, "/");
  }
}

static void resolve_cwd(const char *dir, const char *rel, char *out,
                        size_t cap) {
  if (rel[0] == '/') {
    normalize_path(rel, out, cap);
    return;
  }
  char joined[4096];
  int n = snprintf(joined, sizeof(joined), "%s/%s", dir, rel);
  if (n < 0 || (size_t)n >= sizeof(joined)) {
    out[0] = '\0';
    return;
  }
  normalize_path(joined, out, cap);
}

static int launch_push_arg(td_tmc_launch *out, const char *s) {
  if (out->argc >= TD_TMC_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(s);
  if (n >= TD_TMC_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->args[out->argc], s, n + 1);
  out->argc++;
  return TD_OK;
}

int td_tmc_launch_plan(const td_tmc_app *app, const char *file,
                       const char *terminal_env, td_tmc_launch *out) {
  if (app == NULL || file == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));

  td_tmc_argv argv;
  int rc = td_tmc_exec_parse(app->exec, app, file, &argv);
  if (rc != TD_OK) {
    return rc;
  }

  if (app->terminal) {
    const char *term = terminal_env;
    if (term == NULL || term[0] == '\0') {
      term = "x-terminal-emulator";
    }
    copy_bounded(out->command, sizeof(out->command), term);
    rc = launch_push_arg(out, "-e");
    if (rc != TD_OK) {
      return rc;
    }
    for (size_t i = 0; i < argv.argc; i++) {
      rc = launch_push_arg(out, argv.argv[i]);
      if (rc != TD_OK) {
        return rc;
      }
    }
  } else {
    copy_bounded(out->command, sizeof(out->command), argv.argv[0]);
    for (size_t i = 1; i < argv.argc; i++) {
      rc = launch_push_arg(out, argv.argv[i]);
      if (rc != TD_OK) {
        return rc;
      }
    }
    const char *id = td_tmc_managed_id(argv.argv[0]);
    if (id != NULL) {
      copy_bounded(out->managed_id, sizeof(out->managed_id), id);
    }
  }

  if (app->working_directory[0] != '\0') {
    char dir[4096];
    path_dirname(file, dir, sizeof(dir));
    resolve_cwd(dir, app->working_directory, out->cwd, sizeof(out->cwd));
  }
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* blacklist (JSON array of strings)                                  */

static void json_skip_ws(const char **pp) {
  while (isspace((unsigned char)**pp)) {
    (*pp)++;
  }
}

/* Skip one JSON value (best effort) so non-string array entries are ignored
 * the way TMC's `.filter(x => typeof x === 'string')` does. */
static int json_skip_value(const char **pp) {
  json_skip_ws(pp);
  const char *p = *pp;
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

static int json_read_string(const char **pp, char *out, size_t cap) {
  const char *p = *pp;
  if (*p != '"') {
    return TD_ERR_INVALID;
  }
  p++;
  size_t o = 0;
  while (*p != '\0') {
    char c = *p;
    if (c == '"') {
      p++;
      out[o] = '\0';
      *pp = p;
      return TD_OK;
    }
    if (c == '\\' && p[1] != '\0') {
      char e = p[1];
      p += 2;
      switch (e) {
        case '"': c = '"'; break;
        case '\\': c = '\\'; break;
        case '/': c = '/'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'u':
          /* ids are ASCII; consume the 4 hex digits and drop the escape */
          for (int k = 0; k < 4 && p[k] != '\0'; k++) {
            p++;
          }
          continue;
        default:
          return TD_ERR_INVALID;
      }
    } else {
      p++;
    }
    if (o + 1 < cap) {
      out[o++] = c;
    }
  }
  return TD_ERR_INVALID;
}

int td_tmc_blacklist_parse(const char *json, char ids[][TD_TMC_ID_MAX],
                           size_t max, size_t *count) {
  if (json == NULL || ids == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  const char *p = json;
  json_skip_ws(&p);
  if (*p != '[') {
    return TD_ERR_INVALID;
  }
  p++;
  json_skip_ws(&p);
  if (*p == ']') {
    p++;
    json_skip_ws(&p);
    return *p == '\0' ? TD_OK : TD_ERR_INVALID;
  }
  for (;;) {
    json_skip_ws(&p);
    if (*p == '"') {
      char tmp[TD_TMC_ID_MAX];
      int rc = json_read_string(&p, tmp, sizeof(tmp));
      if (rc != TD_OK) {
        return rc;
      }
      if (*count < max) {
        copy_bounded(ids[*count], TD_TMC_ID_MAX, tmp);
        (*count)++;
      }
    } else {
      int rc = json_skip_value(&p);
      if (rc != TD_OK) {
        return rc;
      }
    }
    json_skip_ws(&p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == ']') {
      p++;
      json_skip_ws(&p);
      return *p == '\0' ? TD_OK : TD_ERR_INVALID;
    }
    return TD_ERR_INVALID;
  }
}

int td_tmc_blacklist_contains(const char ids[][TD_TMC_ID_MAX], size_t count,
                              const char *id) {
  if (ids == NULL || id == NULL) {
    return 0;
  }
  for (size_t i = 0; i < count; i++) {
    if (strcmp(ids[i], id) == 0) {
      return 1;
    }
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* Wayland session discovery                                          */

int td_tmc_pick_wayland(const char *runtime_dir, char *out, size_t cap) {
  if (runtime_dir == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  DIR *d = opendir(runtime_dir);
  if (d == NULL) {
    return TD_ERR_NOTFOUND;
  }
  char best[64];
  best[0] = '\0';
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    const char *name = ent->d_name;
    if (strncmp(name, "wayland-", 8) != 0) {
      continue;
    }
    const char *digits = name + 8;
    if (*digits == '\0') {
      continue;
    }
    int ok = 1;
    for (const char *q = digits; *q != '\0'; q++) {
      if (!isdigit((unsigned char)*q)) {
        ok = 0;
        break;
      }
    }
    if (!ok) {
      continue;
    }
    if (best[0] == '\0' || strcmp(name, best) < 0) {
      copy_bounded(best, sizeof(best), name);
    }
  }
  closedir(d);
  if (best[0] == '\0') {
    return TD_ERR_NOTFOUND;
  }
  copy_bounded(out, cap, best);
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* wallpaper library model                                            */

int td_tmc_safe_name(const char *value, char *out, size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  if (value == NULL || value[0] == '\0') {
    value = "wallpaper";
  }
  const char *base = strrchr(value, '/');
  base = base != NULL ? base + 1 : value;

  char tmp[512];
  size_t o = 0;
  for (size_t i = 0; base[i] != '\0' && o + 1 < sizeof(tmp); i++) {
    unsigned char c = (unsigned char)base[i];
    if (c >= 0x80) {
      tmp[o++] = (char)c; /* keep UTF-8 letters/numbers as-is */
    } else if (isalnum(c) || c == '.' || c == '_' || c == '-' || c == ' ') {
      tmp[o++] = (char)c;
    } else {
      tmp[o++] = '_';
    }
  }
  tmp[o] = '\0';

  /* Drop leading dots (hidden-file guard), then truncate to 128 bytes. */
  size_t start = 0;
  while (tmp[start] == '.') {
    start++;
  }
  size_t n = strlen(tmp + start);
  size_t limit = 128;
  if (n > limit) {
    n = limit;
    /* Do not split a UTF-8 sequence. */
    while (n > 0 && ((unsigned char)tmp[start + n] & 0xC0) == 0x80) {
      n--;
    }
  }
  if (n == 0) {
    copy_bounded(out, cap, "wallpaper");
    return TD_OK;
  }
  if (n >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, tmp + start, n);
  out[n] = '\0';
  return TD_OK;
}

const char *td_tmc_wallpaper_ext_kind(const char *ext) {
  if (ext == NULL) {
    return NULL;
  }
  const char *e = ext[0] == '.' ? ext + 1 : ext;
  char lower[16];
  size_t n = strlen(e);
  if (n >= sizeof(lower)) {
    return NULL;
  }
  for (size_t i = 0; i <= n; i++) {
    lower[i] = (char)tolower((unsigned char)e[i]);
  }
  static const char *image[] = {"png", "jpg",  "jpeg", "webp", "avif",
                                "bmp", "tif",  "tiff", "jxl",  "heic",
                                "heif", "svg"};
  static const char *video[] = {"mp4", "m4v", "webm", "mkv",
                                "mov", "avi", "ogv"};
  if (strcmp(lower, "gif") == 0) {
    return "animated";
  }
  for (size_t i = 0; i < sizeof(image) / sizeof(image[0]); i++) {
    if (strcmp(lower, image[i]) == 0) {
      return "image";
    }
  }
  for (size_t i = 0; i < sizeof(video) / sizeof(video[0]); i++) {
    if (strcmp(lower, video[i]) == 0) {
      return "video";
    }
  }
  return NULL;
}

int td_tmc_wallpaper_id_valid(const char *id) {
  if (id == NULL) {
    return 0;
  }
  size_t n = 0;
  for (; id[n] != '\0'; n++) {
    char c = id[n];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return 0;
    }
    if (n >= 64) {
      return 0;
    }
  }
  return n == 64;
}

int td_tmc_display_id_valid(const char *id) {
  if (id == NULL) {
    return 0;
  }
  size_t n = strlen(id);
  if (n < 1 || n > 220) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = id[i];
    if (!(isalnum((unsigned char)c) || c == ':' || c == '.' || c == '_' ||
          c == '-')) {
      return 0;
    }
  }
  return 1;
}

static const td_tmc_wallpaper *find_wallpaper(const td_tmc_wallpaper *catalog,
                                              size_t count,
                                              const char *id) {
  for (size_t i = 0; i < count; i++) {
    if (strcmp(catalog[i].id, id) == 0) {
      return &catalog[i];
    }
  }
  return NULL;
}

static int valid_fit(const char *fit) {
  return fit != NULL &&
         (strcmp(fit, "cover") == 0 || strcmp(fit, "contain") == 0 ||
          strcmp(fit, "stretch") == 0);
}

int td_tmc_wallpaper_normalize(const td_tmc_wallpaper *catalog,
                               size_t catalog_count,
                               const td_tmc_assignment_input *inputs,
                               size_t input_count,
                               td_tmc_wallpaper_config *out) {
  if (out == NULL || (catalog == NULL && catalog_count > 0) ||
      (inputs == NULL && input_count > 0)) {
    return TD_ERR_INVALID;
  }
  if (input_count > TD_TMC_WP_MAX) {
    return TD_ERR_NOMEM;
  }
  memset(out, 0, sizeof(*out));

  for (size_t i = 0; i < input_count; i++) {
    const td_tmc_assignment_input *in = &inputs[i];
    if (!td_tmc_display_id_valid(in->display_id)) {
      return TD_ERR_INVALID;
    }
    for (size_t j = 0; j < out->count; j++) {
      if (strcmp(out->items[j].display_id, in->display_id) == 0) {
        return TD_ERR_INVALID; /* duplicate display assignment */
      }
    }
    const td_tmc_wallpaper *item = in->id != NULL
                                       ? find_wallpaper(catalog, catalog_count,
                                                        in->id)
                                       : NULL;
    if (item == NULL) {
      return TD_ERR_NOTFOUND;
    }
    td_tmc_assignment *a = &out->items[out->count++];
    copy_bounded(a->display_id, sizeof(a->display_id), in->display_id);
    copy_bounded(a->id, sizeof(a->id), item->id);
    copy_bounded(a->name, sizeof(a->name), item->name);
    copy_bounded(a->file, sizeof(a->file), item->file);
    copy_bounded(a->kind, sizeof(a->kind), item->kind);
    copy_bounded(a->fit, sizeof(a->fit), valid_fit(in->fit) ? in->fit
                                                            : "cover");
  }
  return TD_OK;
}

int td_tmc_path_within(const char *root, const char *path) {
  if (root == NULL || path == NULL) {
    return 0;
  }
  size_t rl = strlen(root);
  if (rl == 0) {
    return 0;
  }
  while (rl > 1 && root[rl - 1] == '/') {
    rl--;
  }
  if (strncmp(path, root, rl) != 0) {
    return 0;
  }
  if (path[rl] == '\0') {
    return 1; /* identical path */
  }
  return path[rl] == '/';
}

/* ------------------------------------------------------------------ */
/* desktop environment                                                */

static int env_add(td_tmc_desktop_env *out, const char *key,
                   const char *value) {
  if (out->count >= TD_TMC_ENV_VARS) {
    return TD_ERR_NOMEM;
  }
  td_tmc_env_var *v = &out->items[out->count];
  copy_bounded(v->key, sizeof(v->key), key);
  if (strlen(value) >= sizeof(v->value)) {
    return TD_ERR_NOMEM;
  }
  copy_bounded(v->value, sizeof(v->value), value);
  out->count++;
  return TD_OK;
}

int td_tmc_build_desktop_env(const char *runtime_env, unsigned long uid,
                             const char *session_type_env,
                             const char *wayland_env, const char *dbus_env,
                             td_tmc_desktop_env *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));

  char runtime[TD_TMC_ENV_VALUE_MAX];
  if (runtime_env != NULL && runtime_env[0] != '\0') {
    copy_bounded(runtime, sizeof(runtime), runtime_env);
  } else {
    int n = snprintf(runtime, sizeof(runtime), "/run/user/%lu", uid);
    if (n < 0 || (size_t)n >= sizeof(runtime)) {
      return TD_ERR_INVALID;
    }
  }
  int rc = env_add(out, "XDG_RUNTIME_DIR", runtime);
  if (rc != TD_OK) {
    return rc;
  }

  const char *session = session_type_env;
  if (session == NULL || session[0] == '\0') {
    session = "wayland";
  }
  rc = env_add(out, "XDG_SESSION_TYPE", session);
  if (rc != TD_OK) {
    return rc;
  }

  char wayland[64];
  wayland[0] = '\0';
  if (wayland_env != NULL && wayland_env[0] != '\0') {
    copy_bounded(wayland, sizeof(wayland), wayland_env);
  } else {
    (void)td_tmc_pick_wayland(runtime, wayland, sizeof(wayland));
  }
  if (wayland[0] != '\0') {
    rc = env_add(out, "WAYLAND_DISPLAY", wayland);
    if (rc != TD_OK) {
      return rc;
    }
  }

  if (dbus_env != NULL && dbus_env[0] != '\0') {
    rc = env_add(out, "DBUS_SESSION_BUS_ADDRESS", dbus_env);
  } else if (wayland[0] != '\0') {
    char address[TD_TMC_ENV_VALUE_MAX];
    int n = snprintf(address, sizeof(address), "unix:path=%s/bus", runtime);
    if (n < 0 || (size_t)n >= sizeof(address)) {
      return TD_ERR_INVALID;
    }
    rc = env_add(out, "DBUS_SESSION_BUS_ADDRESS", address);
  } else {
    rc = TD_OK;
  }
  return rc;
}

/* ------------------------------------------------------------------ */
/* managed app process identity / stop plans                          */

static const td_tmc_app_def app_defs[] = {
    {"tmc", "TMC", "src/index.js", "run-tmc.sh", 10000},
    {"tmf", "TMF", "src/index.js", "run-tmf.sh", 10000},
    {"tmg", "TMG", "server/server.js", "run-tmg.sh", 10000},
    {"tml", "TML", "src/index.js", "run-tml.sh", 40000},
    {"tms", "TMS", "src/index.js", "run-tms.sh", 10000},
    {"tmt", "TMT", "src/index.js", "run-tmt.sh", 10000},
    {"tmssh", "TMSSH", "src/index.js", "run-tmssh.sh", 10000},
    {"tmv", "TMV", "server.js", "run-tmv.sh", 10000},
};

size_t td_tmc_app_count(void) {
  return sizeof(app_defs) / sizeof(app_defs[0]);
}

const td_tmc_app_def *td_tmc_app_at(size_t index) {
  return index < td_tmc_app_count() ? &app_defs[index] : NULL;
}

const td_tmc_app_def *td_tmc_app_find(const char *id) {
  if (id == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < td_tmc_app_count(); i++) {
    if (strcmp(app_defs[i].id, id) == 0) {
      return &app_defs[i];
    }
  }
  return NULL;
}

int td_tmc_is_node_runtime(const char *exe_basename) {
  if (exe_basename == NULL) {
    return 0;
  }
  const char *base = strrchr(exe_basename, '/');
  base = base != NULL ? base + 1 : exe_basename;
  const char *bslash = strrchr(base, '\\');
  if (bslash != NULL) {
    base = bslash + 1;
  }
  char lower[64];
  size_t n = strlen(base);
  if (n >= sizeof(lower)) {
    return 0;
  }
  for (size_t i = 0; i <= n; i++) {
    lower[i] = (char)tolower((unsigned char)base[i]);
  }
  if (strncmp(lower, "node", 4) != 0) {
    return 0;
  }
  const char *p = lower + 4;
  if (strncmp(p, "js", 2) == 0) {
    p += 2;
  }
  if (*p == '\0') {
    return 1;
  }
  if (*p != '-') {
    return 0;
  }
  p++;
  int digits = 0;
  for (;;) {
    if (isdigit((unsigned char)*p)) {
      digits++;
      p++;
      continue;
    }
    break;
  }
  if (digits == 0) {
    return 0;
  }
  while (*p == '.') {
    p++;
    int part = 0;
    while (isdigit((unsigned char)*p)) {
      part++;
      p++;
    }
    if (part == 0) {
      return 0;
    }
  }
  return *p == '\0';
}

int td_tmc_app_path_matches(const char *candidate, const char *app_id) {
  if (candidate == NULL || app_id == NULL) {
    return 0;
  }
  char lower_path[4096];
  char lower_id[64];
  size_t n = strlen(candidate);
  size_t m = strlen(app_id);
  if (n >= sizeof(lower_path) || m >= sizeof(lower_id)) {
    return 0;
  }
  for (size_t i = 0; i <= n; i++) {
    lower_path[i] = (char)tolower((unsigned char)candidate[i]);
  }
  for (size_t i = 0; i <= m; i++) {
    lower_id[i] = (char)tolower((unsigned char)app_id[i]);
  }
  /* Walk `/`-separated components, remembering the previous one. */
  const char *prev = NULL;
  size_t prev_len = 0;
  const char *p = lower_path;
  while (*p != '\0') {
    while (*p == '/') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *start = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t len = (size_t)(p - start);
    if (len == m && strncmp(start, lower_id, m) == 0 && prev != NULL &&
        ((prev_len == 3 && strncmp(prev, "app", 3) == 0) ||
         (prev_len == 4 && strncmp(prev, "apps", 4) == 0))) {
      return 1;
    }
    prev = start;
    prev_len = len;
  }
  return 0;
}

/* Resolve `arg` against `cwd` and normalize (path.resolve equivalent). */
static void resolve_arg(const char *cwd, const char *arg, char *out,
                        size_t cap) {
  char joined[4096];
  if (arg[0] == '/') {
    normalize_path(arg, out, cap);
    return;
  }
  int n = snprintf(joined, sizeof(joined), "%s/%s", cwd, arg);
  if (n < 0 || (size_t)n >= sizeof(joined)) {
    out[0] = '\0';
    return;
  }
  normalize_path(joined, out, cap);
}

static const char *path_basename(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash != NULL ? slash + 1 : path;
}

static int server_entry_matches(const td_tmc_proc_info *info,
                                const td_tmc_app_def *app) {
  if (!td_tmc_is_node_runtime(info->exe)) {
    return 0;
  }
  char suffix[256];
  int n = snprintf(suffix, sizeof(suffix), "/%s", app->entry);
  if (n < 0 || (size_t)n >= sizeof(suffix)) {
    return 0;
  }
  for (size_t i = 0; i < info->argc; i++) {
    const char *arg = info->args[i];
    if (arg == NULL || arg[0] == '-') {
      continue;
    }
    char candidate[4096];
    resolve_arg(info->cwd, arg, candidate, sizeof(candidate));
    if (candidate[0] == '\0') {
      continue;
    }
    size_t cl = strlen(candidate);
    size_t sl = strlen(suffix);
    if (cl >= sl && strcmp(candidate + cl - sl, suffix) == 0 &&
        td_tmc_app_path_matches(candidate, app->id)) {
      return 1;
    }
  }
  return 0;
}

static int ui_root_matches(const td_tmc_proc_info *info,
                           const td_tmc_app_def *app) {
  const char *base = path_basename(info->exe);
  char lower_base[64];
  size_t n = strlen(base);
  if (n >= sizeof(lower_base)) {
    return 0;
  }
  for (size_t i = 0; i <= n; i++) {
    lower_base[i] = (char)tolower((unsigned char)base[i]);
  }
  if (strcmp(lower_base, app->id) != 0) {
    return 0;
  }
  if (!td_tmc_app_path_matches(info->exe, app->id)) {
    return 0;
  }
  for (size_t i = 0; i < info->argc; i++) {
    if (info->args[i] != NULL && strncmp(info->args[i], "--type=", 7) == 0) {
      return 0;
    }
  }
  return 1;
}

static int launcher_matches(const td_tmc_proc_info *info,
                            const td_tmc_app_def *app) {
  for (size_t i = 0; i < info->argc; i++) {
    const char *arg = info->args[i];
    if (arg == NULL || strcmp(path_basename(arg), app->launch) != 0) {
      continue;
    }
    char candidate[4096];
    resolve_arg(info->cwd, arg, candidate, sizeof(candidate));
    if (candidate[0] != '\0' && td_tmc_app_path_matches(candidate, app->id)) {
      return 1;
    }
  }
  return 0;
}

const char *td_tmc_identify(const td_tmc_proc_info *info,
                            const td_tmc_app_def *app) {
  if (info == NULL || app == NULL) {
    return NULL;
  }
  if (server_entry_matches(info, app)) {
    return "server";
  }
  if (ui_root_matches(info, app)) {
    return "ui";
  }
  if (launcher_matches(info, app)) {
    return "launcher";
  }
  return NULL;
}

size_t td_tmc_close_window_plan(const td_tmc_stop_entry *in, size_t count,
                                td_tmc_stop_entry *out, size_t out_cap) {
  size_t written = 0;
  for (size_t i = 0; i < count; i++) {
    if (in[i].kind != NULL && strcmp(in[i].kind, "server") == 0) {
      continue;
    }
    if (out != NULL && written < out_cap) {
      out[written] = in[i];
    }
    written++;
  }
  return written;
}

/* ------------------------------------------------------------------ */
/* SHA-256                                                            */

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static uint32_t sha256_rotr(uint32_t x, int n) {
  return (x >> n) | (x << (32 - n));
}

static void sha256_transform(td_tmc_sha256 *ctx, const unsigned char *d) {
  uint32_t m[64];
  for (int i = 0; i < 16; i++) {
    m[i] = ((uint32_t)d[i * 4] << 24) | ((uint32_t)d[i * 4 + 1] << 16) |
           ((uint32_t)d[i * 4 + 2] << 8) | (uint32_t)d[i * 4 + 3];
  }
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = sha256_rotr(m[i - 15], 7) ^ sha256_rotr(m[i - 15], 18) ^
                  (m[i - 15] >> 3);
    uint32_t s1 = sha256_rotr(m[i - 2], 17) ^ sha256_rotr(m[i - 2], 19) ^
                  (m[i - 2] >> 10);
    m[i] = m[i - 16] + s0 + m[i - 7] + s1;
  }
  uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2],
           dd = ctx->state[3], e = ctx->state[4], f = ctx->state[5],
           g = ctx->state[6], h = ctx->state[7];
  for (int i = 0; i < 64; i++) {
    uint32_t s1 = sha256_rotr(e, 6) ^ sha256_rotr(e, 11) ^ sha256_rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + s1 + ch + sha256_k[i] + m[i];
    uint32_t s0 = sha256_rotr(a, 2) ^ sha256_rotr(a, 13) ^ sha256_rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = s0 + maj;
    h = g;
    g = f;
    f = e;
    e = dd + t1;
    dd = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  ctx->state[0] += a;
  ctx->state[1] += b;
  ctx->state[2] += c;
  ctx->state[3] += dd;
  ctx->state[4] += e;
  ctx->state[5] += f;
  ctx->state[6] += g;
  ctx->state[7] += h;
}

void td_tmc_sha256_init(td_tmc_sha256 *ctx) {
  ctx->state[0] = 0x6a09e667u;
  ctx->state[1] = 0xbb67ae85u;
  ctx->state[2] = 0x3c6ef372u;
  ctx->state[3] = 0xa54ff53au;
  ctx->state[4] = 0x510e527fu;
  ctx->state[5] = 0x9b05688cu;
  ctx->state[6] = 0x1f83d9abu;
  ctx->state[7] = 0x5be0cd19u;
  ctx->bitlen = 0;
  ctx->datalen = 0;
}

void td_tmc_sha256_update(td_tmc_sha256 *ctx, const void *data, size_t len) {
  const unsigned char *p = data;
  ctx->bitlen += (uint64_t)len * 8u;
  for (size_t i = 0; i < len; i++) {
    ctx->data[ctx->datalen++] = p[i];
    if (ctx->datalen == 64) {
      sha256_transform(ctx, ctx->data);
      ctx->datalen = 0;
    }
  }
}

void td_tmc_sha256_final(td_tmc_sha256 *ctx, char hex[65]) {
  size_t i = ctx->datalen;
  ctx->data[i++] = 0x80;
  if (i > 56) {
    while (i < 64) {
      ctx->data[i++] = 0;
    }
    sha256_transform(ctx, ctx->data);
    i = 0;
  }
  while (i < 56) {
    ctx->data[i++] = 0;
  }
  for (int b = 7; b >= 0; b--) {
    ctx->data[56 + (7 - b)] = (unsigned char)(ctx->bitlen >> (b * 8));
  }
  sha256_transform(ctx, ctx->data);
  static const char digits[] = "0123456789abcdef";
  for (int b = 0; b < 8; b++) {
    for (int n = 0; n < 4; n++) {
      unsigned char byte = (unsigned char)(ctx->state[b] >> ((3 - n) * 8));
      hex[(b * 4 + n) * 2] = digits[byte >> 4];
      hex[(b * 4 + n) * 2 + 1] = digits[byte & 0xF];
    }
  }
  hex[64] = '\0';
}

int td_tmc_sha256_file(const char *path, char hex[65]) {
  if (path == NULL || hex == NULL) {
    return TD_ERR_INVALID;
  }
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return TD_ERR_IO;
  }
  td_tmc_sha256 ctx;
  td_tmc_sha256_init(&ctx);
  unsigned char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
    td_tmc_sha256_update(&ctx, buf, n);
  }
  int failed = ferror(f);
  fclose(f);
  if (failed) {
    return TD_ERR_IO;
  }
  td_tmc_sha256_final(&ctx, hex);
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* /proc snapshot                                                     */

static int read_small_file(const char *path, char *out, size_t cap,
                           size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return TD_ERR_IO;
  }
  size_t n = fread(out, 1, cap - 1, f);
  int failed = ferror(f);
  fclose(f);
  if (failed) {
    return TD_ERR_IO;
  }
  out[n] = '\0';
  if (out_len != NULL) {
    *out_len = n;
  }
  return TD_OK;
}

static int read_link_path(const char *path, char *out, size_t cap) {
  ssize_t n = readlink(path, out, cap - 1);
  if (n < 0) {
    return TD_ERR_IO;
  }
  out[n] = '\0';
  return TD_OK;
}

/* /proc/<pid>/stat after the last ')': field 1 is state, 2 ppid, 20 start. */
static int parse_proc_stat(const char *text, int *out_ppid,
                           unsigned long long *out_start) {
  const char *close = strrchr(text, ')');
  if (close == NULL || close[1] == '\0') {
    return TD_ERR_INVALID;
  }
  const char *p = close + 2;
  int index = 0;
  while (*p != '\0') {
    while (*p == ' ') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *start = p;
    while (*p != '\0' && *p != ' ') {
      p++;
    }
    size_t n = (size_t)(p - start);
    if (index == 1) {
      char tmp[32];
      if (n >= sizeof(tmp)) {
        return TD_ERR_INVALID;
      }
      memcpy(tmp, start, n);
      tmp[n] = '\0';
      char *end = NULL;
      long v = strtol(tmp, &end, 10);
      if (end == tmp || *end != '\0') {
        return TD_ERR_INVALID;
      }
      *out_ppid = (int)v;
    } else if (index == 19) {
      char tmp[32];
      if (n >= sizeof(tmp)) {
        return TD_ERR_INVALID;
      }
      memcpy(tmp, start, n);
      tmp[n] = '\0';
      char *end = NULL;
      unsigned long long v = strtoull(tmp, &end, 10);
      if (end == tmp || *end != '\0') {
        return TD_ERR_INVALID;
      }
      *out_start = v;
      return TD_OK;
    }
    index++;
  }
  return TD_ERR_INVALID;
}

static int parse_proc_uid(const char *status, unsigned long *out) {
  const char *p = status;
  while (*p != '\0') {
    const char *end = strchr(p, '\n');
    if (strncmp(p, "Uid:", 4) == 0) {
      const char *v = p + 4;
      while (*v == '\t' || *v == ' ') {
        v++;
      }
      char *e = NULL;
      unsigned long uid = strtoul(v, &e, 10);
      if (e == v) {
        return TD_ERR_INVALID;
      }
      *out = uid;
      return TD_OK;
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return TD_ERR_INVALID;
}

int td_tmc_read_proc(int pid, unsigned long uid, td_tmc_proc *out) {
  if (pid <= 0 || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  out->pid = pid;

  char path[64];
  char stat_text[4096];
  char status_text[8192];
  snprintf(path, sizeof(path), "/proc/%d/stat", pid);
  if (read_small_file(path, stat_text, sizeof(stat_text), NULL) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  snprintf(path, sizeof(path), "/proc/%d/status", pid);
  if (read_small_file(path, status_text, sizeof(status_text), NULL) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  unsigned long proc_uid = 0;
  if (parse_proc_uid(status_text, &proc_uid) != TD_OK || proc_uid != uid) {
    return TD_ERR_NOTFOUND;
  }
  out->uid = proc_uid;
  if (parse_proc_stat(stat_text, &out->ppid, &out->start_time) != TD_OK) {
    return TD_ERR_INVALID;
  }

  char cmdline[65536];
  size_t cmd_len = 0;
  snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
  if (read_small_file(path, cmdline, sizeof(cmdline), &cmd_len) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  size_t pos = 0;
  while (pos < cmd_len) {
    size_t start = pos;
    while (pos < cmd_len && cmdline[pos] != '\0') {
      pos++;
    }
    size_t n = pos - start;
    if (n > 0) {
      if (out->argc >= TD_TMC_PROC_ARGS) {
        return TD_ERR_NOMEM;
      }
      if (n >= TD_TMC_PROC_ARG_MAX) {
        n = TD_TMC_PROC_ARG_MAX - 1;
      }
      memcpy(out->args[out->argc], cmdline + start, n);
      out->args[out->argc][n] = '\0';
      out->arg_ptrs[out->argc] = out->args[out->argc];
      out->argc++;
    }
    pos++; /* skip the NUL */
  }

  snprintf(path, sizeof(path), "/proc/%d/exe", pid);
  if (read_link_path(path, out->exe, sizeof(out->exe)) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  snprintf(path, sizeof(path), "/proc/%d/cwd", pid);
  if (read_link_path(path, out->cwd, sizeof(out->cwd)) != TD_OK) {
    return TD_ERR_NOTFOUND;
  }
  return TD_OK;
}

int td_tmc_proc_snapshot(unsigned long uid, td_tmc_proc *out, size_t max,
                         size_t *count) {
  if (out == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  DIR *d = opendir("/proc");
  if (d == NULL) {
    return TD_ERR_IO;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    const char *name = ent->d_name;
    if (*name == '\0') {
      continue;
    }
    int numeric = 1;
    for (const char *q = name; *q != '\0'; q++) {
      if (!isdigit((unsigned char)*q)) {
        numeric = 0;
        break;
      }
    }
    if (!numeric) {
      continue;
    }
    int pid = atoi(name);
    if (pid <= 0 || *count >= max) {
      continue;
    }
    if (td_tmc_read_proc(pid, uid, &out[*count]) == TD_OK) {
      (*count)++;
    }
  }
  closedir(d);
  return TD_OK;
}

int td_tmc_services_snapshot(const td_tmc_proc *procs, size_t count,
                             td_tmc_service *out, size_t max) {
  if ((procs == NULL && count > 0) || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, max * sizeof(*out));
  size_t apps = td_tmc_app_count();
  if (apps > max) {
    apps = max;
  }
  for (size_t a = 0; a < apps; a++) {
    const td_tmc_app_def *def = td_tmc_app_at(a);
    td_tmc_service *svc = &out[a];
    svc->id = def->id;
    for (size_t i = 0; i < count; i++) {
      td_tmc_proc_info info;
      info.args = procs[i].arg_ptrs;
      info.argc = procs[i].argc;
      copy_bounded(info.exe, sizeof(info.exe), procs[i].exe);
      copy_bounded(info.cwd, sizeof(info.cwd), procs[i].cwd);
      const char *kind = td_tmc_identify(&info, def);
      if (kind == NULL) {
        continue;
      }
      int pid = procs[i].pid;
      if (strcmp(kind, "server") == 0) {
        if (svc->server_count < TD_TMC_SERVICE_MAX) {
          svc->server_pids[svc->server_count++] = pid;
        }
      } else if (strcmp(kind, "ui") == 0) {
        if (svc->ui_count < TD_TMC_SERVICE_MAX) {
          svc->ui_pids[svc->ui_count++] = pid;
        }
      } else {
        if (svc->launcher_count < TD_TMC_SERVICE_MAX) {
          svc->launcher_pids[svc->launcher_count++] = pid;
        }
      }
    }
    svc->running = svc->server_count > 0 || svc->ui_count > 0 ||
                   svc->launcher_count > 0;
  }
  return TD_OK;
}

size_t td_tmc_stop_plan(const td_tmc_service *svc, td_tmc_stop_entry *out,
                        size_t cap) {
  if (svc == NULL) {
    return 0;
  }
  size_t written = 0;
  const char *kinds[3] = {"launcher", "ui", "server"};
  for (int k = 0; k < 3; k++) {
    const int *pids = k == 0 ? svc->launcher_pids
                             : (k == 1 ? svc->ui_pids : svc->server_pids);
    size_t n = k == 0 ? svc->launcher_count
                      : (k == 1 ? svc->ui_count : svc->server_count);
    for (size_t i = 0; i < n; i++) {
      int duplicate = 0;
      for (size_t j = 0; j < written && out != NULL; j++) {
        if (out[j].pid == pids[i]) {
          duplicate = 1;
          break;
        }
      }
      if (duplicate) {
        continue;
      }
      if (out != NULL && written < cap) {
        out[written].kind = kinds[k];
        out[written].pid = pids[i];
      }
      written++;
    }
  }
  return written;
}

int td_tmc_lock_held(const char *path) {
  if (path == NULL) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(path, &st) != 0) {
    return -1;
  }
  char key[64];
  snprintf(key, sizeof(key), "%02x:%02x:%llu", major(st.st_dev),
           minor(st.st_dev), (unsigned long long)st.st_ino);

  FILE *f = fopen("/proc/locks", "r");
  if (f == NULL) {
    return -1;
  }
  char line[512];
  int held = 0;
  while (fgets(line, sizeof(line), f) != NULL) {
    char *save = NULL;
    int is_flock = 0;
    int key_found = 0;
    for (char *tok = strtok_r(line, " \t\n", &save); tok != NULL;
         tok = strtok_r(NULL, " \t\n", &save)) {
      if (strcmp(tok, "FLOCK") == 0) {
        is_flock = 1;
      } else if (strcmp(tok, key) == 0) {
        key_found = 1;
      }
    }
    if (is_flock && key_found) {
      held = 1;
      break;
    }
  }
  fclose(f);
  return held;
}

/* ------------------------------------------------------------------ */
/* wallpaper catalog JSON / SVG safety                                */

static int catalog_object(const char **pp, td_tmc_wallpaper *w,
                          int *has_id) {
  const char *p = *pp;
  memset(w, 0, sizeof(*w));
  *has_id = 0;
  if (*p != '{') {
    return TD_ERR_INVALID;
  }
  p++;
  json_skip_ws(&p);
  if (*p == '}') {
    p++;
    *pp = p;
    return TD_OK;
  }
  for (;;) {
    json_skip_ws(&p);
    char key[32];
    int rc = json_read_string(&p, key, sizeof(key));
    if (rc != TD_OK) {
      return rc;
    }
    json_skip_ws(&p);
    if (*p != ':') {
      return TD_ERR_INVALID;
    }
    p++;
    json_skip_ws(&p);
    if (*p == '"') {
      char value[TD_TMC_WP_FILE_MAX];
      rc = json_read_string(&p, value, sizeof(value));
      if (rc != TD_OK) {
        return rc;
      }
      if (strcmp(key, "id") == 0) {
        copy_bounded(w->id, sizeof(w->id), value);
        *has_id = 1;
      } else if (strcmp(key, "name") == 0) {
        copy_bounded(w->name, sizeof(w->name), value);
      } else if (strcmp(key, "file") == 0) {
        copy_bounded(w->file, sizeof(w->file), value);
      } else if (strcmp(key, "kind") == 0) {
        copy_bounded(w->kind, sizeof(w->kind), value);
      }
    } else {
      rc = json_skip_value(&p);
      if (rc != TD_OK) {
        return rc;
      }
    }
    json_skip_ws(&p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == '}') {
      p++;
      *pp = p;
      return TD_OK;
    }
    return TD_ERR_INVALID;
  }
}

int td_tmc_wallpaper_catalog_parse(const char *json, td_tmc_wallpaper *items,
                                   size_t max, size_t *count) {
  if (json == NULL || count == NULL || (items == NULL && max > 0)) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  const char *p = json;
  json_skip_ws(&p);
  if (*p != '[') {
    return TD_ERR_INVALID;
  }
  p++;
  json_skip_ws(&p);
  if (*p == ']') {
    p++;
    json_skip_ws(&p);
    return *p == '\0' ? TD_OK : TD_ERR_INVALID;
  }
  for (;;) {
    json_skip_ws(&p);
    td_tmc_wallpaper w;
    int has_id = 0;
    int rc = catalog_object(&p, &w, &has_id);
    if (rc != TD_OK) {
      return rc;
    }
    if (has_id && *count < max) {
      items[*count] = w;
      (*count)++;
    }
    json_skip_ws(&p);
    if (*p == ',') {
      p++;
      continue;
    }
    if (*p == ']') {
      p++;
      json_skip_ws(&p);
      return *p == '\0' ? TD_OK : TD_ERR_INVALID;
    }
    return TD_ERR_INVALID;
  }
}

static int ci_contains(const char *hay, size_t len, const char *needle) {
  size_t n = strlen(needle);
  if (n == 0) {
    return 1;
  }
  for (size_t i = 0; i + n <= len; i++) {
    size_t j = 0;
    while (j < n && tolower((unsigned char)hay[i + j]) == needle[j]) {
      j++;
    }
    if (j == n) {
      return 1;
    }
  }
  return 0;
}

static int svg_has_root(const char *s, size_t len) {
  size_t limit = len < 4096 ? len : 4096;
  for (size_t i = 0; i + 4 <= limit; i++) {
    if (tolower((unsigned char)s[i]) == '<' &&
        tolower((unsigned char)s[i + 1]) == 's' &&
        tolower((unsigned char)s[i + 2]) == 'v' &&
        tolower((unsigned char)s[i + 3]) == 'g') {
      if (i + 4 < limit &&
          (isspace((unsigned char)s[i + 4]) || s[i + 4] == '>')) {
        return 1;
      }
    }
  }
  return 0;
}

static int svg_has_on_attribute(const char *s, size_t len) {
  for (size_t i = 0; i + 3 < len; i++) {
    if (i > 0 && isalnum((unsigned char)s[i - 1])) {
      continue;
    }
    if (tolower((unsigned char)s[i]) != 'o' ||
        tolower((unsigned char)s[i + 1]) != 'n') {
      continue;
    }
    size_t j = i + 2;
    if (!isalpha((unsigned char)s[j])) {
      continue;
    }
    while (j < len && isalpha((unsigned char)s[j])) {
      j++;
    }
    while (j < len && isspace((unsigned char)s[j])) {
      j++;
    }
    if (j < len && s[j] == '=') {
      return 1;
    }
  }
  return 0;
}

/* `url(...)`/`href="..."` must stay local (#) or data:image/. */
static int svg_has_remote_reference(const char *s, size_t len, int href) {
  const char *needle = href ? "href" : "url(";
  size_t nlen = strlen(needle);
  for (size_t i = 0; i + nlen <= len; i++) {
    if (i > 0 && isalnum((unsigned char)s[i - 1])) {
      continue;
    }
    size_t j = 0;
    while (j < nlen && tolower((unsigned char)s[i + j]) == needle[j]) {
      j++;
    }
    if (j != nlen) {
      continue;
    }
    size_t k = i + nlen;
    while (k < len && isspace((unsigned char)s[k])) {
      k++;
    }
    if (href) {
      if (k >= len || s[k] != '=') {
        continue;
      }
      k++;
      while (k < len && isspace((unsigned char)s[k])) {
        k++;
      }
    }
    if (k >= len || (s[k] != '"' && s[k] != '\'')) {
      continue;
    }
    k++;
    if (k < len && s[k] == '#') {
      continue;
    }
    if (k + 11 <= len && ci_contains(s + k, 11, "data:image/")) {
      continue;
    }
    return 1;
  }
  return 0;
}

int td_tmc_svg_safe(const char *svg, size_t len) {
  if (svg == NULL || len == 0) {
    return 0;
  }
  if (!svg_has_root(svg, len)) {
    return 0;
  }
  if (ci_contains(svg, len, "<script") || ci_contains(svg, len, "<foreignobject") ||
      ci_contains(svg, len, "javascript:") || ci_contains(svg, len, "@import")) {
    return 0;
  }
  if (svg_has_on_attribute(svg, len)) {
    return 0;
  }
  if (svg_has_remote_reference(svg, len, 0) ||
      svg_has_remote_reference(svg, len, 1)) {
    return 0;
  }
  return 1;
}

/* ------------------------------------------------------------------ */
/* spawn                                                              */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void append_err(char *err, size_t errcap, size_t *used,
                       const char *data, size_t len) {
  if (err == NULL || errcap == 0 || *used + 1 >= errcap) {
    return;
  }
  size_t n = len;
  if (*used + n >= errcap) {
    n = errcap - 1 - *used;
  }
  memcpy(err + *used, data, n);
  *used += n;
  err[*used] = '\0';
}

extern char **environ;

int td_tmc_spawn(const td_tmc_launch *plan, const td_tmc_desktop_env *env,
                 unsigned timeout_ms, char *err, size_t errcap,
                 int *exit_status, int *pid_out) {
  if (plan == NULL || plan->command[0] == '\0' || exit_status == NULL) {
    return TD_ERR_INVALID;
  }
  if (err != NULL && errcap > 0) {
    err[0] = '\0';
  }
  *exit_status = -1;
  if (pid_out != NULL) {
    *pid_out = -1;
  }

  int pipefd[2];
  if (pipe(pipefd) != 0) {
    return TD_ERR_IO;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return TD_ERR_IO;
  }
  if (pid == 0) {
    close(pipefd[0]);
    if (dup2(pipefd[1], STDERR_FILENO) < 0) {
      _exit(127);
    }
    if (pipefd[1] != STDERR_FILENO) {
      close(pipefd[1]);
    }
    if (env != NULL) {
      for (size_t i = 0; i < env->count; i++) {
        setenv(env->items[i].key, env->items[i].value, 1);
      }
    }
    if (plan->cwd[0] != '\0' && chdir(plan->cwd) != 0) {
      dprintf(STDERR_FILENO, "td-tmc: chdir %s: %s\n", plan->cwd,
              strerror(errno));
      _exit(127);
    }
    char *argv[TD_TMC_ARGV_MAX + 2];
    size_t argc = 0;
    argv[argc++] = (char *)plan->command;
    for (size_t i = 0; i < plan->argc && argc < TD_TMC_ARGV_MAX + 1; i++) {
      argv[argc++] = (char *)plan->args[i];
    }
    argv[argc] = NULL;
    execvp(plan->command, argv);
    dprintf(STDERR_FILENO, "td-tmc: exec %s: %s\n", plan->command,
            strerror(errno));
    _exit(127);
  }

  close(pipefd[1]);
  if (pid_out != NULL) {
    *pid_out = (int)pid;
  }
  unsigned tmo = timeout_ms != 0 ? timeout_ms : 5000;
  long deadline = mono_ms() + (long)tmo;
  size_t used = 0;
  int status = 0;
  int reaped = 0;
  int fd = pipefd[0];

  while (!reaped) {
    long left = deadline - mono_ms();
    if (left < 0) {
      left = 0;
    }
    if (fd >= 0) {
      struct pollfd pfd;
      pfd.fd = fd;
      pfd.events = POLLIN;
      pfd.revents = 0;
      int pr = poll(&pfd, 1, (int)left);
      if (pr > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
        char buf[512];
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r > 0) {
          append_err(err, errcap, &used, buf, (size_t)r);
          continue;
        }
        if (r == 0) {
          close(fd);
          fd = -1;
        }
      } else if (pr < 0 && errno != EINTR) {
        close(fd);
        fd = -1;
      }
    } else {
      poll(NULL, 0, 20);
    }

    pid_t w = waitpid(pid, &status, WNOHANG);
    if (w == pid) {
      reaped = 1;
      break;
    }
    if (w < 0 && errno != EINTR) {
      break;
    }
    if (fd >= 0 && mono_ms() >= deadline) {
      kill(pid, SIGKILL);
      break;
    }
    if (fd < 0 && mono_ms() >= deadline) {
      kill(pid, SIGKILL);
      break;
    }
  }
  if (!reaped) {
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
  }
  if (fd >= 0) {
    /* Drain remaining stderr after the child is gone. */
    char buf[512];
    ssize_t r;
    while ((r = read(fd, buf, sizeof(buf))) > 0) {
      append_err(err, errcap, &used, buf, (size_t)r);
    }
    close(fd);
  }
  if (WIFEXITED(status)) {
    *exit_status = WEXITSTATUS(status);
  } else {
    *exit_status = -1;
  }
  return TD_OK;
}

static void w_json_string(writer *w, const char *s) {
  w_printf(w, "\"");
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    switch (*p) {
      case '"': w_printf(w, "\\\""); break;
      case '\\': w_printf(w, "\\\\"); break;
      case '\n': w_printf(w, "\\n"); break;
      case '\r': w_printf(w, "\\r"); break;
      case '\t': w_printf(w, "\\t"); break;
      case '\b': w_printf(w, "\\b"); break;
      case '\f': w_printf(w, "\\f"); break;
      default:
        if (*p < 0x20) {
          w_printf(w, "\\u%04x", (unsigned)*p);
        } else {
          w_printf(w, "%c", (char)*p);
        }
    }
  }
  w_printf(w, "\"");
}

int td_tmc_wallpaper_config_json(const td_tmc_wallpaper_config *config,
                                 unsigned long long revision, char *out,
                                 size_t cap) {
  if (config == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  writer w = {out, cap, 0, 0};
  out[0] = '\0';
  w_printf(&w, "{\n  \"version\": 1,\n  \"assignments\": [");
  for (size_t i = 0; i < config->count; i++) {
    const td_tmc_assignment *a = &config->items[i];
    w_printf(&w, "%s\n    {\n      \"displayId\": ", i == 0 ? "" : ",");
    w_json_string(&w, a->display_id);
    w_printf(&w, ",\n      \"id\": ");
    w_json_string(&w, a->id);
    w_printf(&w, ",\n      \"file\": ");
    w_json_string(&w, a->file);
    w_printf(&w, ",\n      \"name\": ");
    w_json_string(&w, a->name);
    w_printf(&w, ",\n      \"kind\": ");
    w_json_string(&w, a->kind);
    w_printf(&w, ",\n      \"fit\": ");
    w_json_string(&w, a->fit);
    w_printf(&w, "\n    }");
  }
  if (config->count > 0) {
    w_printf(&w, "\n  ");
  }
  w_printf(&w, "],\n  \"revision\": %llu\n}\n", revision);
  return w.failed ? TD_ERR_NOMEM : TD_OK;
}

static unsigned long long read_previous_revision(const char *path) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return 0;
  }
  char buf[65536];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  const char *p = strstr(buf, "\"revision\"");
  if (p == NULL) {
    return 0;
  }
  p += strlen("\"revision\"");
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
    p++;
  }
  if (*p != ':') {
    return 0;
  }
  p++;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
    p++;
  }
  if (!isdigit((unsigned char)*p)) {
    return 0;
  }
  char *end = NULL;
  unsigned long long v = strtoull(p, &end, 10);
  if (end == p) {
    return 0;
  }
  return v;
}

static int mkdir_parents(const char *path) {
  char buf[4096];
  size_t n = strlen(path);
  if (n == 0 || n >= sizeof(buf)) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, path, n + 1);
  for (size_t i = 1; i < n; i++) {
    if (buf[i] != '/') {
      continue;
    }
    buf[i] = '\0';
    if (mkdir(buf, 0700) != 0 && errno != EEXIST) {
      return TD_ERR_IO;
    }
    buf[i] = '/';
  }
  return TD_OK;
}

int td_tmc_wallpaper_save(const td_tmc_wallpaper_config *config,
                          const char *path,
                          unsigned long long fallback_revision,
                          unsigned long long *out_revision) {
  if (config == NULL || path == NULL || path[0] == '\0') {
    return TD_ERR_INVALID;
  }
  int rc = mkdir_parents(path);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned long long previous = read_previous_revision(path);
  unsigned long long revision =
      previous > 0 ? previous + 1 : fallback_revision;

  size_t cap = 4096 + config->count * 1024;
  char *json = malloc(cap);
  if (json == NULL) {
    return TD_ERR_NOMEM;
  }
  rc = td_tmc_wallpaper_config_json(config, revision, json, cap);
  if (rc != TD_OK) {
    free(json);
    return rc;
  }

  char temp[4096];
  int m = snprintf(temp, sizeof(temp), "%s.%ld.tmp", path, (long)getpid());
  if (m < 0 || (size_t)m >= sizeof(temp)) {
    free(json);
    return TD_ERR_INVALID;
  }
  int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) {
    free(json);
    return TD_ERR_IO;
  }
  size_t len = strlen(json);
  size_t written = 0;
  while (written < len) {
    ssize_t w = write(fd, json + written, len - written);
    if (w <= 0) {
      close(fd);
      remove(temp);
      free(json);
      return TD_ERR_IO;
    }
    written += (size_t)w;
  }
  close(fd);
  free(json);
  if (rename(temp, path) != 0) {
    remove(temp);
    return TD_ERR_IO;
  }
  if (out_revision != NULL) {
    *out_revision = revision;
  }
  return TD_OK;
}

int td_tmc_spawn_detached(const td_tmc_launch *plan,
                          const td_tmc_desktop_env *env, int *pid_out) {
  if (plan == NULL || plan->command[0] == '\0' || pid_out == NULL) {
    return TD_ERR_INVALID;
  }
  *pid_out = -1;
  pid_t pid = fork();
  if (pid < 0) {
    return TD_ERR_IO;
  }
  if (pid == 0) {
    setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO) {
        close(devnull);
      }
    }
    if (env != NULL) {
      for (size_t i = 0; i < env->count; i++) {
        setenv(env->items[i].key, env->items[i].value, 1);
      }
    }
    if (plan->cwd[0] != '\0' && chdir(plan->cwd) != 0) {
      _exit(127);
    }
    char *argv[TD_TMC_ARGV_MAX + 2];
    size_t argc = 0;
    argv[argc++] = (char *)plan->command;
    for (size_t i = 0; i < plan->argc && argc < TD_TMC_ARGV_MAX + 1; i++) {
      argv[argc++] = (char *)plan->args[i];
    }
    argv[argc] = NULL;
    execvp(plan->command, argv);
    _exit(127);
  }
  *pid_out = (int)pid;
  return TD_OK;
}
