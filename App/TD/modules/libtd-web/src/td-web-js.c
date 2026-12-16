/* td-web-js.c — JavaScript subset lexer + recursive-descent parser (P3).
 *
 * Deliberately small: the grammar mirrors the constructs the app pages use.
 * The tree-walking interpreter (td-web-js-eval.c) consumes this AST.
 */
#include "td-web-js.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- lexer ------------------------------------------------------------- */

typedef enum {
  TK_EOF = 0,
  TK_IDENT,
  TK_NUMBER,
  TK_STRING,
  TK_TEMPLATE,
  TK_PUNCT
} tk_type;

typedef struct {
  tk_type type;
  const char *start;
  size_t len;
  char *str; /* decoded string for TK_STRING */
  double num;
} token;

typedef struct {
  const char *src;
  size_t len;
  size_t pos;
  int line;
  int failed;
  char err[160];
} lexer;

static int is_ident_start(char c) {
  return isalpha((unsigned char)c) != 0 || c == '_' || c == '$' || c == '#';
}

static int is_ident_ch(char c) {
  return isalnum((unsigned char)c) != 0 || c == '_' || c == '$' || c == '#';
}

static void lex_error(lexer *lx, const char *msg) {
  if (!lx->failed) {
    snprintf(lx->err, sizeof(lx->err), "line %d: %s", lx->line, msg);
    lx->failed = 1;
  }
}

static char *decode_string(const char *s, size_t n) {
  char *out = malloc(n + 1);
  if (out == NULL) {
    return NULL;
  }
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (c == '\\' && i + 1 < n) {
      char e = s[++i];
      switch (e) {
        case 'n': out[o++] = '\n'; break;
        case 't': out[o++] = '\t'; break;
        case 'r': out[o++] = '\r'; break;
        case 'b': out[o++] = '\b'; break;
        case 'f': out[o++] = '\f'; break;
        case '0': out[o++] = '\0'; break;
        case 'x': {
          if (i + 2 < n) {
            int h1 = isxdigit((unsigned char)s[i + 1]) ? s[i + 1] : 0;
            int h2 = isxdigit((unsigned char)s[i + 2]) ? s[i + 2] : 0;
            out[o++] = (char)((h1 ? strtol((char[]){s[i + 1], 0}, NULL, 16) : 0)
                                  << 4 |
                              (h2 ? strtol((char[]){s[i + 2], 0}, NULL, 16) : 0));
            i += 2;
          }
          break;
        }
        case 'u': {
          /* Keep the code point as UTF-8 when it is valid. */
          if (i + 4 < n) {
            char hex[5] = {s[i + 1], s[i + 2], s[i + 3], s[i + 4], 0};
            unsigned long cp = strtoul(hex, NULL, 16);
            i += 4;
            if (cp < 0x80) {
              out[o++] = (char)cp;
            } else if (cp < 0x800) {
              out[o++] = (char)(0xC0 | (cp >> 6));
              out[o++] = (char)(0x80 | (cp & 0x3F));
            } else {
              out[o++] = (char)(0xE0 | (cp >> 12));
              out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
              out[o++] = (char)(0x80 | (cp & 0x3F));
            }
          }
          break;
        }
        default: out[o++] = e; break;
      }
    } else {
      out[o++] = c;
    }
  }
  out[o] = '\0';
  return out;
}

