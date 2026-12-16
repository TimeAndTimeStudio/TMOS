/* td-web-css.c — CSS parsing, selector matching and the cascade (phase P2).
 *
 * Scope is exactly what the TM* app pages use: tag/class/id/universal
 * selectors with descendant combinators, comma lists, plain declarations.
 * At-rules and attribute/pseudo selectors are skipped or treated as
 * non-matching so a page never fails to load because of them.
 */
#include "td-web.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* ---- small helpers ----------------------------------------------------- */

typedef struct {
  const char *p;
  size_t n;
} span;

static span trim_span(const char *p, size_t n) {
  while (n > 0 && isspace((unsigned char)p[0])) {
    p++;
    n--;
  }
  while (n > 0 && isspace((unsigned char)p[n - 1])) {
    n--;
  }
  return (span){p, n};
}

static char *dup_span(span s) {
  char *out = malloc(s.n + 1);
  if (out == NULL) {
    return NULL;
  }
  memcpy(out, s.p, s.n);
  out[s.n] = '\0';
  return out;
}

static int is_ident_ch(char c) {
  return isalnum((unsigned char)c) != 0 || c == '-' || c == '_' ||
         c == ':' || c == '\\';
}

static int span_ieq(span a, const char *lit) {
  size_t i = 0;
  for (; i < a.n && lit[i] != '\0'; i++) {
    if (tolower((unsigned char)a.p[i]) != tolower((unsigned char)lit[i])) {
      return 0;
    }
  }
  return i == a.n && lit[i] == '\0';
}

/* ---- declarations ------------------------------------------------------ */

static int parse_one_decl(span item, td_web_decl *out) {
  const char *colon = memchr(item.p, ':', item.n);
  if (colon == NULL) {
    return -1;
  }
  span name = trim_span(item.p, (size_t)(colon - item.p));
  span value = trim_span(colon + 1, item.n - (size_t)(colon - item.p) - 1);
  if (name.n == 0 || value.n == 0) {
    return -1;
  }
  int important = 0;
  if (value.n >= 10) {
    span tail = trim_span(value.p + value.n - 10, 10);
    if (span_ieq(tail, "!important")) {
      important = 1;
      value = trim_span(value.p, value.n - 10);
    }
  }
  char *prop = dup_span(name);
  char *val = dup_span(value);
  if (prop == NULL || val == NULL) {
    free(prop);
    free(val);
    return -1;
  }
  for (char *q = prop; *q != '\0'; q++) {
    *q = (char)tolower((unsigned char)*q);
  }
  out->property = prop;
  out->value = val;
  out->important = important;
  return 0;
}

/* Split `text` on `sep` at top level (not inside quotes/parens/brackets) and
 * hand each piece to cb. */
typedef int (*piece_cb)(span piece, void *user);

static void for_each_piece(const char *p, size_t n, char sep, piece_cb cb,
                           void *user) {
  size_t start = 0;
  int quote = 0;
  int paren = 0;
  for (size_t i = 0; i <= n; i++) {
    char c = i < n ? p[i] : sep;
    if (i < n) {
      if (quote != 0) {
        if (c == quote && (i == 0 || p[i - 1] != '\\')) {
          quote = 0;
        }
        continue;
      }
      if (c == '"' || c == '\'') {
        quote = c;
        continue;
      }
      if (c == '(') {
        paren++;
        continue;
      }
      if (c == ')' && paren > 0) {
        paren--;
        continue;
      }
      if (c != sep || paren > 0) {
        continue;
      }
    }
    if (cb((span){p + start, i - start}, user) != 0) {
      return;
    }
    start = i + 1;
  }
}

struct decl_builder {
  td_web_decl *items;
  size_t count;
  size_t cap;
};

static int decl_push(span piece, void *user) {
  struct decl_builder *b = user;
  td_web_decl d;
  memset(&d, 0, sizeof(d));
  if (parse_one_decl(piece, &d) != 0) {
    return 0;
  }
  if (b->count == b->cap) {
    size_t next = b->cap == 0 ? 8 : b->cap * 2;
    td_web_decl *grown = realloc(b->items, next * sizeof(*grown));
    if (grown == NULL) {
      free(d.property);
      free(d.value);
      return 1;
    }
    b->items = grown;
    b->cap = next;
  }
  b->items[b->count++] = d;
  return 0;
}

