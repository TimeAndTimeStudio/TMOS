/* td-web-load.c — P1 document loader: HTML + <link>/<style> + <script>.
 *
 * Only the page's own directory is read; no network, no path escapes.  The
 * collected CSS is parsed into one stylesheet so the cascade keeps source
 * order across files.
 */
#include "td-web.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILE (8u * 1024u * 1024u)
#define MAX_SCRIPTS 64

struct text_buf {
  char *data;
  size_t len;
  size_t cap;
};

static int buf_append(struct text_buf *b, const char *s, size_t n) {
  if (b->len + n + 1 > b->cap) {
    size_t next = b->cap == 0 ? 4096 : b->cap;
    while (next < b->len + n + 1) {
      next *= 2;
    }
    char *grown = realloc(b->data, next);
    if (grown == NULL) {
      return -1;
    }
    b->data = grown;
    b->cap = next;
  }
  memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
  return 0;
}

static char *read_text(const char *path, size_t *len_out) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return NULL;
  }
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return NULL;
  }
  long size = ftell(f);
  if (size < 0 || (unsigned long)size > MAX_FILE) {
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
  *len_out = got;
  return buf;
}

/* Join a document directory and a relative reference.  Returns 0 when the
 * reference is unusable (absolute, scheme, or escaping the directory). */
static int resolve_rel(const char *dir, const char *href, char *out,
                       size_t cap) {
  if (dir == NULL || href == NULL) {
    return 0;
  }
  /* Root-absolute references (href="/css/style.css") are relative to the
   * directory the page is served from. */
  while (href[0] == '/') {
    href++;
  }
  if (href[0] == '\0') {
    return 0;
  }
  if (strstr(href, "://") != NULL || strncmp(href, "data:", 5) == 0 ||
      strncmp(href, "//", 2) == 0) {
    return 0;
  }
  if (strstr(href, "..") != NULL) {
    return 0;
  }
  char name[1024];
  size_t n = 0;
  for (; href[n] != '\0' && href[n] != '?' && href[n] != '#' && n + 1 < sizeof(name);
       n++) {
    name[n] = href[n];
  }
  name[n] = '\0';
  if (name[0] == '\0') {
    return 0;
  }
  int written = snprintf(out, cap, "%s/%s", dir, name);
  return written > 0 && (size_t)written < cap;
}

static void dir_of(const char *path, char *out, size_t cap) {
  const char *slash = strrchr(path, '/');
  if (slash == NULL) {
    snprintf(out, cap, ".");
    return;
  }
  size_t n = (size_t)(slash - path);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(out, path, n);
  out[n] = '\0';
}

static int has_token(const char *list, const char *want) {
  if (list == NULL) {
    return 0;
  }
  size_t want_len = strlen(want);
  const char *p = list;
  while (*p != '\0') {
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    const char *start = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') {
      p++;
    }
    if ((size_t)(p - start) == want_len &&
        strncasecmp(start, want, want_len) == 0) {
      return 1;
    }
  }
  return 0;
}

struct loader {
  const char *dir;
  struct text_buf css;
  td_web_document *doc;
  char err[128];
  int failed;
};