static void lex_next(lexer *lx, token *t) {
  memset(t, 0, sizeof(*t));
  while (lx->pos < lx->len) {
    char c = lx->src[lx->pos];
    if (c == '\n') {
      lx->line++;
      lx->pos++;
      continue;
    }
    if (isspace((unsigned char)c) != 0) {
      lx->pos++;
      continue;
    }
    if (c == '/' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == '/') {
      while (lx->pos < lx->len && lx->src[lx->pos] != '\n') {
        lx->pos++;
      }
      continue;
    }
    if (c == '/' && lx->pos + 1 < lx->len && lx->src[lx->pos + 1] == '*') {
      lx->pos += 2;
      while (lx->pos + 1 < lx->len &&
             !(lx->src[lx->pos] == '*' && lx->src[lx->pos + 1] == '/')) {
        if (lx->src[lx->pos] == '\n') {
          lx->line++;
        }
        lx->pos++;
      }
      lx->pos += 2;
      continue;
    }
    break;
  }
  if (lx->pos >= lx->len) {
    t->type = TK_EOF;
    return;
  }
  char c = lx->src[lx->pos];
  if (is_ident_start(c)) {
    size_t start = lx->pos;
    while (lx->pos < lx->len && is_ident_ch(lx->src[lx->pos])) {
      lx->pos++;
    }
    t->type = TK_IDENT;
    t->start = lx->src + start;
    t->len = lx->pos - start;
    return;
  }
  if (c == '0' && lx->pos + 1 < lx->len &&
      (lx->src[lx->pos + 1] == 'o' || lx->src[lx->pos + 1] == 'O' ||
       lx->src[lx->pos + 1] == 'b' || lx->src[lx->pos + 1] == 'B')) {
    int base = (lx->src[lx->pos + 1] == 'o' || lx->src[lx->pos + 1] == 'O')
                   ? 8
                   : 2;
    size_t start = lx->pos;
    lx->pos += 2;
    unsigned long v = 0;
    while (lx->pos < lx->len) {
      char d = lx->src[lx->pos];
      int dv = d >= '0' && d <= '9' ? d - '0'
               : d >= 'a' && d <= 'f' ? d - 'a' + 10
               : d >= 'A' && d <= 'F' ? d - 'A' + 10 : -1;
      if (dv < 0 || dv >= base) {
        break;
      }
      v = v * (unsigned long)base + (unsigned long)dv;
      lx->pos++;
    }
    t->type = TK_NUMBER;
    t->start = lx->src + start;
    t->len = lx->pos - start;
    t->num = (double)v;
    return;
  }
  if (isdigit((unsigned char)c) != 0 ||
      (c == '.' && lx->pos + 1 < lx->len &&
       isdigit((unsigned char)lx->src[lx->pos + 1]) != 0)) {
    size_t start = lx->pos;
    char *end = NULL;
    double v = strtod(lx->src + start, &end);
    if (end == lx->src + start) {
      lex_error(lx, "bad number");
      return;
    }
    lx->pos = (size_t)(end - lx->src);
    t->type = TK_NUMBER;
    t->start = lx->src + start;
    t->len = lx->pos - start;
    t->num = v;
    return;
  }
  if (c == '`') {
    size_t start = ++lx->pos;
    while (lx->pos < lx->len && lx->src[lx->pos] != '`') {
      if (lx->src[lx->pos] == '\\' && lx->pos + 1 < lx->len) {
        lx->pos += 2;
        continue;
      }
      if (lx->src[lx->pos] == '$' && lx->pos + 1 < lx->len &&
          lx->src[lx->pos + 1] == '{') {
        /* Skip the interpolation so nested templates inside it do not end
         * the outer literal. */
        lx->pos += 2;
        int depth_p = 1;
        int quote = 0;
        while (lx->pos < lx->len && depth_p > 0) {
          char d = lx->src[lx->pos];
          if (quote != 0) {
            if (d == '\\') {
              lx->pos += 2;
              continue;
            }
            if (d == quote) {
              quote = 0;
            }
            lx->pos++;
            continue;
          }
          if (d == '"' || d == '\'' || d == '`') {
            quote = d;
          } else if (d == '{') {
            depth_p++;
          } else if (d == '}') {
            depth_p--;
          }
          lx->pos++;
        }
        continue;
      }
      lx->pos++;
    }
    if (lx->pos >= lx->len) {
      lex_error(lx, "unterminated template");
      return;
    }
    t->type = TK_TEMPLATE;
    t->start = lx->src + start;
    t->len = lx->pos - start;
    lx->pos++;
    return;
  }
  if (c == '"' || c == '\'') {
    char quote = c;
    size_t start = ++lx->pos;
    while (lx->pos < lx->len && lx->src[lx->pos] != quote) {
      if (lx->src[lx->pos] == '\\' && lx->pos + 1 < lx->len) {
        lx->pos++;
      }
      lx->pos++;
    }
    if (lx->pos >= lx->len) {
      lex_error(lx, "unterminated string");
      return;
    }
    t->type = TK_STRING;
    t->str = decode_string(lx->src + start, lx->pos - start);
    lx->pos++;
    return;
  }
  static const char *const PUNCTS[] = {
      "...", "?.", "??", ">>>=", "<<=", ">>=", "|=", "&=", "^=", ">>>", "<<", ">>", "===", "!==", "==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=",
      "/=",  "%=",  "=>", "++", "--",  "+",  "-",  "*",  "/",  "%",  "=",
      "<",   ">",   "!",  "(",  ")",   "{",  "}",  "[",  "]",  ";",  ",",
      ".",   ":",   "?",  "&",  "|",   "~",  "^",
  };
  for (size_t i = 0; i < sizeof(PUNCTS) / sizeof(PUNCTS[0]); i++) {
    size_t n = strlen(PUNCTS[i]);
    if (lx->pos + n <= lx->len &&
        memcmp(lx->src + lx->pos, PUNCTS[i], n) == 0) {
      t->type = TK_PUNCT;
      t->start = lx->src + lx->pos;
      t->len = n;
      lx->pos += n;
      return;
    }
  }
  {
    char msg[96];
    size_t off = lx->pos > 40 ? lx->pos - 40 : 0;
    snprintf(msg, sizeof(msg), "unexpected character 0x%02X at line %d near: ...%.40s",
             (unsigned char)c, lx->line, lx->src + off);
    lex_error(lx, msg);
  }
}

/* ---- AST helpers ------------------------------------------------------- */

static td_js_node *node_new(td_js_type type) {
  td_js_node *n = calloc(1, sizeof(*n));
  if (n != NULL) {
    n->type = type;
  }
  return n;
}

/* Children only: template literals keep their chunk array separate. */
static void node_push_expr(td_js_node *n, td_js_node *kid) {
  size_t idx = n->nkids;
  td_js_node **grown = realloc(n->kids, (idx + 1) * sizeof(*grown));
  if (grown == NULL) {
    td_web_js_free(kid);
    return;
  }
  n->kids = grown;
  n->kids[idx] = kid;
  n->nkids++;
}

static void node_push(td_js_node *n, td_js_node *kid, char *key) {
  size_t idx = n->nkids;
  td_js_node **grown = realloc(n->kids, (idx + 1) * sizeof(*grown));
  if (grown == NULL) {
    td_web_js_free(kid);
    free(key);
    return;
  }
  n->kids = grown;
  n->kids[idx] = kid;
  /* Keep the key array aligned with the children: a spread child (key == NULL)
   * may come before keyed properties, and free/eval index by child position. */
  if (key != NULL || n->keys != NULL) {
    char **k = realloc(n->keys, (idx + 1) * sizeof(*k));
    if (k != NULL) {
      if (n->keys == NULL && idx > 0) {
        memset(k, 0, idx * sizeof(*k));
      }
      n->keys = k;
      n->keys[idx] = key;
      n->key_count = idx + 1;
    } else {
      free(key);
    }
  }
  n->nkids++;
}

void td_web_js_free(td_js_node *node) {
  if (node == NULL) {
    return;
  }
  for (size_t i = 0; i < node->nkids; i++) {
    td_web_js_free(node->kids[i]);
  }
  if (node->keys != NULL) {
    for (size_t i = 0; i < node->key_count; i++) {
      free(node->keys[i]);
    }
    free(node->keys);
  }
  free(node->kids);
  free(node->name);
  free(node->str);
  free(node);
}

/* ---- parser ------------------------------------------------------------ */

typedef struct {
  lexer lx;
  token cur;
  int failed;
  char err[256];
} parser;

static int peek_is(parser *p, const char *punct) {
  size_t n = strlen(punct);
  return p->cur.type == TK_PUNCT && p->cur.len == n &&
         memcmp(p->cur.start, punct, n) == 0;
}