static size_t parse_decl_list(const char *p, size_t n, td_web_decl **out) {
  struct decl_builder b;
  memset(&b, 0, sizeof(b));
  for_each_piece(p, n, ';', decl_push, &b);
  *out = b.items;
  return b.count;
}

size_t td_web_css_parse_decls(const char *src, size_t len, td_web_decl **out) {
  *out = NULL;
  if (src == NULL) {
    return 0;
  }
  return parse_decl_list(src, len, out);
}

void td_web_css_decls_free(td_web_decl *decls, size_t count) {
  for (size_t i = 0; i < count; i++) {
    free(decls[i].property);
    free(decls[i].value);
  }
  free(decls);
}

/* ---- stylesheet parser ------------------------------------------------- */

struct sheet_builder {
  td_web_css_rule *rules;
  size_t count;
  size_t cap;
};

static int rule_push(struct sheet_builder *b, span selector,
                     td_web_decl *decls, size_t decl_count) {
  if (b->count == b->cap) {
    size_t next = b->cap == 0 ? 16 : b->cap * 2;
    td_web_css_rule *grown = realloc(b->rules, next * sizeof(*grown));
    if (grown == NULL) {
      return -1;
    }
    b->rules = grown;
    b->cap = next;
  }
  char *sel = dup_span(selector);
  if (sel == NULL) {
    return -1;
  }
  b->rules[b->count].selector = sel;
  b->rules[b->count].decls = decls;
  b->rules[b->count].decl_count = decl_count;
  b->count++;
  return 0;
}

/* Skip a balanced block starting at p[i] == '{'; returns index past '}'. */
static size_t skip_block(const char *p, size_t n, size_t i) {
  int depth = 0;
  int quote = 0;
  for (; i < n; i++) {
    char c = p[i];
    if (quote != 0) {
      if (c == quote && p[i - 1] != '\\') {
        quote = 0;
      }
      continue;
    }
    if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '{') {
      depth++;
    } else if (c == '}') {
      depth--;
      if (depth == 0) {
        return i + 1;
      }
    }
  }
  return n;
}

/* Strip comments in place (returns the new logical length). */
static size_t strip_comments(char *p, size_t n) {
  size_t out = 0;
  for (size_t i = 0; i < n; i++) {
    if (p[i] == '/' && i + 1 < n && p[i + 1] == '*') {
      i += 2;
      while (i + 1 < n && !(p[i] == '*' && p[i + 1] == '/')) {
        i++;
      }
      i++;
      continue;
    }
    p[out++] = p[i];
  }
  return out;
}