static void collect(struct loader *l, const td_web_node *node) {
  for (const td_web_node *n = node; n != NULL; n = n->next_sibling) {
    if (n->name != NULL) {
      if (strcmp(n->name, "link") == 0 && n->attr_count > 0 &&
          has_token(td_web_node_attr(n, "rel"), "stylesheet")) {
        const char *href = td_web_node_attr(n, "href");
        char path[2048];
        if (resolve_rel(l->dir, href, path, sizeof(path))) {
          size_t len = 0;
          char *text = read_text(path, &len);
          if (text != NULL) {
            if (buf_append(&l->css, text, len) != 0 ||
                buf_append(&l->css, "\n", 1) != 0) {
              l->failed = 1;
            }
            free(text);
          }
        }
      } else if (strcmp(n->name, "script") == 0) {
        const char *src = td_web_node_attr(n, "src");
        char *text = NULL;
        size_t len = 0;
        char script_dir[2048];
        snprintf(script_dir, sizeof(script_dir), "%s", l->dir);
        if (src != NULL) {
          char path[2048];
          if (resolve_rel(l->dir, src, path, sizeof(path))) {
            text = read_text(path, &len);
            dir_of(path, script_dir, sizeof(script_dir));
          }
        }
        if (text == NULL && n->first_child != NULL && n->first_child->text) {
          len = strlen(n->first_child->text);
          text = malloc(len + 1);
          if (text != NULL) {
            memcpy(text, n->first_child->text, len + 1);
          }
        }
            if (text != NULL && strstr(text, "from") != NULL) {
          /* ESM imports are flattened: pull the referenced sibling file in
           * before the importer so its functions exist at load time. */
          for (const char *q = text; (q = strstr(q, "from")) != NULL; q += 4) {
            const char *quote = NULL;
            for (const char *r = q + 4; *r != '\0' && r < q + 64; r++) {
              if (*r == '\'' || *r == '"') {
                quote = r;
                break;
              }
              if (*r != ' ' && *r != '\t') {
                break;
              }
            }
            if (quote == NULL) {
              continue;
            }
            char spec[256];
            size_t n = 0;
            for (const char *r = quote + 1;
                 *r != '\0' && *r != *quote && n + 1 < sizeof(spec); r++) {
              spec[n++] = *r;
            }
            spec[n] = '\0';
            char dep[2048];
            if (spec[0] == '.' &&
                resolve_rel(script_dir, spec, dep, sizeof(dep))) {
              size_t dlen = 0;
              char *dtext = read_text(dep, &dlen);
              if (dtext != NULL && l->doc->script_count < MAX_SCRIPTS) {
                char **grown = realloc(
                    l->doc->scripts,
                    (l->doc->script_count + 1) * sizeof(*grown));
                if (grown != NULL) {
                  l->doc->scripts = grown;
                  l->doc->scripts[l->doc->script_count++] = dtext;
                  dtext = NULL;
                }
              }
              free(dtext);
            }
          }
        }
    if (text != NULL && l->doc->script_count < MAX_SCRIPTS) {
          char **grown = realloc(l->doc->scripts,
                                 (l->doc->script_count + 1) * sizeof(*grown));
          if (grown == NULL) {
            l->failed = 1;
            free(text);
          } else {
            l->doc->scripts = grown;
            l->doc->scripts[l->doc->script_count++] = text;
          }
        } else {
          free(text);
        }
      }
    }
    if (n->name != NULL && strcmp(n->name, "style") == 0 &&
        n->first_child != NULL && n->first_child->text != NULL) {
      const char *css = n->first_child->text;
      if (buf_append(&l->css, css, strlen(css)) != 0 ||
          buf_append(&l->css, "\n", 1) != 0) {
        l->failed = 1;
      }
    }
    collect(l, n->first_child);
  }
}

td_web_document *td_web_load(const char *html_path, char *err, size_t err_cap) {
  size_t len = 0;
  char *html = read_text(html_path, &len);
  if (html == NULL) {
    if (err != NULL) {
      snprintf(err, err_cap, "cannot read %s: %s", html_path,
               strerror(errno));
    }
    return NULL;
  }
  td_web_document *doc = calloc(1, sizeof(*doc));
  if (doc == NULL) {
    free(html);
    return NULL;
  }
  doc->root = td_web_dom_parse(html, len);
  free(html);
  if (doc->root == NULL) {
    if (err != NULL) {
      snprintf(err, err_cap, "cannot parse %s", html_path);
    }
    td_web_document_free(doc);
    return NULL;
  }
  char dir[2048];
  dir_of(html_path, dir, sizeof(dir));
  struct loader l;
  memset(&l, 0, sizeof(l));
  l.dir = dir;
  l.doc = doc;
  collect(&l, doc->root);
  if (l.failed) {
    if (err != NULL) {
      snprintf(err, err_cap, "out of memory while loading %s", html_path);
    }
    free(l.css.data);
    td_web_document_free(doc);
    return NULL;
  }
  if (l.css.data != NULL) {
    doc->sheet = td_web_css_parse(l.css.data, l.css.len);
    free(l.css.data);
    if (doc->sheet == NULL) {
      td_web_document_free(doc);
      return NULL;
    }
  }
  return doc;
}

void td_web_document_free(td_web_document *doc) {
  if (doc == NULL) {
    return;
  }
  td_web_dom_free(doc->root);
  td_web_css_free(doc->sheet);
  for (size_t i = 0; i < doc->script_count; i++) {
    free(doc->scripts[i]);
  }
  free(doc->scripts);
  free(doc);
}