static int peek_ident(parser *p, const char *word) {
  size_t n = strlen(word);
  return p->cur.type == TK_IDENT && p->cur.len == n &&
         memcmp(p->cur.start, word, n) == 0;
}

static void advance(parser *p) { lex_next(&p->lx, &p->cur); }

static void parse_error(parser *p, const char *msg) {
  if (!p->failed) {
    snprintf(p->err, sizeof(p->err), "%s", msg);
    p->failed = 1;
  }
}

static int accept(parser *p, const char *punct) {
  if (peek_is(p, punct)) {
    advance(p);
    return 1;
  }
  return 0;
}

static int expect(parser *p, const char *punct) {
  if (accept(p, punct)) {
    return 1;
  }
  char msg[160];
  if (p->cur.type == TK_EOF) {
    snprintf(msg, sizeof(msg), "expected '%s' before end of input", punct);
  } else {
    size_t off = p->lx.pos > 50 ? p->lx.pos - 50 : 0;
    snprintf(msg, sizeof(msg), "expected '%s' at line %d near: ...%.80s", punct,
             p->lx.line, p->lx.src + off);
  }
  parse_error(p, msg);
  return 0;
}

static char *take_ident(parser *p) {
  if (p->cur.type != TK_IDENT) {
    char msg[96];
    size_t off = p->lx.pos > 50 ? p->lx.pos - 50 : 0;
    snprintf(msg, sizeof(msg), "expected identifier at line %d near: ...%.40s",
             p->lx.line, p->lx.src + off);
    parse_error(p, msg);
    return NULL;
  }
  char *name = malloc(p->cur.len + 1);
  if (name != NULL) {
    memcpy(name, p->cur.start, p->cur.len);
    name[p->cur.len] = '\0';
  }
  advance(p);
  return name;
}

static td_js_node *parse_expression(parser *p);
static td_js_node *parse_statement(parser *p);
static td_js_node *parse_block(parser *p);
static td_js_node *parse_primary(parser *p);
static td_js_node *parse_one_param(parser *p);

/* ---- template literals ------------------------------------------------ */

/* Split the raw template into literal chunks (keys) and ${expr} children. */
static td_js_node *parse_template(parser *p) {
  const char *raw = p->cur.start;
  size_t len = p->cur.len;
  td_js_node *n = node_new(TD_JS_TEMPLATE);
  if (n == NULL) {
    advance(p);
    return NULL;
  }
  /* Upper bound: every other byte could start an interpolation; the exact
   * count is only known after the scanner below. */
  size_t chunks = len / 2 + 4;
  n->keys = calloc(chunks, sizeof(*n->keys));
  if (n->keys == NULL) {
    advance(p);
    td_web_js_free(n);
    return NULL;
  }
  size_t chunk_idx = 0;
  size_t seg = 0;
  for (size_t i = 0; i < len; i++) {
    if (raw[i] == '\\' && i + 1 < len) {
      i++;
      continue;
    }
    if (raw[i] == '$' && i + 1 < len && raw[i + 1] == '{') {
      /* literal chunk before the expression */
      n->keys[chunk_idx] = malloc(i - seg + 1);
      if (n->keys[chunk_idx] == NULL) {
        p->failed = 1;
        break;
      }
      memcpy(n->keys[chunk_idx], raw + seg, i - seg);
      n->keys[chunk_idx][i - seg] = '\0';
      chunk_idx++;
      /* find the matching '}' */
      size_t j = i + 2;
      int depth = 1;
      int quote = 0;
      for (; j < len; j++) {
        char c = raw[j];
        if (quote != 0) {
          if (c == quote) {
            size_t bs = 0;
            for (size_t k = j; k > 0 && raw[k - 1] == '\\'; k--) {
              bs++;
            }
            if ((bs % 2) == 0) {
              quote = 0;
            }
          }
          continue;
        }
        if (c == '"' || c == '\'' || c == '`') {
          quote = c;
        } else if (c == '{') {
          depth++;
        } else if (c == '}') {
          depth--;
          if (depth == 0) {
            break;
          }
        }
      }
      if (j >= len) {
        char tmsg[96];
      snprintf(tmsg, sizeof(tmsg), "unterminated template expression at line %d",
               p->lx.line);
      parse_error(p, tmsg);
        break;
      }
      /* Parse the embedded expression with a nested parser. */
      parser sub;
      memset(&sub, 0, sizeof(sub));
      sub.lx.src = raw + i + 2;
      sub.lx.len = j - (i + 2);
      sub.lx.line = p->lx.line;
      lex_next(&sub.lx, &sub.cur);
      td_js_node *expr = parse_expression(&sub);
      if (sub.failed || expr == NULL || sub.cur.type != TK_EOF) {
        parse_error(p, "bad template expression");
        td_web_js_free(expr);
        break;
      }
      node_push_expr(n, expr);
      i = j;
      seg = j + 1;
    }
  }
  if (!p->failed) {
    n->keys[chunk_idx] = malloc(len - seg + 1);
    if (n->keys[chunk_idx] == NULL) {
      p->failed = 1;
    } else {
      memcpy(n->keys[chunk_idx], raw + seg, len - seg);
      n->keys[chunk_idx][len - seg] = '\0';
      n->key_count = chunk_idx + 1;
    }
  }
  advance(p);
  return n;
}

/* ---- arrow functions --------------------------------------------------- */

struct parser_state {
  token cur;
  size_t pos;
  int line;
};

static void save_state(parser *p, struct parser_state *st) {
  st->cur = p->cur;
  st->pos = p->lx.pos;
  st->line = p->lx.line;
}

static void restore_state(parser *p, const struct parser_state *st) {
  p->cur = st->cur;
  p->lx.pos = st->pos;
  p->lx.line = st->line;
  p->failed = 0;
  /* Speculative parsing may have walked over a regex literal; the lexer
   * reports '' as an unexpected character there. Undo that error together
   * with the position, or the real parse inherits it. */
  p->lx.failed = 0;
  p->lx.err[0] = '\0';
}