td_web_stylesheet *td_web_css_parse(const char *src, size_t len) {
  if (src == NULL) {
    return NULL;
  }
  char *buf = malloc(len + 1);
  if (buf == NULL) {
    return NULL;
  }
  memcpy(buf, src, len);
  buf[len] = '\0';
  size_t n = strip_comments(buf, len);

  td_web_stylesheet *sheet = calloc(1, sizeof(*sheet));
  if (sheet == NULL) {
    free(buf);
    return NULL;
  }
  struct sheet_builder b;
  memset(&b, 0, sizeof(b));

  size_t i = 0;
  while (i < n) {
    while (i < n && isspace((unsigned char)buf[i])) {
      i++;
    }
    if (i >= n) {
      break;
    }
    if (buf[i] == '@') {
      /* Skip @import/@media/@font-face blocks or statements. */
      size_t j = i;
      while (j < n && buf[j] != '{' && buf[j] != ';') {
        j++;
      }
      if (j < n && buf[j] == ';') {
        i = j + 1;
      } else if (j < n) {
        i = skip_block(buf, n, j);
      } else {
        i = n;
      }
      continue;
    }
    size_t sel_start = i;
    while (i < n && buf[i] != '{') {
      i++;
    }
    if (i >= n) {
      break;
    }
    span selector = trim_span(buf + sel_start, i - sel_start);
    size_t body_start = i + 1;
    /* Find the matching '}' (declaration lists have no braces, but be safe). */
    size_t body_end = body_start;
    int quote = 0;
    while (body_end < n && buf[body_end] != '}') {
      char c = buf[body_end];
      if (quote != 0) {
        if (c == quote && buf[body_end - 1] != '\\') {
          quote = 0;
        }
      } else if (c == '"' || c == '\'') {
        quote = c;
      }
      body_end++;
    }
    i = body_end < n ? body_end + 1 : n;

    if (selector.n == 0) {
      continue;
    }
    td_web_decl *decls = NULL;
    size_t decl_count =
        parse_decl_list(buf + body_start, body_end - body_start, &decls);
    if (decl_count == 0) {
      td_web_css_decls_free(decls, decl_count);
      continue;
    }
    /* Split comma lists into individual rules that share one declaration
     * block (freed once per block by td_web_css_free). */
    size_t part_start = 0;
    int part_quote = 0;
    int pushed = 0;
    for (size_t k = 0; k <= selector.n; k++) {
      char c = k < selector.n ? selector.p[k] : ',';
      if (k < selector.n) {
        if (part_quote != 0) {
          if (c == part_quote && selector.p[k - 1] != '\\') {
            part_quote = 0;
          }
          continue;
        }
        if (c == '"' || c == '\'') {
          part_quote = c;
          continue;
        }
        if (c != ',') {
          continue;
        }
      }
      span part = trim_span(selector.p + part_start, k - part_start);
      part_start = k + 1;
      if (part.n == 0) {
        continue;
      }
      if (rule_push(&b, part, decls, decl_count) != 0) {
        td_web_css_decls_free(decls, decl_count);
        free(buf);
        td_web_css_free(sheet);
        return NULL;
      }
      pushed++;
    }
    if (pushed == 0) {
      td_web_css_decls_free(decls, decl_count);
    }
  }

  sheet->rules = b.rules;
  sheet->count = b.count;
  free(buf);
  return sheet;
}

void td_web_css_free(td_web_stylesheet *sheet) {
  if (sheet == NULL) {
    return;
  }
  for (size_t i = 0; i < sheet->count; i++) {
    if (i == 0 || sheet->rules[i].decls != sheet->rules[i - 1].decls) {
      td_web_css_decls_free(sheet->rules[i].decls,
                            sheet->rules[i].decl_count);
    }
    free(sheet->rules[i].selector);
  }
  free(sheet->rules);
  free(sheet);
}

/* ---- selector matching ------------------------------------------------- */

static int class_has(const td_web_node *node, span name) {
  if (node->class_name == NULL) {
    return 0;
  }
  const char *p = node->class_name;
  while (*p != '\0') {
    while (*p == ' ') {
      p++;
    }
    const char *start = p;
    while (*p != '\0' && *p != ' ') {
      p++;
    }
    if ((size_t)(p - start) == name.n && memcmp(start, name.p, name.n) == 0) {
      return 1;
    }
  }
  return 0;
}

/* Match one compound selector ("div.a#b", "*", ".c") against node. */
static int compound_match(span s, const td_web_node *node) {
  size_t i = 0;
  if (s.n == 0) {
    return 0;
  }
  if (s.p[i] == '*') {
    i++;
  } else if (is_ident_ch(s.p[i])) {
    size_t start = i;
    while (i < s.n && is_ident_ch(s.p[i])) {
      i++;
    }
    span tag = {s.p + start, i - start};
    if (node->name == NULL || !span_ieq(tag, node->name)) {
      return 0;
    }
  } else if (s.p[i] != '.' && s.p[i] != '#') {
    return 0; /* unsupported (attribute, pseudo, …) */
  }
  while (i < s.n) {
    char kind = s.p[i];
    if (kind != '.' && kind != '#') {
      return 0; /* unsupported combinator/pseudo inside the compound */
    }
    i++;
    size_t start = i;
    while (i < s.n && is_ident_ch(s.p[i])) {
      i++;
    }
    span name = {s.p + start, i - start};
    if (name.n == 0) {
      return 0;
    }
    if (kind == '.') {
      if (!class_has(node, name)) {
        return 0;
      }
    } else {
      if (node->id == NULL || strlen(node->id) != name.n ||
          memcmp(node->id, name.p, name.n) != 0) {
        return 0;
      }
    }
  }
  return 1;
}

