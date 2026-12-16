/* td-web-inventory.c — P0: measure the HTML/CSS/JS subset the TM* apps use.
 *
 * Walks App web and public trees, tokenizes every page with libtd-web and
 * prints a markdown report (docs/td/engine-inventory.md).  The report is what
 * the CSS/layout/JS phases implement against: nothing is guessed.
 *
 * Usage: td-web-inventory [APP_ROOT]  (default: App)
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "td-web.h"

#define MAX_ENTRIES 512
#define NAME_CAP 64

struct count {
  char name[NAME_CAP];
  size_t uses;
};

struct table {
  struct count items[MAX_ENTRIES];
  size_t n;
};

struct totals {
  size_t html_files;
  size_t css_files;
  size_t js_files;
  size_t html_bytes;
  size_t css_bytes;
  size_t js_bytes;
};

static void bump(struct table *t, const char *name) {
  if (name[0] == '\0') {
    return;
  }
  for (size_t i = 0; i < t->n; i++) {
    if (strcmp(t->items[i].name, name) == 0) {
      t->items[i].uses++;
      return;
    }
  }
  if (t->n < MAX_ENTRIES) {
    snprintf(t->items[t->n].name, NAME_CAP, "%s", name);
    t->items[t->n].uses = 1;
    t->n++;
  }
}

static char *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return NULL;
  }
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return NULL;
  }
  long size = ftell(f);
  if (size < 0) {
    fclose(f);
    return NULL;
  }
  rewind(f);
  char *buf = malloc((size_t)size + 1);
  if (buf == NULL) {
    fclose(f);
    return NULL;
  }
  size_t got = fread(buf, 1, (size_t)size, f);
  fclose(f);
  buf[got] = '\0';
  *len = got;
  return buf;
}

/* ---- HTML -------------------------------------------------------------- */

struct html_scan {
  struct table *tags;
  struct table *attrs;
};

static int on_html(const td_web_token *tok, void *user) {
  struct html_scan *s = user;
  if (tok->type == TD_WEB_TOKEN_START || tok->type == TD_WEB_TOKEN_END) {
    bump(s->tags, tok->name);
  }
  if (tok->type == TD_WEB_TOKEN_START) {
    for (size_t i = 0; i < tok->attr_count; i++) {
      bump(s->attrs, tok->attrs[i].name);
    }
  }
  return 0;
}

static void scan_html(const char *path, size_t len, struct totals *tot,
                      struct html_scan *scan) {
  char *src = read_file(path, &len);
  if (src == NULL) {
    return;
  }
  tot->html_files++;
  tot->html_bytes += len;
  (void)td_web_html_tokens(src, len, on_html, scan);
  free(src);
}

/* ---- CSS --------------------------------------------------------------- */

static void scan_css(const char *path, size_t len, struct totals *tot,
                     struct table *props) {
  char *src = read_file(path, &len);
  if (src == NULL) {
    return;
  }
  tot->css_files++;
  tot->css_bytes += len;
  int depth = 0;
  size_t i = 0;
  while (i < len) {
    char c = src[i];
    if (c == '/' && i + 1 < len && src[i + 1] == '*') {
      size_t end = i + 2;
      while (end + 1 < len && !(src[end] == '*' && src[end + 1] == '/')) {
        end++;
      }
      i = end + 2;
      continue;
    }
    if (c == '"' || c == '\'') {
      char q = c;
      i++;
      while (i < len && src[i] != q) {
        if (src[i] == '\\' && i + 1 < len) {
          i++;
        }
        i++;
      }
      i++;
      continue;
    }
    if (c == '{') {
      depth++;
      i++;
      continue;
    }
    if (c == '}') {
      depth = depth > 0 ? depth - 1 : 0;
      i++;
      continue;
    }
    if (depth > 0 && (isalpha((unsigned char)c) != 0 || c == '-')) {
      size_t start = i;
      while (i < len &&
             (isalnum((unsigned char)src[i]) != 0 || src[i] == '-')) {
        i++;
      }
      /* Only a declaration has ':' right after the property name. */
      size_t j = i;
      while (j < len && (src[j] == ' ' || src[j] == '\t')) {
        j++;
      }
      if (j < len && src[j] == ':' && i - start < NAME_CAP) {
        char name[NAME_CAP];
        snprintf(name, sizeof(name), "%.*s", (int)(i - start), src + start);
        bump(props, name);
      }
      continue;
    }
    i++;
  }
  free(src);
}

/* ---- JS ---------------------------------------------------------------- */