static td_js_node *make_arrow(parser *p, td_js_node **params, size_t nparams) {
  td_js_node *fn = node_new(TD_JS_FUNC_EXPR);
  if (fn == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < nparams; i++) {
    node_push(fn, params[i], NULL);
  }
  if (peek_is(p, "{")) {
    node_push(fn, parse_block(p), NULL);
  } else {
    td_js_node *body = node_new(TD_JS_BLOCK);
    td_js_node *ret = node_new(TD_JS_RETURN);
    node_push(ret, parse_expression(p), NULL);
    node_push(body, ret, NULL);
    node_push(fn, body, NULL);
  }
  return fn;
}

/* "(" params ")" "=>" — returns NULL and restores the state when it is not an
 * arrow, so the caller can parse a parenthesised expression instead. */
static td_js_node *try_arrow_paren(parser *p) {
  struct parser_state st;
  save_state(p, &st);
  td_js_node *params[16];
  size_t nparams = 0;
  int is_arrow = 1;
  if (!accept(p, "(")) {
    return NULL;
  }
  while (!p->failed && !peek_is(p, ")")) {
    if (nparams >= 16) {
      is_arrow = 0;
      break;
    }
    td_js_node *id = parse_one_param(p);
    if (id != NULL) {
      params[nparams++] = id;
    }
    if (!accept(p, ",")) {
      break;
    }
  }
  if (p->failed || !is_arrow || !accept(p, ")")) {
    is_arrow = 0;
  } else if (!peek_is(p, "=>")) {
    is_arrow = 0;
  }
  if (!is_arrow) {
    for (size_t i = 0; i < nparams; i++) {
      td_web_js_free(params[i]);
    }
    restore_state(p, &st);
    return NULL;
  }
  advance(p); /* => */
  return make_arrow(p, params, nparams);
}

#define MAX_PARSE_DEPTH 200

static int depth = 0;


/* Parameters may carry defaults or destructuring patterns; the engine binds
 * names only, so patterns are skipped and defaults are parsed then dropped. */
static td_js_node *parse_one_param(parser *p) {
  if (p->cur.type == TK_IDENT) {
    td_js_node *id = node_new(TD_JS_IDENT);
    if (id != NULL) {
      id->name = take_ident(p);
    }
    if (accept(p, "=")) {
      td_web_js_free(parse_expression(p));
    }
    return id;
  }
  int depth_p = 0;
  while (!p->failed && p->cur.type != TK_EOF) {
    if (p->cur.type == TK_PUNCT) {
      char c = p->cur.start[0];
      if (c == '(' || c == '{' || c == '[') {
        depth_p++;
      } else if (c == ')' || c == '}' || c == ']') {
        if (depth_p == 0) {
          break;
        }
        depth_p--;
      } else if (c == ',' && depth_p == 0) {
        break;
      }
    }
    advance(p);
  }
  return NULL;
}