int td_web_selector_match(const char *selector, const td_web_node *node) {
  if (selector == NULL || node == NULL) {
    return 0;
  }
  size_t len = strlen(selector);
  /* Collect compound spans (right to left). */
  span parts[16];
  size_t count = 0;
  size_t end = len;
  while (end > 0) {
    while (end > 0 && isspace((unsigned char)selector[end - 1])) {
      end--;
    }
    size_t start = end;
    while (start > 0 && !isspace((unsigned char)selector[start - 1])) {
      start--;
    }
    if (end > start) {
      if (count == sizeof(parts) / sizeof(parts[0])) {
        return 0;
      }
      parts[count++] = (span){selector + start, end - start};
    }
    end = start;
  }
  if (count == 0) {
    return 0;
  }
  /* parts[0] is the rightmost compound (the subject). */
  const td_web_node *cur = node;
  if (!compound_match(parts[0], cur)) {
    return 0;
  }
  for (size_t k = 1; k < count; k++) {
    const td_web_node *anc = cur->parent;
    int found = 0;
    while (anc != NULL) {
      if (compound_match(parts[k], anc)) {
        found = 1;
        cur = anc;
        break;
      }
      anc = anc->parent;
    }
    if (!found) {
      return 0;
    }
  }
  return 1;
}

static unsigned specificity(const char *selector) {
  unsigned score = 0;
  for (const char *p = selector; *p != '\0'; p++) {
    if (*p == '#') {
      score += 100;
    } else if (*p == '.') {
      score += 10;
    } else if (isalpha((unsigned char)*p) != 0) {
      /* Count the first letter of each identifier as a tag when it starts a
       * compound; enough for the app stylesheets. */
      if (p == selector || isspace((unsigned char)p[-1]) != 0 ||
          p[-1] == '>' || p[-1] == '+' || p[-1] == '~') {
        score += 1;
      }
    }
  }
  return score;
}

struct match {
  size_t rule;
  unsigned spec;
};

static int match_less(const struct match *a, const struct match *b) {
  if (a->spec != b->spec) {
    return a->spec < b->spec;
  }
  return a->rule < b->rule;
}

size_t td_web_css_cascade(const td_web_stylesheet *sheet,
                          const td_web_node *node, td_web_decl *out,
                          size_t cap) {
  if (sheet == NULL || node == NULL) {
    return 0;
  }
  struct match ms[256];
  size_t mcount = 0;
  for (size_t i = 0; i < sheet->count && mcount < 256; i++) {
    if (td_web_selector_match(sheet->rules[i].selector, node)) {
      ms[mcount].rule = i;
      ms[mcount].spec = specificity(sheet->rules[i].selector);
      mcount++;
    }
  }
  /* Stable insertion sort (small n). */
  for (size_t i = 1; i < mcount; i++) {
    struct match key = ms[i];
    size_t j = i;
    while (j > 0 && match_less(&key, &ms[j - 1])) {
      ms[j] = ms[j - 1];
      j--;
    }
    ms[j] = key;
  }
  size_t written = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (size_t i = 0; i < mcount; i++) {
      const td_web_css_rule *r = &sheet->rules[ms[i].rule];
      for (size_t d = 0; d < r->decl_count; d++) {
        if ((pass == 1) != (r->decls[d].important != 0)) {
          continue;
        }
        if (written < cap) {
          out[written] = r->decls[d];
        }
        written++;
      }
    }
  }
  return written;
}

const char *td_web_css_lookup(const td_web_decl *decls, size_t count,
                              const char *property) {
  for (size_t i = count; i-- > 0;) {
    if (strcmp(decls[i].property, property) == 0) {
      return decls[i].value;
    }
  }
  return NULL;
}
