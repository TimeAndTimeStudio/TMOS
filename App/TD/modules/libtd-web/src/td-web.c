/* td-web.c — TMOS web engine: HTML tokenizer, entity decoding and DOM tree.
 *
 * Written for the subset the TM* apps use; no third-party parser.  The token
 * stream feeds both the DOM builder (rendering) and the app inventory probe
 * (tools/td-web-inventory.c) that keeps the supported subset honest.
 */
#include "td-web.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

TD_MODULE_DEFINE(td_web_module_info, "libtd-web", "0.1.0", TD_WEB_ABI_VERSION);

static int is_void_tag(const char *name);

static int is_space_ch(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int is_name_ch(char c) {
  return isalnum((unsigned char)c) != 0 || c == '-' || c == '_' || c == ':' ||
         c == '.';
}

static char lower_ch(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Copy a span into dst as a lowercase NUL terminated string. */
static void copy_lower(char *dst, size_t dst_cap, const char *src, size_t len) {
  size_t n = len < dst_cap - 1 ? len : dst_cap - 1;
  for (size_t i = 0; i < n; i++) {
    dst[i] = lower_ch(src[i]);
  }
  dst[n] = '\0';
}

static int span_eq_ci(const char *src, size_t len, const char *lit) {
  size_t i = 0;
  for (; i < len && lit[i] != '\0'; i++) {
    if (lower_ch(src[i]) != lower_ch(lit[i])) {
      return 0;
    }
  }
  return i == len && lit[i] == '\0';
}

/* ---- entities ---------------------------------------------------------- */

static struct {
  const char *name;
  const char *utf8;
} const ENTITIES[] = {
    {"amp", "&"},     {"lt", "<"},      {"gt", ">"},     {"quot", "\""},
    {"apos", "'"},    {"nbsp", " "},    {"copy", "\xC2\xA9"},
    {"reg", "\xC2\xAE"}, {"mdash", "\xE2\x80\x94"}, {"ndash", "\xE2\x80\x93"},
    {"hellip", "\xE2\x80\xA6"}, {"middot", "\xC2\xB7"}, {"times", "\xC3\x97"},
    {"laquo", "\xC2\xAB"}, {"raquo", "\xC2\xBB"}, {"bull", "\xE2\x80\xA2"},
};

static size_t utf8_put(unsigned long cp, char *out, size_t cap, size_t o) {
  char buf[4];
  size_t n = 0;
  if (cp < 0x80u) {
    buf[n++] = (char)cp;
  } else if (cp < 0x800u) {
    buf[n++] = (char)(0xC0u | (cp >> 6));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  } else if (cp < 0x10000u) {
    buf[n++] = (char)(0xE0u | (cp >> 12));
    buf[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  } else {
    buf[n++] = (char)(0xF0u | (cp >> 18));
    buf[n++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    buf[n++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[n++] = (char)(0x80u | (cp & 0x3Fu));
  }
  size_t written = 0;
  for (size_t i = 0; i < n; i++) {
    if (o + written < cap) {
      out[o + written] = buf[i];
      written++;
    }
  }
  return o + written;
}

static size_t entity_one(const char *src, size_t avail, char *out,
                         size_t cap, size_t o, size_t *consumed) {
  /* src points at '&'. Returns the new output offset. */
  size_t semi = 0;
  for (size_t i = 1; i < avail && i < 12; i++) {
    if (src[i] == ';') {
      semi = i;
      break;
    }
  }
  if (semi == 0) {
    *consumed = 1;
    return utf8_put((unsigned long)'&', out, cap, o);
  }
  const char *body = src + 1;
  size_t body_len = semi - 1;
  if (body_len >= 2 && body[0] == '#') {
    unsigned long cp = 0;
    int ok = 1;
    if (body[1] == 'x' || body[1] == 'X') {
      if (body_len < 3) {
        ok = 0;
      }
      for (size_t i = 2; ok && i < body_len; i++) {
        if (!isxdigit((unsigned char)body[i])) {
          ok = 0;
          break;
        }
        cp = cp * 16u + (unsigned long)(isdigit((unsigned char)body[i])
                                            ? body[i] - '0'
                                            : lower_ch(body[i]) - 'a' + 10);
      }
    } else {
      for (size_t i = 1; ok && i < body_len; i++) {
        if (isdigit((unsigned char)body[i]) == 0) {
          ok = 0;
          break;
        }
        cp = cp * 10u + (unsigned long)(body[i] - '0');
      }
    }
    if (ok && cp <= 0x10FFFFu) {
      *consumed = semi + 1;
      return utf8_put(cp, out, cap, o);
    }
  } else {
    for (size_t e = 0; e < sizeof(ENTITIES) / sizeof(ENTITIES[0]); e++) {
      if (strlen(ENTITIES[e].name) == body_len &&
          memcmp(ENTITIES[e].name, body, body_len) == 0) {
        size_t n = strlen(ENTITIES[e].utf8);
        for (size_t i = 0; i < n; i++) {
          if (o + i < cap) {
            out[o + i] = ENTITIES[e].utf8[i];
          }
        }
        *consumed = semi + 1;
        return o + n;
      }
    }
  }
  /* Unknown entity: keep it literally. */
  *consumed = 1;
  return utf8_put((unsigned long)'&', out, cap, o);
}

size_t td_web_entity_decode(const char *src, size_t len, char *out,
                            size_t out_cap) {
  size_t o = 0;
  size_t i = 0;
  if (out_cap == 0) {
    return 0;
  }
  while (i < len) {
    if (src[i] == '&') {
      size_t consumed = 0;
      o = entity_one(src + i, len - i, out, out_cap - 1, o, &consumed);
      i += consumed;
    } else {
      if (o < out_cap - 1) {
        out[o++] = src[i];
      }
      i++;
    }
  }
  out[o < out_cap ? o : out_cap - 1] = '\0';
  return o;
}

/* ---- tokenizer --------------------------------------------------------- */

static void skip_space(const char *src, size_t len, size_t *i) {
  while (*i < len && is_space_ch(src[*i])) {
    (*i)++;
  }
}

/* Consume <tag ...> starting at src[i] == '<' and not a closing tag.
 * Returns the index just past '>'. */
static size_t scan_open_tag(const char *src, size_t len, size_t i,
                            td_web_token *tok) {
  i++; /* '<' */
  size_t start = i;
  while (i < len && is_name_ch(src[i])) {
    i++;
  }
  copy_lower(tok->name, sizeof(tok->name), src + start, i - start);
  tok->self_closing = 0;
  tok->attr_count = 0;
  for (;;) {
    skip_space(src, len, &i);
    if (i >= len) {
      break;
    }
    if (src[i] == '>') {
      i++;
      break;
    }
    if (src[i] == '/' && i + 1 < len && src[i + 1] == '>') {
      tok->self_closing = 1;
      i += 2;
      break;
    }
    size_t an = i;
    while (i < len && !is_space_ch(src[i]) && src[i] != '=' && src[i] != '>' &&
           src[i] != '/') {
      i++;
    }
    size_t alen = i - an;
    if (alen == 0) {
      i++; /* malformed input: make progress */
      continue;
    }
    skip_space(src, len, &i);
    const char *val = "";
    size_t vlen = 0;
    if (i < len && src[i] == '=') {
      i++;
      skip_space(src, len, &i);
      if (i < len && (src[i] == '"' || src[i] == '\'')) {
        char quote = src[i++];
        size_t vs = i;
        while (i < len && src[i] != quote) {
          i++;
        }
        val = src + vs;
        vlen = i - vs;
        if (i < len) {
          i++;
        }
      } else {
        size_t vs = i;
        while (i < len && !is_space_ch(src[i]) && src[i] != '>') {
          i++;
        }
        val = src + vs;
        vlen = i - vs;
      }
    }
    if (tok->attr_count < TD_WEB_MAX_ATTRS) {
      td_web_attr *a = &tok->attrs[tok->attr_count];
      copy_lower(a->name, sizeof(a->name), src + an, alen);
      a->value = val;
      a->value_len = vlen;
      tok->attr_count++;
    }
  }
  return i;
}

static int is_void_tag(const char *name) {
  static const char *const VOID_TAGS[] = {
      "area", "base", "br",   "col",  "embed", "hr", "img", "input",
      "link", "meta", "param", "source", "track", "wbr",
  };
  for (size_t i = 0; i < sizeof(VOID_TAGS) / sizeof(VOID_TAGS[0]); i++) {
    if (strcmp(VOID_TAGS[i], name) == 0) {
      return 1;
    }
  }
  return 0;
}

static int is_raw_tag(const char *name) {
  return strcmp(name, "script") == 0 || strcmp(name, "style") == 0;
}

/* Find "</name" (case-insensitive) at or after i. Returns len when absent. */
static size_t find_raw_close(const char *src, size_t len, size_t i,
                             const char *name) {
  size_t nlen = strlen(name);
  for (; i + 2 + nlen <= len; i++) {
    if (src[i] != '<' || src[i + 1] != '/') {
      continue;
    }
    if (span_eq_ci(src + i + 2, nlen, name)) {
      return i;
    }
  }
  return len;
}

size_t td_web_html_tokens(const char *src, size_t len, td_web_token_cb cb,
                          void *user) {
  static td_web_token tok;
  size_t delivered = 0;
  size_t i = 0;
  while (i < len) {
    memset(&tok, 0, sizeof(tok));
    if (src[i] != '<') {
      size_t start = i;
      while (i < len && src[i] != '<') {
        i++;
      }
      tok.type = TD_WEB_TOKEN_TEXT;
      tok.text = src + start;
      tok.text_len = i - start;
      delivered++;
      if (cb(&tok, user) != 0) {
        return (size_t)-1;
      }
      continue;
    }
    if (i + 3 < len && src[i + 1] == '!' && src[i + 2] == '-' &&
        src[i + 3] == '-') {
      size_t start = i + 4;
      size_t end = start;
      while (end + 2 < len &&
             !(src[end] == '-' && src[end + 1] == '-' && src[end + 2] == '>')) {
        end++;
      }
      tok.type = TD_WEB_TOKEN_COMMENT;
      tok.text = src + start;
      tok.text_len = end > start ? end - start : 0;
      i = end + 2 < len ? end + 3 : len;
      delivered++;
      if (cb(&tok, user) != 0) {
        return (size_t)-1;
      }
      continue;
    }
    if (i + 2 < len && src[i + 1] == '/') {
      size_t start = i + 2;
      size_t j = start;
      while (j < len && is_name_ch(src[j])) {
        j++;
      }
      copy_lower(tok.name, sizeof(tok.name), src + start, j - start);
      tok.type = TD_WEB_TOKEN_END;
      while (j < len && src[j] != '>') {
        j++;
      }
      i = j < len ? j + 1 : len;
      delivered++;
      if (cb(&tok, user) != 0) {
        return (size_t)-1;
      }
      continue;
    }
    if (i + 1 < len && src[i + 1] == '!') {
      size_t start = i + 2;
      size_t j = start;
      while (j < len && src[j] != '>') {
        j++;
      }
      tok.type = TD_WEB_TOKEN_DOCTYPE;
      tok.text = src + start;
      tok.text_len = j - start;
      i = j < len ? j + 1 : len;
      delivered++;
      if (cb(&tok, user) != 0) {
        return (size_t)-1;
      }
      continue;
    }
    if (i + 1 < len && is_name_ch(src[i + 1])) {
      tok.type = TD_WEB_TOKEN_START;
      i = scan_open_tag(src, len, i, &tok);
      int raw = is_raw_tag(tok.name) && !tok.self_closing;
      char raw_name[32];
      memcpy(raw_name, tok.name, sizeof(raw_name));
      delivered++;
      if (cb(&tok, user) != 0) {
        return (size_t)-1;
      }
      if (raw) {
        size_t end = find_raw_close(src, len, i, raw_name);
        if (end > i) {
          memset(&tok, 0, sizeof(tok));
          tok.type = TD_WEB_TOKEN_TEXT;
          tok.text = src + i;
          tok.text_len = end - i;
          delivered++;
          if (cb(&tok, user) != 0) {
            return (size_t)-1;
          }
        }
        i = end;
      }
      continue;
    }
    /* A lone '<' is text. */
    tok.type = TD_WEB_TOKEN_TEXT;
    tok.text = src + i;
    tok.text_len = 1;
    i++;
    delivered++;
    if (cb(&tok, user) != 0) {
      return (size_t)-1;
    }
  }
  return delivered;
}

/* ---- DOM --------------------------------------------------------------- */

#define TD_WEB_MAX_DEPTH 128

struct dom_builder {
  td_web_node *root;
  td_web_node *stack[TD_WEB_MAX_DEPTH];
  size_t depth;
};

static td_web_node *node_new(const char *name) {
  td_web_node *n = calloc(1, sizeof(*n));
  if (n == NULL) {
    return NULL;
  }
  if (name != NULL) {
    n->name = strdup(name);
    if (n->name == NULL) {
      free(n);
      return NULL;
    }
  }
  return n;
}

static char *decode_dup(const char *src, size_t len) {
  char *buf = malloc(len + 1);
  if (buf == NULL) {
    return NULL;
  }
  td_web_entity_decode(src, len, buf, len + 1);
  return buf;
}

static void append_child(td_web_node *parent, td_web_node *child) {
  child->parent = parent;
  if (parent->last_child != NULL) {
    parent->last_child->next_sibling = child;
  } else {
    parent->first_child = child;
  }
  parent->last_child = child;
}

static const char *attr_value(const td_web_token *tok, const char *name,
                              size_t *vlen) {
  for (size_t i = 0; i < tok->attr_count; i++) {
    if (strcmp(tok->attrs[i].name, name) == 0) {
      *vlen = tok->attrs[i].value_len;
      return tok->attrs[i].value;
    }
  }
  return NULL;
}

static int on_token(const td_web_token *tok, void *user) {
  struct dom_builder *b = user;
  td_web_node *cur = b->depth > 0 ? b->stack[b->depth - 1] : b->root;
  if (tok->type == TD_WEB_TOKEN_START) {
    td_web_node *n = node_new(tok->name);
    if (n == NULL) {
      return 1;
    }
    size_t vlen = 0;
    if (tok->attr_count > 0) {
      n->attr_names = calloc(tok->attr_count, sizeof(*n->attr_names));
      n->attr_values = calloc(tok->attr_count, sizeof(*n->attr_values));
      if (n->attr_names != NULL && n->attr_values != NULL) {
        for (size_t ai = 0; ai < tok->attr_count; ai++) {
          n->attr_names[ai] = strdup(tok->attrs[ai].name);
          n->attr_values[ai] =
              decode_dup(tok->attrs[ai].value, tok->attrs[ai].value_len);
          if (n->attr_names[ai] != NULL && n->attr_values[ai] != NULL) {
            n->attr_count++;
          }
        }
      }
    }
    const char *id = attr_value(tok, "id", &vlen);
    if (id != NULL && vlen > 0) {
      n->id = decode_dup(id, vlen);
    }
    const char *cls = attr_value(tok, "class", &vlen);
    if (cls != NULL && vlen > 0) {
      n->class_name = decode_dup(cls, vlen);
    }
    append_child(cur, n);
    if (!tok->self_closing && !is_void_tag(tok->name) &&
        b->depth < TD_WEB_MAX_DEPTH) {
      b->stack[b->depth++] = n;
    }
    return 0;
  }
  if (tok->type == TD_WEB_TOKEN_END) {
    for (size_t d = b->depth; d > 0; d--) {
      td_web_node *n = b->stack[d - 1];
      if (n->name != NULL && strcmp(n->name, tok->name) == 0) {
        b->depth = d - 1;
        break;
      }
    }
    return 0;
  }
  if (tok->type == TD_WEB_TOKEN_TEXT && tok->text_len > 0) {
    char *text = decode_dup(tok->text, tok->text_len);
    if (text == NULL) {
      return 1;
    }
    td_web_node *n = node_new(NULL);
    if (n == NULL) {
      free(text);
      return 1;
    }
    n->text = text;
    append_child(cur, n);
    return 0;
  }
  return 0;
}

td_web_node *td_web_dom_parse(const char *src, size_t len) {
  struct dom_builder b;
  memset(&b, 0, sizeof(b));
  b.root = node_new(NULL);
  if (b.root == NULL) {
    return NULL;
  }
  if (td_web_html_tokens(src, len, on_token, &b) == (size_t)-1) {
    td_web_dom_free(b.root);
    return NULL;
  }
  return b.root;
}

const char *td_web_node_attr(const td_web_node *node, const char *name) {
  if (node == NULL || name == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < node->attr_count; i++) {
    if (node->attr_names[i] != NULL && strcmp(node->attr_names[i], name) == 0) {
      return node->attr_values[i];
    }
  }
  return NULL;
}

void td_web_dom_free(td_web_node *node) {
  while (node != NULL) {
    td_web_node *next = node->next_sibling;
    td_web_node *child = node->first_child;
    if (child != NULL) {
      td_web_dom_free(child);
    }
    free(node->name);
    free(node->text);
    free(node->id);
    free(node->class_name);
    for (size_t i = 0; i < node->attr_count; i++) {
      free(node->attr_names[i]);
      free(node->attr_values[i]);
    }
    free(node->attr_names);
    free(node->attr_values);
    free(node);
    node = next;
  }
}

td_web_node *td_web_dom_by_id(const td_web_node *root, const char *id) {
  for (const td_web_node *n = root; n != NULL; n = n->next_sibling) {
    if (n->id != NULL && strcmp(n->id, id) == 0) {
      return (td_web_node *)n;
    }
    td_web_node *hit = td_web_dom_by_id(n->first_child, id);
    if (hit != NULL) {
      return hit;
    }
  }
  return NULL;
}

static int class_list_has(const char *list, const char *cls) {
  size_t want = strlen(cls);
  const char *p = list;
  while (*p != '\0') {
    while (*p == ' ') {
      p++;
    }
    const char *start = p;
    while (*p != '\0' && *p != ' ') {
      p++;
    }
    if ((size_t)(p - start) == want && memcmp(start, cls, want) == 0) {
      return 1;
    }
  }
  return 0;
}

td_web_node *td_web_dom_by_class(const td_web_node *root, const char *cls) {
  for (const td_web_node *n = root; n != NULL; n = n->next_sibling) {
    if (n->class_name != NULL && class_list_has(n->class_name, cls)) {
      return (td_web_node *)n;
    }
    td_web_node *hit = td_web_dom_by_class(n->first_child, cls);
    if (hit != NULL) {
      return hit;
    }
  }
  return NULL;
}

size_t td_web_dom_count(const td_web_node *root, const char *tag) {
  size_t total = 0;
  for (const td_web_node *n = root; n != NULL; n = n->next_sibling) {
    if (n->name != NULL && strcmp(n->name, tag) == 0) {
      total++;
    }
    total += td_web_dom_count(n->first_child, tag);
  }
  return total;
}

static size_t text_append(const td_web_node *node, char *out, size_t cap,
                          size_t o) {
  for (const td_web_node *n = node; n != NULL; n = n->next_sibling) {
    if (n->text != NULL) {
      size_t tlen = strlen(n->text);
      for (size_t i = 0; i < tlen && o < cap - 1; i++) {
        out[o++] = n->text[i];
      }
    }
    if (n->first_child != NULL) {
      o = text_append(n->first_child, out, cap, o);
    }
  }
  return o;
}

size_t td_web_dom_text(const td_web_node *node, char *out, size_t cap) {
  if (cap == 0) {
    return 0;
  }
  if (node->text != NULL) {
    /* A text node passed directly: return its own content. */
    size_t n = strlen(node->text);
    size_t copy = n < cap - 1 ? n : cap - 1;
    memcpy(out, node->text, copy);
    out[copy] = '\0';
    return copy;
  }
  size_t n = text_append(node->first_child, out, cap, 0);
  out[n] = '\0';
  return n;
}

int td_web_selftest(void) { return 0; }