static td_js_node *parse_primary(parser *p) {
  if (++depth > MAX_PARSE_DEPTH) {
    parse_error(p, "expression too deep");
    depth--;
    return NULL;
  }
  td_js_node *n = NULL;
  if (peek_is(p, "/")) {
    /* Regular expression literal: kept as its source text; the engine has no
     * RegExp object yet, so callers pass it through untouched. */
    const char *src = p->lx.src;
    size_t i = (size_t)(p->cur.start - src) + 1;
    int in_class = 0;
    for (; i < p->lx.len; i++) {
      char c = src[i];
      if (c == '\\') {
        i++;
        continue;
      }
      if (c == '[') {
        in_class = 1;
      } else if (c == ']') {
        in_class = 0;
      } else if (c == '/' && !in_class) {
        break;
      }
    }
    size_t start = (size_t)(p->cur.start - src);
    size_t endpos = i < p->lx.len ? i + 1 : p->lx.len;
    while (endpos < p->lx.len && isalpha((unsigned char)src[endpos]) != 0) {
      endpos++;
    }
    n = node_new(TD_JS_STRING);
    if (n != NULL) {
      size_t n_len = endpos - start;
      n->str = malloc(n_len + 1);
      if (n->str != NULL) {
        memcpy(n->str, src + start, n_len);
        n->str[n_len] = '\0';
      }
    }
    p->lx.pos = endpos;
    lex_next(&p->lx, &p->cur);
    depth--;
    return n;
  }
  if (peek_is(p, "(")) {
    td_js_node *arrow = try_arrow_paren(p);
    if (arrow != NULL) {
      depth--;
      return arrow;
    }
  }
  if (peek_ident(p, "async")) {
    struct parser_state st;
    save_state(p, &st);
    advance(p);
    if (peek_is(p, "(")) {
      td_js_node *arrow = try_arrow_paren(p);
      if (arrow != NULL) {
        snprintf(arrow->op, sizeof(arrow->op), "async");
        depth--;
        return arrow;
      }
    }
    if (!peek_ident(p, "function")) {
      /* plain identifier named async (property, variable, …) */
      restore_state(p, &st);
    }
  }
  if (p->cur.type == TK_TEMPLATE) {
    td_js_node *t = parse_template(p);
    depth--;
    return t;
  }
  if (p->cur.type == TK_NUMBER) {
    n = node_new(TD_JS_NUMBER);
    if (n != NULL) {
      n->num = p->cur.num;
    }
    advance(p);
  } else if (p->cur.type == TK_STRING) {
    n = node_new(TD_JS_STRING);
    if (n != NULL) {
      n->str = p->cur.str != NULL ? p->cur.str : strdup("");
      p->cur.str = NULL;
    }
    advance(p);
  } else if (peek_ident(p, "true") || peek_ident(p, "false")) {
    int v = peek_ident(p, "true");
    n = node_new(TD_JS_BOOL);
    if (n != NULL) {
      n->num = v;
    }
    advance(p);
  } else if (peek_ident(p, "null") || peek_ident(p, "undefined")) {
    n = node_new(TD_JS_NULL);
    advance(p);
  } else if (peek_is(p, "(")) {
    advance(p);
    n = parse_expression(p);
    (void)expect(p, ")");
  } else if (peek_is(p, "[")) {
    advance(p);
    n = node_new(TD_JS_ARRAY);
    while (!p->failed && !peek_is(p, "]")) {
      if (accept(p, "...")) {
        td_js_node *sp = node_new(TD_JS_UNARY);
        snprintf(sp->op, sizeof(sp->op), "spread");
        node_push(sp, parse_expression(p), NULL);
        node_push(n, sp, NULL);
      } else {
        node_push(n, parse_expression(p), NULL);
      }
      if (!accept(p, ",")) {
        break;
      }
    }
    (void)expect(p, "]");
  } else if (peek_is(p, "{")) {
    advance(p);
    n = node_new(TD_JS_OBJECT);
    while (!p->failed && !peek_is(p, "}")) {
      if (accept(p, "...")) {
        node_push(n, parse_expression(p), NULL);
        if (!accept(p, ",")) {
          break;
        }
        continue;
      }
      char *key = NULL;
      if (peek_ident(p, "async") && p->lx.pos + 1 < p->lx.len) {
        /* async method: async name(args) { ... } */
        advance(p);
      }
      if (p->cur.type == TK_IDENT || p->cur.type == TK_STRING) {
        if (p->cur.type == TK_STRING) {
          key = p->cur.str;
          p->cur.str = NULL;
          advance(p);
        } else {
          key = take_ident(p);
        }
      } else {
        char msg[128];
        size_t off = p->lx.pos > 60 ? p->lx.pos - 60 : 0;
        snprintf(msg, sizeof(msg), "expected object key at line %d: ...%.90s",
                 p->lx.line, p->lx.src + off);
        parse_error(p, msg);
        break;
      }
      if (peek_is(p, "(")) {
        /* method shorthand: { name(args) { ... } } */
        td_js_node *fn = node_new(TD_JS_FUNC_EXPR);
        (void)expect(p, "(");
        while (!p->failed && !peek_is(p, ")")) {
          node_push(fn, parse_one_param(p), NULL);
          if (!accept(p, ",")) {
            break;
          }
        }
        (void)expect(p, ")");
        node_push(fn, parse_block(p), NULL);
        node_push(n, fn, key);
        key = NULL;
        if (!accept(p, ",")) {
          break;
        }
        continue;
      }
      if (!accept(p, ":")) {
        /* shorthand property: { id } means { id: id } */
        if (key != NULL) {
          td_js_node *id = node_new(TD_JS_IDENT);
          if (id != NULL) {
            id->name = strdup(key);
          }
          node_push(n, id, key);
        } else {
          free(key);
        }
      } else {
        node_push(n, parse_expression(p), key);
      }
      if (!accept(p, ",")) {
        break;
      }
    }
    (void)expect(p, "}");
  } else if (peek_ident(p, "function")) {
    advance(p);
    n = node_new(TD_JS_FUNC_EXPR);
    if (p->cur.type == TK_IDENT) {
      n->name = take_ident(p);
    }
    (void)expect(p, "(");
    while (!p->failed && !peek_is(p, ")")) {
      node_push(n, parse_one_param(p), NULL);
      if (!accept(p, ",")) {
        break;
      }
    }
    (void)expect(p, ")");
    node_push(n, parse_block(p), NULL);
  } else if (p->cur.type == TK_IDENT) {
    n = node_new(TD_JS_IDENT);
    if (n != NULL) {
      n->name = take_ident(p);
    }
    if (n != NULL && peek_is(p, "=>")) {
      advance(p);
      td_js_node *params[1] = {n};
      n = make_arrow(p, params, 1);
    }
  } else {
    char msg[192];
    if (p->cur.type == TK_EOF) {
      snprintf(msg, sizeof(msg), "unexpected end of input");
    } else {
      size_t off2 = p->lx.pos > 50 ? p->lx.pos - 50 : 0;
      snprintf(msg, sizeof(msg), "unexpected token at line %d near: ...%.40s",
               p->lx.line, p->lx.src + off2);
    }
    parse_error(p, msg);
  }
  depth--;
  return n;
}

static td_js_node *parse_postfix(parser *p) {
  td_js_node *n = parse_primary(p);
  while (!p->failed && n != NULL) {
    if (accept(p, ".") || accept(p, "?.")) {
      if (peek_is(p, "[")) {
        /* optional index: obj?.[key] */
        advance(p);
        td_js_node *idx = node_new(TD_JS_INDEX);
        node_push(idx, n, NULL);
        node_push(idx, parse_expression(p), NULL);
        (void)expect(p, "]");
        n = idx;
        continue;
      }
      if (peek_is(p, "(")) {
        /* optional call: fn?.(args) */
        td_js_node *c = node_new(TD_JS_CALL);
        node_push(c, n, NULL);
        advance(p);
        while (!p->failed && !peek_is(p, ")")) {
          if (accept(p, "...")) {
            td_js_node *sp = node_new(TD_JS_UNARY);
            snprintf(sp->op, sizeof(sp->op), "spread");
            node_push(sp, parse_expression(p), NULL);
            node_push(c, sp, NULL);
          } else {
            node_push(c, parse_expression(p), NULL);
          }
          if (!accept(p, ",")) {
            break;
          }
        }
        (void)expect(p, ")");
        n = c;
        continue;
      }
      td_js_node *m = node_new(TD_JS_MEMBER);
      if (m == NULL) {
        return n;
      }
      m->name = take_ident(p);
      node_push(m, n, NULL);
      n = m;
    } else if (accept(p, "[")) {
      td_js_node *m = node_new(TD_JS_INDEX);
      node_push(m, n, NULL);
      node_push(m, parse_expression(p), NULL);
      (void)expect(p, "]");
      n = m;
    } else if (accept(p, "++")) {
      td_js_node *u = node_new(TD_JS_UNARY);
      snprintf(u->op, sizeof(u->op), "post++");
      node_push(u, n, NULL);
      n = u;
    } else if (accept(p, "--")) {
      td_js_node *u = node_new(TD_JS_UNARY);
      snprintf(u->op, sizeof(u->op), "post--");
      node_push(u, n, NULL);
      n = u;
    } else if (accept(p, "(")) {
      td_js_node *c = node_new(TD_JS_CALL);
      node_push(c, n, NULL);
      while (!p->failed && !peek_is(p, ")")) {
        if (accept(p, "...")) {
          td_js_node *sp = node_new(TD_JS_UNARY);
          snprintf(sp->op, sizeof(sp->op), "spread");
          node_push(sp, parse_expression(p), NULL);
          node_push(c, sp, NULL);
        } else {
          node_push(c, parse_expression(p), NULL);
        }
        if (!accept(p, ",")) {
          break;
        }
      }
      (void)expect(p, ")");
      n = c;
    } else {
      break;
    }
  }
  return n;
}