static const char *const JS_APIS[] = {
    "document.",         "querySelector",     "getElementById",
    "getElementsByClassName", "addEventListener", "removeEventListener",
    "classList",         "innerHTML",         "textContent",
    "setTimeout",        "setInterval",       "requestAnimationFrame",
    "fetch(",            "XMLHttpRequest",    "localStorage",
    "JSON.",             "Promise",           "async ",
    "await ",            "=>",                "function ",
    "let ",              "const ",            "var ",
    "import ",           "export ",           "WebSocket",
};

static void scan_js(const char *path, size_t len, struct totals *tot,
                    struct table *apis) {
  char *src = read_file(path, &len);
  if (src == NULL) {
    return;
  }
  tot->js_files++;
  tot->js_bytes += len;
  for (size_t a = 0; a < sizeof(JS_APIS) / sizeof(JS_APIS[0]); a++) {
    const char *needle = JS_APIS[a];
    size_t nlen = strlen(needle);
    for (size_t i = 0; i + nlen <= len; i++) {
      if (memcmp(src + i, needle, nlen) == 0) {
        bump(apis, needle);
      }
    }
  }
  free(src);
}

/* ---- walking ----------------------------------------------------------- */

static int ends_with(const char *s, const char *suffix) {
  size_t sl = strlen(s);
  size_t xl = strlen(suffix);
  return sl >= xl && strcmp(s + sl - xl, suffix) == 0;
}

static void walk(const char *dir, struct totals *tot, struct html_scan *html,
                 struct table *props, struct table *apis) {
  DIR *d = opendir(dir);
  if (d == NULL) {
    return;
  }
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 ||
        strcmp(e->d_name, "node_modules") == 0) {
      continue;
    }
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
    struct stat st;
    if (stat(path, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      walk(path, tot, html, props, apis);
    } else if (S_ISREG(st.st_mode)) {
      if (ends_with(path, ".html") || ends_with(path, ".htm")) {
        scan_html(path, (size_t)st.st_size, tot, html);
      } else if (ends_with(path, ".css")) {
        scan_css(path, (size_t)st.st_size, tot, props);
      } else if (ends_with(path, ".js") || ends_with(path, ".mjs")) {
        scan_js(path, (size_t)st.st_size, tot, apis);
      }
    }
  }
  closedir(d);
}

static void print_table(const char *title, const struct table *t) {
  printf("\n## %s\n\n| name | uses |\n|---|---:|\n", title);
  for (size_t i = 0; i < t->n; i++) {
    printf("| `%s` | %zu |\n", t->items[i].name, t->items[i].uses);
  }
}

int main(int argc, char **argv) {
  const char *root = argc > 1 ? argv[1] : "App";
  struct totals tot = {0, 0, 0, 0, 0, 0};
  static struct table tags, attrs, props, apis;
  memset(&tags, 0, sizeof(tags));
  memset(&attrs, 0, sizeof(attrs));
  memset(&props, 0, sizeof(props));
  memset(&apis, 0, sizeof(apis));
  struct html_scan html = {&tags, &attrs};

  DIR *d = opendir(root);
  if (d == NULL) {
    fprintf(stderr, "td-web-inventory: cannot open %s: %s\n", root,
            strerror(errno));
    return 1;
  }
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_name[0] == '.') {
      continue;
    }
    char dir[4096];
    snprintf(dir, sizeof(dir), "%s/%s", root, e->d_name);
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
      continue;
    }
    char sub[4200];
    snprintf(sub, sizeof(sub), "%s/web", dir);
    walk(sub, &tot, &html, &props, &apis);
    snprintf(sub, sizeof(sub), "%s/public", dir);
    walk(sub, &tot, &html, &props, &apis);
  }
  closedir(d);

  printf("# Web subset inventory (generated)\n\n");
  printf("Generated by `td-web-inventory` from `%s/*/web` and `%s/*/public`.\n"
         "This is the contract for the C engine: every entry below must be\n"
         "implemented (or explicitly unsupported) before a page can leave\n"
         "the TMA runtime.\n",
         root, root);
  printf("\n## Files\n\n| kind | files | bytes |\n|---|---:|---:|\n");
  printf("| HTML | %zu | %zu |\n", tot.html_files, tot.html_bytes);
  printf("| CSS | %zu | %zu |\n", tot.css_files, tot.css_bytes);
  printf("| JS | %zu | %zu |\n", tot.js_files, tot.js_bytes);
  print_table("HTML tags", &tags);
  print_table("HTML attributes", &attrs);
  print_table("CSS properties", &props);
  print_table("JS APIs", &apis);
  return 0;
}