static td_js_node *parse_unary(parser *p) {
  if (peek_is(p, "++") || peek_is(p, "--")) {
    int inc = peek_is(p, "++");
    advance(p);
    td_js_node *n = node_new(TD_JS_UNARY);
    snprintf(n->op, sizeof(n->op), "%s", inc ? "++" : "--");
    node_push(n, parse_unary(p), NULL);
    return n;
  }
  if (peek_ident(p, "new")) {
    advance(p);
    return parse_postfix(p);
  }
  if (peek_ident(p, "typeof")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_UNARY);
    snprintf(n->op, sizeof(n->op), "typeof");
    node_push(n, parse_unary(p), NULL);
    return n;
  }
  if (peek_ident(p, "await")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_UNARY);
    snprintf(n->op, sizeof(n->op), "await");
    node_push(n, parse_unary(p), NULL);
    return n;
  }
  if (peek_is(p, "!") || peek_is(p, "-") || peek_is(p, "+") ||
      peek_is(p, "~")) {
    char op[2] = {p->cur.start[0], 0};
    advance(p);
    td_js_node *n = node_new(TD_JS_UNARY);
    snprintf(n->op, sizeof(n->op), "%s", op);
    node_push(n, parse_unary(p), NULL);
    return n;
  }
  return parse_postfix(p);
}

static int bin_prec(const char *op, size_t len) {
  struct {
    const char *op;
    int prec;
  } const TABLE[] = {
      {"||", 1}, {"??", 1}, {"&&", 2}, {"|", 3}, {"^", 4}, {"&", 5},
      {"==", 6}, {"===", 6}, {"!=", 6}, {"!==", 6},
      {"<", 7}, {">", 7}, {"<=", 7}, {">=", 7},
      {"<<", 8}, {">>", 8}, {">>>", 8},
      {"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10},
  };
  for (size_t i = 0; i < sizeof(TABLE) / sizeof(TABLE[0]); i++) {
    if (strlen(TABLE[i].op) == len && memcmp(TABLE[i].op, op, len) == 0) {
      return TABLE[i].prec;
    }
  }
  return 0;
}

static td_js_node *parse_binary(parser *p, int min_prec) {
  td_js_node *left = parse_unary(p);
  while (!p->failed && left != NULL) {
    int prec = 0;
    char op[16] = {0};
    if (p->cur.type == TK_PUNCT) {
      prec = bin_prec(p->cur.start, p->cur.len);
    } else if (p->cur.type == TK_IDENT && p->cur.len == 2 &&
               memcmp(p->cur.start, "in", 2) == 0) {
      prec = 7;
      snprintf(op, sizeof(op), "in");
    } else if (p->cur.type == TK_IDENT && p->cur.len == 10 &&
               memcmp(p->cur.start, "instanceof", 10) == 0) {
      prec = 7;
      snprintf(op, sizeof(op), "instanceof");
    }
    if (prec == 0 || prec < min_prec) {
      break;
    }
    if (op[0] == '\0') {
      memcpy(op, p->cur.start, p->cur.len);
    }
    advance(p);
    td_js_node *right = parse_binary(p, prec + 1);
    td_js_node *n = node_new(TD_JS_BINARY);
    if (n == NULL) {
      return left;
    }
    snprintf(n->op, sizeof(n->op), "%s", op);
    node_push(n, left, NULL);
    node_push(n, right, NULL);
    left = n;
  }
  return left;
}

static td_js_node *parse_conditional(parser *p) {
  td_js_node *test = parse_binary(p, 1);
  if (accept(p, "?")) {
    td_js_node *n = node_new(TD_JS_COND);
    node_push(n, test, NULL);
    node_push(n, parse_expression(p), NULL);
    (void)expect(p, ":");
    node_push(n, parse_expression(p), NULL);
    return n;
  }
  return test;
}

static td_js_node *parse_expression(parser *p) {
  td_js_node *left = parse_conditional(p);
  if (!p->failed && p->cur.type == TK_PUNCT &&
      ((p->cur.len == 1 && p->cur.start[0] == '=') ||
       (p->cur.len == 2 && p->cur.start[1] == '=' &&
        strchr("+-*/%|&^", p->cur.start[0]) != NULL) ||
       (p->cur.len == 3 && p->cur.start[0] == '<' &&
        p->cur.start[1] == '<' && p->cur.start[2] == '=') ||
       (p->cur.len == 3 && p->cur.start[0] == '>' &&
        p->cur.start[1] == '>' && p->cur.start[2] == '='))) {
    char op[4] = {0};
    memcpy(op, p->cur.start, p->cur.len);
    advance(p);
    td_js_node *n = node_new(TD_JS_ASSIGN);
    snprintf(n->op, sizeof(n->op), "%s", op);
    node_push(n, left, NULL);
    node_push(n, parse_expression(p), NULL);
    return n;
  }
  return left;
}

static td_js_node *parse_comma(parser *p) {
  td_js_node *left = parse_expression(p);
  while (!p->failed && accept(p, ",")) {
    td_js_node *n = node_new(TD_JS_BINARY);
    snprintf(n->op, sizeof(n->op), ",");
    node_push(n, left, NULL);
    node_push(n, parse_expression(p), NULL);
    left = n;
  }
  return left;
}

static td_js_node *parse_var(parser *p) {
  advance(p); /* var/let/const */
  td_js_node *block = node_new(TD_JS_BLOCK);
  for (;;) {
    td_js_node *decl = node_new(TD_JS_VAR);
    if (p->cur.type == TK_PUNCT &&
        (p->cur.start[0] == '[' || p->cur.start[0] == '{')) {
      /* destructuring pattern: parsed and dropped for now */
      char open = p->cur.start[0];
      char close = open == '[' ? ']' : '}';
      int depth_p = 0;
      while (p->cur.type != TK_EOF && !p->failed) {
        if (p->cur.type == TK_PUNCT) {
          char c = p->cur.start[0];
          if (c == open) {
            depth_p++;
          } else if (c == close) {
            depth_p--;
            if (depth_p == 0) {
              advance(p);
              break;
            }
          }
        }
        advance(p);
      }
    } else {
      decl->name = take_ident(p);
    }
    if (accept(p, "=")) {
      node_push(decl, parse_expression(p), NULL);
    }
    node_push(block, decl, NULL);
    if (!accept(p, ",")) {
      break;
    }
  }
  accept(p, ";");
  return block;
}

static td_js_node *parse_block(parser *p) {
  td_js_node *n = node_new(TD_JS_BLOCK);
  if (!expect(p, "{")) {
    return n;
  }
  while (!p->failed && !peek_is(p, "}") && p->cur.type != TK_EOF) {
    td_js_node *stmt = parse_statement(p);
    if (stmt != NULL) {
      node_push(n, stmt, NULL);
    }
  }
  (void)expect(p, "}");
  return n;
}

static td_js_node *parse_paren_expr(parser *p) {
  (void)expect(p, "(");
  td_js_node *e = parse_expression(p);
  (void)expect(p, ")");
  return e;
}

static td_js_node *parse_statement(parser *p) {
  if (peek_is(p, "{")) {
    return parse_block(p);
  }
  if (peek_is(p, ";")) {
    advance(p);
    return NULL;
  }
  if (peek_ident(p, "var") || peek_ident(p, "let") || peek_ident(p, "const")) {
    return parse_var(p);
  }
  int async_decl = 0;
  if (peek_ident(p, "async")) {
    struct parser_state st;
    save_state(p, &st);
    advance(p);
    if (!peek_ident(p, "function")) {
      restore_state(p, &st);
    } else {
      async_decl = 1;
    }
  }
  if (peek_ident(p, "function")) {
    advance(p);
    td_js_node *fn = node_new(TD_JS_FUNC);
    if (async_decl) {
      snprintf(fn->op, sizeof(fn->op), "async");
    }
    fn->name = take_ident(p);
    (void)expect(p, "(");
    while (!p->failed && !peek_is(p, ")")) {
      node_push(fn, parse_one_param(p), NULL);
      if (!accept(p, ",")) {
        break;
      }
    }
    (void)expect(p, ")");
    node_push(fn, parse_block(p), NULL);
    return fn;
  }
  if (peek_ident(p, "if")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_IF);
    node_push(n, parse_paren_expr(p), NULL);
    node_push(n, parse_statement(p), NULL);
    if (peek_ident(p, "else")) {
      advance(p);
      node_push(n, parse_statement(p), NULL);
    }
    return n;
  }
  if (peek_ident(p, "while")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_WHILE);
    node_push(n, parse_paren_expr(p), NULL);
    node_push(n, parse_statement(p), NULL);
    return n;
  }
  if (peek_ident(p, "for")) {
    advance(p);
    (void)expect(p, "(");
    td_js_node *n = node_new(TD_JS_FOR);
    td_js_node *init = NULL;
    if (!peek_is(p, ";")) {
      if (peek_ident(p, "var") || peek_ident(p, "let") ||
          peek_ident(p, "const")) {
        init = parse_var(p);
      } else {
        init = node_new(TD_JS_EXPR_STMT);
        node_push(init, parse_comma(p), NULL);
        accept(p, ";");
      }
    } else {
      advance(p);
    }
    /* for (const x of expr) / for (const k in obj) */
    if (init != NULL ||
        p->cur.type == TK_IDENT) {
      int is_of = peek_ident(p, "of");
      int is_in = peek_ident(p, "in");
      if (is_of || is_in) {
        td_js_node *target = init;
        if (target != NULL && target->type == TD_JS_BLOCK &&
            target->nkids == 1) {
          target = target->kids[0];
        }
        if (target == NULL) {
          target = node_new(TD_JS_IDENT);
          target->name = take_ident(p);
        }
        advance(p); /* of/in */
        td_js_node *iter = parse_expression(p);
        (void)expect(p, ")");
        td_js_node *loop = node_new(is_of ? TD_JS_FOR_OF : TD_JS_FOR_IN);
        node_push(loop, target, NULL);
        node_push(loop, iter, NULL);
        node_push(loop, parse_statement(p), NULL);
        return loop;
      }
    }
    node_push(n, init, NULL);
    td_js_node *cond = NULL;
    if (!peek_is(p, ";")) {
      cond = parse_expression(p);
    }
    (void)expect(p, ";");
    node_push(n, cond, NULL);
    td_js_node *step = NULL;
    if (!peek_is(p, ")")) {
      step = parse_comma(p);
    }
    (void)expect(p, ")");
    node_push(n, step, NULL);
    node_push(n, parse_statement(p), NULL);
    return n;
  }
  if (peek_ident(p, "import")) {
    /* ES module import: skipped (the engine runs pages as plain scripts). */
    while (!p->failed && p->cur.type != TK_EOF && !peek_is(p, ";")) {
      if (peek_is(p, "{")) {
        int depth_p = 0;
        while (p->cur.type != TK_EOF && !p->failed) {
          if (peek_is(p, "{")) {
            depth_p++;
          } else if (peek_is(p, "}")) {
            depth_p--;
            if (depth_p == 0) {
              advance(p);
              break;
            }
          }
          advance(p);
        }
        continue;
      }
      advance(p);
    }
    accept(p, ";");
    return NULL;
  }
  if (peek_ident(p, "export")) {
    advance(p);
    if (peek_ident(p, "default")) {
      advance(p);
    }
    if (peek_ident(p, "const") || peek_ident(p, "let") ||
        peek_ident(p, "var") || peek_ident(p, "function") ||
        peek_ident(p, "class")) {
      return parse_statement(p);
    }
    while (!p->failed && p->cur.type != TK_EOF && !peek_is(p, ";")) {
      advance(p);
    }
    accept(p, ";");
    return NULL;
  }
  if (peek_ident(p, "class")) {
    advance(p);
    td_js_node *cls = node_new(TD_JS_CLASS);
    if (p->cur.type == TK_IDENT) {
      cls->name = take_ident(p);
    }
    if (!expect(p, "{")) {
      return cls;
    }
    while (!p->failed && !peek_is(p, "}") && p->cur.type != TK_EOF) {
      if (peek_ident(p, "static")) {
        advance(p);
      }
      if (p->cur.type != TK_IDENT) {
        advance(p);
        continue;
      }
      char *mname = take_ident(p);
      if (mname != NULL &&
          (strcmp(mname, "async") == 0 || strcmp(mname, "get") == 0 ||
           strcmp(mname, "set") == 0) &&
          p->cur.type == TK_IDENT) {
        free(mname);
        mname = take_ident(p);
      }
      if (peek_is(p, "*")) {
        advance(p);
      }
      if (peek_is(p, "(")) {
        td_js_node *fn = node_new(TD_JS_FUNC_EXPR);
        (void)expect(p, "(");
        while (!p->failed && !peek_is(p, ")")) {
          node_push(fn, parse_one_param(p), NULL);
          if (!accept(p, ",")) {
            break;
          }
        }
        (void)expect(p, ")");
        node_push(fn, parse_block(p), NULL);
        node_push(cls, fn, mname);
      } else {
        free(mname);
        int field_depth = 0;
        while (!p->failed && p->cur.type != TK_EOF) {
          if (peek_is(p, "{")) {
            field_depth++;
          } else if (peek_is(p, "}")) {
            if (field_depth == 0) {
              break;
            }
            field_depth--;
          } else if (field_depth == 0 && peek_is(p, ";")) {
            advance(p);
            break;
          }
          advance(p);
        }
      }
    }
    (void)expect(p, "}");
    return cls;
  }
  if (peek_ident(p, "switch")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_SWITCH);
    node_push(n, parse_paren_expr(p), NULL);
    if (!expect(p, "{")) {
      return n;
    }
    while (!p->failed && !peek_is(p, "}") && p->cur.type != TK_EOF) {
      if (peek_ident(p, "case")) {
        advance(p);
        td_js_node *value = parse_expression(p);
        (void)expect(p, ":");
        td_js_node *body = node_new(TD_JS_BLOCK);
        while (!p->failed && !peek_is(p, "}") && !peek_ident(p, "case") &&
               !peek_ident(p, "default")) {
          td_js_node *stmt = parse_statement(p);
          if (stmt != NULL) {
            node_push(body, stmt, NULL);
          }
        }
        td_js_node *entry = node_new(TD_JS_BLOCK);
        node_push(entry, value, NULL);
        node_push(entry, body, NULL);
        node_push(n, entry, strdup("case"));
      } else if (peek_ident(p, "default")) {
        advance(p);
        (void)expect(p, ":");
        td_js_node *body = node_new(TD_JS_BLOCK);
        while (!p->failed && !peek_is(p, "}") && !peek_ident(p, "case") &&
               !peek_ident(p, "default")) {
          td_js_node *stmt = parse_statement(p);
          if (stmt != NULL) {
            node_push(body, stmt, NULL);
          }
        }
        node_push(n, body, strdup("default"));
      } else {
        advance(p);
      }
    }
    (void)expect(p, "}");
    return n;
  }
  if (peek_ident(p, "try")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_TRY);
    node_push(n, parse_block(p), NULL);
    if (peek_ident(p, "catch")) {
      advance(p);
      if (accept(p, "(")) {
        n->name = take_ident(p);
        (void)expect(p, ")");
      }
      node_push(n, parse_block(p), NULL);
    }
    if (peek_ident(p, "finally")) {
      advance(p);
      node_push(n, parse_block(p), NULL);
    }
    return n;
  }
  if (peek_ident(p, "throw")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_THROW);
    node_push(n, parse_expression(p), NULL);
    accept(p, ";");
    return n;
  }
  if (peek_ident(p, "return")) {
    advance(p);
    td_js_node *n = node_new(TD_JS_RETURN);
    if (!peek_is(p, ";") && !peek_is(p, "}") && p->cur.type != TK_EOF) {
      node_push(n, parse_expression(p), NULL);
    }
    accept(p, ";");
    return n;
  }
  if (peek_ident(p, "break") || peek_ident(p, "continue")) {
    int brk = peek_ident(p, "break");
    advance(p);
    accept(p, ";");
    return node_new(brk ? TD_JS_BREAK : TD_JS_CONTINUE);
  }
  td_js_node *n = node_new(TD_JS_EXPR_STMT);
  node_push(n, parse_expression(p), NULL);
  accept(p, ";");
  return n;
}

td_js_node *td_web_js_parse(const char *src, size_t len, char *err,
                            size_t err_cap) {
  parser p;
  memset(&p, 0, sizeof(p));
  p.lx.src = src;
  p.lx.len = len;
  p.lx.line = 1;
  lex_next(&p.lx, &p.cur);
  if (p.lx.failed) {
    if (err != NULL) {
      snprintf(err, err_cap, "%s", p.lx.err);
    }
    return NULL;
  }
  td_js_node *program = node_new(TD_JS_PROGRAM);
  if (program == NULL) {
    return NULL;
  }
  depth = 0;
  while (!p.failed && p.cur.type != TK_EOF) {
    td_js_node *stmt = parse_statement(&p);
    if (stmt != NULL) {
      node_push(program, stmt, NULL);
    }
  }
  if (p.failed || p.lx.failed) {
    if (err != NULL) {
      snprintf(err, err_cap, "%s",
               p.failed ? p.err : p.lx.err);
    }
    td_web_js_free(program);
    return NULL;
  }
  return program;
}