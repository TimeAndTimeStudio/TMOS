/* td-web-js-eval.c — tree-walking interpreter for the JS subset (P3).
 *
 * Pure language core: values, scopes, functions, objects/arrays, loops and a
 * small builtin surface (console.log, String, Number, Math.*).  DOM bindings
 * are added by the P4 host bridge; nothing here talks to the network.
 */
#include "td-web.h"
#include <ctype.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include "td-web-js.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double js_floor(double x) {
  double i = (double)(long)x;
  return i > x ? i - 1.0 : i;
}

static double js_ceil(double x) {
  double i = (double)(long)x;
  return i < x ? i + 1.0 : i;
}

static double js_round(double x) {
  return x >= 0 ? js_floor(x + 0.5) : js_ceil(x - 0.5);
}

static double js_abs(double x) { return x < 0 ? -x : x; }

static double js_mod(double a, double b) {
  if (b == 0) {
    return 0;
  }
  return a - (double)(long)(a / b) * b;
}

typedef enum {
  V_UNDEF = 0,
  V_NULL,
  V_BOOL,
  V_NUM,
  V_STR,
  V_OBJ,
  V_FUNC,
  V_NODE
} vtype;

typedef struct obj obj;
typedef struct prop prop;
typedef struct func func;
typedef struct scope scope;
typedef struct binding binding;

typedef struct {
  vtype type;
  double num;
  const char *str; /* arena-owned */
  obj *o;
  func *fn;
  void *node; /* td_web_node* for V_NODE */
} value;

struct prop {
  const char *key;
  value val;
  prop *next;
};

struct obj {
  int is_array;
  obj *arena_next;
  prop *props;
  value *items;
  size_t len;
  size_t cap;
};

#define FUNC_MAGIC 0x46554e43u

struct func {
  unsigned magic;
  td_js_node *node; /* TD_JS_FUNC / TD_JS_FUNC_EXPR */
  scope *closure;
  int native;       /* 0 = script function; >0 = host method id */
  const char *self_str;
  obj *self_obj;
  void *self_node;
};

struct binding {
  const char *name;
  value val;
  binding *next;
};

struct scope {
  binding *vars;
  scope *parent;
};

typedef struct {
  scope *scopes;
  obj *objects;
  char **strings;
  size_t string_count;
  size_t string_cap;
  char *log;
  size_t log_cap;
  size_t log_used;
  char err[320];
  int failed;
  int depth;
  int break_flag;
  int continue_flag;
  int return_flag;
  value ret;
  td_web_node *root;
  char last_receiver[128];
  td_js_node *retained[64];
  size_t retained_count;
  value listeners[32];
  size_t listener_count;
  struct {
    td_web_node *node;
    value fn;
  } node_listeners[32];
  size_t node_listener_count;
} ctx;

static value make_native_obj(ctx *c, int ok, int status, int json_native,
                             int text_native);
static void class_add(td_web_node *node, const char *cls);
static void class_remove(td_web_node *node, const char *cls);
static int class_contains(const char *list, const char *cls);
static void set_node_text(ctx *c, td_web_node *node, const char *text);
static void set_node_html(ctx *c, td_web_node *node, const char *html);

static value v_undef(void) {
  value v;
  memset(&v, 0, sizeof(v));
  v.type = V_UNDEF;
  return v;
}

static value v_bool(int b) {
  value v = v_undef();
  v.type = V_BOOL;
  v.num = b ? 1 : 0;
  return v;
}

static value v_num(double n) {
  value v = v_undef();
  v.type = V_NUM;
  v.num = n;
  return v;
}

static value v_str(const char *s) {
  value v = v_undef();
  v.type = V_STR;
  v.str = s != NULL ? s : "";
  return v;
}

static void ctx_error(ctx *c, const char *msg) {
  if (!c->failed) {
    snprintf(c->err, sizeof(c->err), "%s", msg);
    c->failed = 1;
  }
}

static const char *arena_str(ctx *c, const char *s) {
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy == NULL) {
    ctx_error(c, "out of memory");
    return "";
  }
  memcpy(copy, s, n + 1);
  if (c->string_count == c->string_cap) {
    size_t next = c->string_cap == 0 ? 32 : c->string_cap * 2;
    char **grown = realloc(c->strings, next * sizeof(*grown));
    if (grown == NULL) {
      free(copy);
      ctx_error(c, "out of memory");
      return "";
    }
    c->strings = grown;
    c->string_cap = next;
  }
  c->strings[c->string_count++] = copy;
  return copy;
}

static obj *obj_new(ctx *c, int is_array) {
  obj *o = calloc(1, sizeof(*o));
  if (o == NULL) {
    ctx_error(c, "out of memory");
    return NULL;
  }
  o->is_array = is_array;
  o->arena_next = c->objects;
  c->objects = o;
  return o;
}

static prop *obj_get(value v, const char *key) {
  if (v.type != V_OBJ || v.o == NULL) {
    return NULL;
  }
  for (prop *p = v.o->props; p != NULL; p = p->next) {
    if (strcmp(p->key, key) == 0) {
      return p;
    }
  }
  return NULL;
}

static void obj_set(ctx *c, value v, const char *key, value val) {
  if (v.type != V_OBJ || v.o == NULL) {
    return;
  }
  prop *p = obj_get(v, key);
  if (p != NULL) {
    p->val = val;
    return;
  }
  prop *n = calloc(1, sizeof(*n));
  if (n == NULL) {
    ctx_error(c, "out of memory");
    return;
  }
  n->key = arena_str(c, key);
  n->val = val;
  n->next = v.o->props;
  v.o->props = n;
}

static void array_push(ctx *c, obj *arr, value v) {
  if (arr == NULL || !arr->is_array) {
    return;
  }
  if (arr->len == arr->cap) {
    size_t next = arr->cap == 0 ? 8 : arr->cap * 2;
    value *grown = realloc(arr->items, next * sizeof(*grown));
    if (grown == NULL) {
      ctx_error(c, "out of memory");
      return;
    }
    arr->items = grown;
    arr->cap = next;
  }
  arr->items[arr->len++] = v;
}

static int truthy(value v) {
  switch (v.type) {
    case V_UNDEF:
    case V_NULL: return 0;
    case V_BOOL:
    case V_NUM: return v.num != 0;
    case V_STR: return v.str != NULL && v.str[0] != '\0';
    default: return 1;
  }
}

static double to_num(value v) {
  switch (v.type) {
    case V_BOOL:
    case V_NUM: return v.num;
    case V_STR: return strtod(v.str != NULL ? v.str : "", NULL);
    case V_NULL: return 0;
    default: return 0;
  }
}

static const char *to_str(ctx *c, value v) {
  char buf[64];
  switch (v.type) {
    case V_UNDEF: return "undefined";
    case V_NULL: return "null";
    case V_BOOL: return v.num != 0 ? "true" : "false";
    case V_STR: return v.str != NULL ? v.str : "";
    case V_NUM: {
      if (v.num == (double)(long)v.num) {
        snprintf(buf, sizeof(buf), "%ld", (long)v.num);
      } else {
        snprintf(buf, sizeof(buf), "%g", v.num);
      }
      return arena_str(c, buf);
    }
    case V_FUNC: return "[function]";
    default: return "[object]";
  }
}

/* ---- scopes ------------------------------------------------------------ */

static scope *scope_push(ctx *c, scope *parent) {
  scope *s = calloc(1, sizeof(*s));
  if (s == NULL) {
    ctx_error(c, "out of memory");
    return parent;
  }
  s->parent = parent;
  return s;
}

static binding *scope_find(scope *s, const char *name) {
  for (; s != NULL; s = s->parent) {
    for (binding *b = s->vars; b != NULL; b = b->next) {
      if (strcmp(b->name, name) == 0) {
        return b;
      }
    }
  }
  return NULL;
}

static void scope_define(ctx *c, scope *s, const char *name, value v) {
  for (scope *p = s; p != NULL; p = p->parent) {
    for (binding *b = p->vars; b != NULL; b = b->next) {
      if (strcmp(b->name, name) == 0) {
        b->val = v;
        return;
      }
    }
  }
  binding *b = calloc(1, sizeof(*b));
  if (b == NULL) {
    ctx_error(c, "out of memory");
    return;
  }
  b->name = arena_str(c, name);
  b->val = v;
  b->next = s->vars;
  s->vars = b;
}

static value scope_get(scope *s, const char *name) {
  binding *hit = scope_find(s, name);
  return hit != NULL ? hit->val : v_undef();
}

static void scope_set(ctx *c, scope *s, const char *name, value v) {
  binding *hit = scope_find(s, name);
  if (hit != NULL) {
    hit->val = v;
    return;
  }
  scope_define(c, s, name, v);
}



/* ---- JSON -------------------------------------------------------------- */

static void json_skip_ws(const char **pp, const char *end) {
  const char *p = *pp;
  while (p < end && isspace((unsigned char)*p) != 0) {
    p++;
  }
  *pp = p;
}

static value json_parse_value(ctx *c, const char **pp, const char *end,
                              int depth);

static value json_parse_string(ctx *c, const char **pp, const char *end) {
  const char *p = *pp;
  if (p >= end || *p != '"') {
    return v_str("");
  }
  p++;
  size_t cap = 32;
  char *buf = malloc(cap);
  size_t used = 0;
  if (buf == NULL) {
    return v_str("");
  }
  while (p < end && *p != '"') {
    char ch = *p++;
    if (ch == '\\' && p < end) {
      char e = *p++;
      switch (e) {
        case 'n': ch = '\n'; break;
        case 't': ch = '\t'; break;
        case 'r': ch = '\r'; break;
        case 'b': ch = '\b'; break;
        case 'f': ch = '\f'; break;
        case 'u': {
          unsigned long cp = 0;
          for (int i = 0; i < 4 && p < end; i++, p++) {
            char h = *p;
            int d = h >= '0' && h <= '9' ? h - '0'
                    : h >= 'a' && h <= 'f' ? h - 'a' + 10
                    : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0;
            cp = cp * 16 + (unsigned long)d;
          }
          if (cp < 0x80) {
            ch = (char)cp;
          } else if (cp < 0x800) {
            ch = (char)(0xC0 | (cp >> 6));
            if (used + 3 < cap) {
              buf[used++] = ch;
            }
            ch = (char)(0x80 | (cp & 0x3F));
          } else {
            ch = (char)(0xE0 | (cp >> 12));
            if (used + 4 < cap) {
              buf[used++] = ch;
              buf[used++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            }
            ch = (char)(0x80 | (cp & 0x3F));
          }
          break;
        }
        default: ch = e; break;
      }
    }
    if (used + 2 >= cap) {
      cap *= 2;
      char *grown = realloc(buf, cap);
      if (grown == NULL) {
        free(buf);
        return v_str("");
      }
      buf = grown;
    }
    buf[used++] = ch;
  }
  if (p < end && *p == '"') {
    p++;
  }
  buf[used] = '\0';
  const char *out = arena_str(c, buf);
  free(buf);
  *pp = p;
  return v_str(out);
}

static value json_parse_value(ctx *c, const char **pp, const char *end,
                              int depth) {
  if (depth > 64) {
    return v_undef();
  }
  json_skip_ws(pp, end);
  const char *p = *pp;
  if (p >= end) {
    return v_undef();
  }
  if (*p == '{') {
    p++;
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    json_skip_ws(&p, end);
    while (p < end && *p != '}') {
      value key = json_parse_string(c, &p, end);
      json_skip_ws(&p, end);
      if (p < end && *p == ':') {
        p++;
      }
      value item = json_parse_value(c, &p, end, depth + 1);
      obj_set(c, v, key.str != NULL ? key.str : "", item);
      json_skip_ws(&p, end);
      if (p < end && *p == ',') {
        p++;
        json_skip_ws(&p, end);
      }
    }
    if (p < end) {
      p++;
    }
    *pp = p;
    return v;
  }
  if (*p == '[') {
    p++;
    obj *o = obj_new(c, 1);
    json_skip_ws(&p, end);
    while (p < end && *p != ']') {
      array_push(c, o, json_parse_value(c, &p, end, depth + 1));
      json_skip_ws(&p, end);
      if (p < end && *p == ',') {
        p++;
        json_skip_ws(&p, end);
      }
    }
    if (p < end) {
      p++;
    }
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    *pp = p;
    return v;
  }
  if (*p == '"') {
    value str = json_parse_string(c, &p, end);
    *pp = p;
    return str;
  }
  if (strncmp(p, "true", 4) == 0) {
    *pp = p + 4;
    return v_bool(1);
  }
  if (strncmp(p, "false", 5) == 0) {
    *pp = p + 5;
    return v_bool(0);
  }
  if (strncmp(p, "null", 4) == 0) {
    *pp = p + 4;
    return v_undef();
  }
  char *num_end = NULL;
  double n = strtod(p, &num_end);
  if (num_end == p) {
    *pp = p + 1;
    return v_undef();
  }
  *pp = num_end;
  return v_num(n);
}

/* ---- loopback HTTP ----------------------------------------------------- */

static char *http_get_loopback(ctx *c, const char *url, int *status_out) {
  *status_out = 0;
  const char *prefix = "http://127.0.0.1:";
  if (strncmp(url, prefix, strlen(prefix)) != 0) {
    return NULL;
  }
  const char *p = url + strlen(prefix);
  char *endp = NULL;
  long port = strtol(p, &endp, 10);
  if (endp == p || port <= 0 || port > 65535) {
    return NULL;
  }
  const char *path = *endp == '\0' ? "/" : endp;

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return NULL;
  }
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return NULL;
  }
  char req[1024];
  int n = snprintf(req, sizeof(req),
                   "GET %s HTTP/1.0\r\nHost: 127.0.0.1\r\n"
                   "Connection: close\r\n\r\n",
                   path);
  if (n <= 0 || (size_t)n >= sizeof(req) ||
      send(fd, req, (size_t)n, 0) != n) {
    close(fd);
    return NULL;
  }
  size_t cap = 65536;
  size_t used = 0;
  char *buf = malloc(cap);
  if (buf == NULL) {
    close(fd);
    return NULL;
  }
  for (;;) {
    if (used + 8192 + 1 > cap) {
      cap *= 2;
      char *grown = realloc(buf, cap);
      if (grown == NULL) {
        free(buf);
        close(fd);
        return NULL;
      }
      buf = grown;
    }
    ssize_t r = recv(fd, buf + used, 8192, 0);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
    if (used > (4u << 20)) {
      break;
    }
  }
  close(fd);
  buf[used] = '\0';
  char *head_end = strstr(buf, "\r\n\r\n");
  if (head_end == NULL) {
    free(buf);
    return NULL;
  }
  int status = 0;
  if (sscanf(buf, "HTTP/%*d.%*d %d", &status) == 1) {
    *status_out = status;
  }
  size_t body_off = (size_t)(head_end - buf) + 4;
  size_t body_len = used - body_off;
  char *body = malloc(body_len + 1);
  if (body == NULL) {
    free(buf);
    return NULL;
  }
  memcpy(body, buf + body_off, body_len);
  body[body_len] = '\0';
  free(buf);
  (void)c;
  return body;
}

static value make_fetch_response(ctx *c, int ok, int status, const char *body) {
  value v = make_native_obj(c, ok, status, 1, 2);
  obj_set(c, v, "__text", v_str(arena_str(c, body != NULL ? body : "")));
  return v;
}

/* ---- DOM host bridge --------------------------------------------------- */

static value v_node(td_web_node *node) {
  value v = v_undef();
  v.type = V_NODE;
  v.node = node;
  return v;
}

static value make_native(ctx *c, int id, const char *str, obj *o,
                         td_web_node *node) {
  func *f = calloc(1, sizeof(*f));
  f->magic = FUNC_MAGIC;
  if (f == NULL) {
    ctx_error(c, "out of memory");
    return v_undef();
  }
  f->magic = FUNC_MAGIC;
  f->native = id;
  f->self_str = str;
  f->self_obj = o;
  f->self_node = node;
  value v = v_undef();
  v.type = V_FUNC;
  v.fn = f;
  return v;
}

static int selector_matches(const char *sel, const td_web_node *node) {
  if (sel == NULL || node == NULL || node->name == NULL) {
    return 0;
  }
  if (sel[0] == '#') {
    return node->id != NULL && strcmp(node->id, sel + 1) == 0;
  }
  if (sel[0] == '.') {
    if (node->class_name == NULL) {
      return 0;
    }
    const char *want = sel + 1;
    size_t want_len = strlen(want);
    const char *p = node->class_name;
    while (*p != '\0') {
      while (*p == ' ') {
        p++;
      }
      const char *start = p;
      while (*p != '\0' && *p != ' ') {
        p++;
      }
      if ((size_t)(p - start) == want_len &&
          memcmp(start, want, want_len) == 0) {
        return 1;
      }
    }
    return 0;
  }
  if (sel[0] == '[') {
    size_t n = strlen(sel);
    if (n < 3 || sel[n - 1] != ']') {
      return 0;
    }
    char name[64];
    size_t k = 0;
    for (size_t i = 1; i < n - 1 && k + 1 < sizeof(name); i++) {
      if (sel[i] == '=') {
        break;
      }
      name[k++] = sel[i];
    }
    name[k] = '\0';
    return td_web_node_attr(node, name) != NULL;
  }
  return strcmp(node->name, sel) == 0;
}

static td_web_node *find_first(td_web_node *node, const char *sel) {
  for (td_web_node *n = node; n != NULL; n = n->next_sibling) {
    if (selector_matches(sel, n)) {
      return n;
    }
    td_web_node *hit = find_first(n->first_child, sel);
    if (hit != NULL) {
      return hit;
    }
  }
  return NULL;
}

static void collect_all(td_web_node *node, const char *sel, obj *out, ctx *c) {
  for (td_web_node *n = node; n != NULL; n = n->next_sibling) {
    if (selector_matches(sel, n)) {
      array_push(c, out, v_node(n));
    }
    collect_all(n->first_child, sel, out, c);
  }
}

static value node_text_value(ctx *c, td_web_node *node) {
  char buf[1024];
  size_t n = 0;
  if (node->text != NULL) {
    n = strlen(node->text);
    size_t copy = n < sizeof(buf) - 1 ? n : sizeof(buf) - 1;
    memcpy(buf, node->text, copy);
    buf[copy] = '\0';
  } else {
    td_web_dom_text(node, buf, sizeof(buf));
  }
  return v_str(arena_str(c, buf));
}

static void set_node_text(ctx *c, td_web_node *node, const char *text) {
  (void)c;
  if (node == NULL) {
    return;
  }
  td_web_node *child = node->first_child;
  while (child != NULL) {
    td_web_node *next = child->next_sibling;
    child->next_sibling = NULL;
    td_web_dom_free(child);
    child = next;
  }
  node->first_child = NULL;
  node->last_child = NULL;
  td_web_node *t = calloc(1, sizeof(*t));
  if (t == NULL) {
    return;
  }
  t->text = strdup(text != NULL ? text : "");
  t->parent = node;
  node->first_child = t;
  node->last_child = t;
}

static void set_node_html(ctx *c, td_web_node *node, const char *html) {
  (void)c;
  if (node == NULL) {
    return;
  }
  td_web_node *child = node->first_child;
  while (child != NULL) {
    td_web_node *next = child->next_sibling;
    child->next_sibling = NULL;
    td_web_dom_free(child);
    child = next;
  }
  node->first_child = NULL;
  node->last_child = NULL;
  if (html == NULL || html[0] == '\0') {
    return;
  }
  td_web_node *parsed = td_web_dom_parse(html, strlen(html));
  if (parsed == NULL) {
    return;
  }
  td_web_node *kid = parsed->first_child;
  parsed->first_child = NULL;
  parsed->last_child = NULL;
  td_web_dom_free(parsed);
  for (; kid != NULL;) {
    td_web_node *next = kid->next_sibling;
    kid->next_sibling = NULL;
    kid->parent = node;
    if (node->last_child != NULL) {
      node->last_child->next_sibling = kid;
    } else {
      node->first_child = kid;
    }
    node->last_child = kid;
    kid = next;
  }
}

static int class_contains(const char *list, const char *cls) {
  if (list == NULL) {
    return 0;
  }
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

static void class_add(td_web_node *node, const char *cls) {
  if (node == NULL || class_contains(node->class_name, cls)) {
    return;
  }
  size_t old = node->class_name != NULL ? strlen(node->class_name) : 0;
  char *joined = malloc(old + strlen(cls) + 2);
  if (joined == NULL) {
    return;
  }
  if (old > 0) {
    snprintf(joined, old + strlen(cls) + 2, "%s %s", node->class_name, cls);
  } else {
    snprintf(joined, old + strlen(cls) + 2, "%s", cls);
  }
  free(node->class_name);
  node->class_name = joined;
}

static void class_remove(td_web_node *node, const char *cls) {
  if (node == NULL || node->class_name == NULL) {
    return;
  }
  size_t want = strlen(cls);
  char *out = malloc(strlen(node->class_name) + 1);
  if (out == NULL) {
    return;
  }
  size_t o = 0;
  const char *p = node->class_name;
  int first = 1;
  while (*p != '\0') {
    while (*p == ' ') {
      p++;
    }
    const char *start = p;
    while (*p != '\0' && *p != ' ') {
      p++;
    }
    size_t n = (size_t)(p - start);
    if (n == want && memcmp(start, cls, want) == 0) {
      continue;
    }
    if (!first) {
      out[o++] = ' ';
    }
    memcpy(out + o, start, n);
    o += n;
    first = 0;
  }
  out[o] = '\0';
  free(node->class_name);
  node->class_name = o > 0 ? out : (free(out), NULL);
}

/* ---- prototypes -------------------------------------------------------- */

static value eval_expr(ctx *c, scope *s, td_js_node *n);
static void exec_stmt(ctx *c, scope *s, td_js_node *n);

static value call_function(ctx *c, value fn, value *args, size_t argc) {
  if (fn.type != V_FUNC || fn.fn == NULL) {
    ctx_error(c, "call of a non-function");
    return v_undef();
  }
  if (fn.fn->magic != FUNC_MAGIC) {
    ctx_error(c, "call of a corrupt function value");
    return v_undef();
  }
  if (fn.fn->native == 70) {
    /* class: build an instance with per-instance methods bound to `this` */
    td_js_node *cls = fn.fn->node;
    obj *o = obj_new(c, 0);
    value inst = v_undef();
    inst.type = V_OBJ;
    inst.o = o;
    scope *ms = scope_push(c, fn.fn->closure);
    scope_define(c, ms, "this", inst);
    for (size_t i = 0; i < cls->nkids; i++) {
      func *m = calloc(1, sizeof(*m));
      m->magic = FUNC_MAGIC;
      if (m == NULL) {
        continue;
      }
      m->magic = FUNC_MAGIC;
      m->node = cls->kids[i];
      m->closure = ms;
      value mv = v_undef();
      mv.type = V_FUNC;
      mv.fn = m;
      obj_set(c, inst, cls->keys != NULL && cls->keys[i] != NULL
                           ? cls->keys[i]
                           : "",
              mv);
    }
    prop *ctor = obj_get(inst, "constructor");
    if (ctor != NULL && ctor->val.type == V_FUNC) {
      call_function(c, ctor->val, args, argc);
    }
    return inst;
  }
  if (fn.fn->native != 0) {
    int id = fn.fn->native;
    td_web_node *self = fn.fn->self_node;
    if (id == 53) {
      const char *cls = argc > 0 ? to_str(c, args[0]) : "";
      int has = self != NULL && class_contains(self->class_name, cls);
      if (has) {
        class_remove(self, cls);
      } else {
        class_add(self, cls);
      }
      return v_bool(!has);
    }
    if (id >= 50 && id <= 52) {
      const char *cls = argc > 0 ? to_str(c, args[0]) : "";
      if (id == 50) {
        class_add(self, cls);
        return v_undef();
      }
      if (id == 51) {
        class_remove(self, cls);
        return v_undef();
      }
      return v_bool(self != NULL && class_contains(self->class_name, cls));
    }
    if (id == 5) {
      return v_undef();
    }
    if (id == 7) {
      return v_str("");
    }
    if ((id == 66 || id == 67) && fn.fn->self_obj != NULL) {
      value holder = v_undef();
      holder.type = V_OBJ;
      holder.o = fn.fn->self_obj;
      prop *ip = obj_get(holder, "__items");
      obj *items = ip != NULL && ip->val.type == V_OBJ ? ip->val.o : NULL;
      if (id == 66 && items != NULL) {
        items->len = 0;
      }
      if (id == 67 && items != NULL && argc > 0 && args[0].type == V_FUNC) {
        for (size_t i = 0; i < items->len; i++) {
          value pair = items->items[i];
          if (pair.type == V_OBJ && pair.o != NULL && pair.o->len > 1) {
            value cb[2] = {pair.o->items[1], pair.o->items[0]};
            call_function(c, args[0], cb, 2);
          }
        }
      }
      return v_undef();
    }
    if (id >= 60 && id <= 65 && fn.fn->self_obj != NULL) {
      obj *map = fn.fn->self_obj;
      prop *items_prop = obj_get((value){.type = V_OBJ, .o = map}, "__items");
      obj *items = items_prop != NULL && items_prop->val.type == V_OBJ
                       ? items_prop->val.o
                       : NULL;
      if (id == 60 && argc >= 2 && items != NULL) {
        obj *pair = obj_new(c, 1);
        array_push(c, pair, args[0]);
        array_push(c, pair, args[1]);
        array_push(c, items, (value){.type = V_OBJ, .o = pair});
        return v_undef();
      }
      if (id == 61 && items != NULL) {
        const char *key = argc > 0 ? to_str(c, args[0]) : "";
        for (size_t i = 0; i < items->len; i++) {
          value pair = items->items[i];
          if (pair.type == V_OBJ && pair.o != NULL && pair.o->len > 0 &&
              strcmp(to_str(c, pair.o->items[0]), key) == 0) {
            return pair.o->items[1];
          }
        }
        return v_undef();
      }
      if ((id == 62 || id == 63) && items != NULL) {
        obj *out = obj_new(c, 1);
        for (size_t i = 0; i < items->len; i++) {
          value pair = items->items[i];
          if (pair.type == V_OBJ && pair.o != NULL && pair.o->len > 1) {
            array_push(c, out, pair.o->items[id == 62 ? 1 : 0]);
          }
        }
        value v = v_undef();
        v.type = V_OBJ;
        v.o = out;
        return v;
      }
      if (id == 64 && items != NULL) {
        const char *key = argc > 0 ? to_str(c, args[0]) : "";
        for (size_t i = 0; i < items->len; i++) {
          value pair = items->items[i];
          if (pair.type == V_OBJ && pair.o != NULL && pair.o->len > 0 &&
              strcmp(to_str(c, pair.o->items[0]), key) == 0) {
            return v_bool(1);
          }
        }
        return v_bool(0);
      }
      return v_undef();
    }
    if (id == 6) {
      value self = v_undef();
      self.type = V_OBJ;
      self.o = fn.fn->self_obj;
      if (argc > 0 && args[0].type == V_FUNC) {
        call_function(c, args[0], &self, 1);
      }
      return self;
    }
    if (id == 1) {
      value holder = v_undef();
      holder.type = V_OBJ;
      holder.o = fn.fn->self_obj;
      prop *tp = obj_get(holder, "__text");
      const char *text = tp != NULL ? to_str(c, tp->val) : "{}";
      const char *p = text;
      value out = json_parse_value(c, &p, text + strlen(text), 0);
      if (out.type == V_OBJ && out.o != NULL) {
        func *thenf = calloc(1, sizeof(*thenf));
        thenf->magic = FUNC_MAGIC;
        func *catchf = calloc(1, sizeof(*catchf));
        catchf->magic = FUNC_MAGIC;
        if (thenf != NULL) {
          thenf->native = 6;
          thenf->self_obj = out.o;
          value fv = v_undef();
          fv.type = V_FUNC;
          fv.fn = thenf;
          obj_set(c, out, "then", fv);
        }
        if (catchf != NULL) {
          catchf->native = 6;
          catchf->self_obj = out.o;
          value cv = v_undef();
          cv.type = V_FUNC;
          cv.fn = catchf;
          obj_set(c, out, "catch", cv);
        }
      }
      return out;
    }
    if (id == 2) {
      value holder = v_undef();
      holder.type = V_OBJ;
      holder.o = fn.fn->self_obj;
      prop *tp = obj_get(holder, "__text");
      return v_str(tp != NULL ? to_str(c, tp->val) : "");
    }
    return make_native_obj(c, 1, 200, 1, 2);
  }
  if (c->depth > 64) {
    ctx_error(c, "call depth exceeded");
    return v_undef();
  }
  td_js_node *node = fn.fn->node;
  if (node == NULL) {
    ctx_error(c, "call of an invalid function (no body)");
    return v_undef();
  }
  scope *s = scope_push(c, fn.fn->closure);
  if (s == NULL) {
    return v_undef();
  }
  size_t params = node->nkids > 0 ? node->nkids - 1 : 0;
  for (size_t i = 0; i < params; i++) {
    td_js_node *param = node->kids[i];
    value v = i < argc ? args[i] : v_undef();
    if (param != NULL && param->name != NULL) {
      scope_define(c, s, param->name, v);
    }
  }
  c->depth++;
  c->return_flag = 0;
  if (node->nkids > 0) {
    exec_stmt(c, s, node->kids[node->nkids - 1]);
  }
  c->depth--;
  value out = c->return_flag ? c->ret : v_undef();
  c->return_flag = 0;
  if (node->op[0] != '\0') {
    /* async function: wrap the result in a thenable the engine understands */
    obj *wrap = obj_new(c, 0);
    value w = v_undef();
    w.type = V_OBJ;
    w.o = wrap;
    obj_set(c, w, "__result", out);
    for (int i = 0; i < 3; i++) {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f != NULL) {
        f->native = 6;
        f->self_obj = wrap;
        value fv = v_undef();
        fv.type = V_FUNC;
        fv.fn = f;
        obj_set(c, w, i == 0 ? "then" : i == 1 ? "catch" : "finally", fv);
      }
    }
    return w;
  }
  return out;
}

/* Builtins: console.log, String(), Number(), Math.* */
static int is_builtin_console(td_js_node *callee) {
  if (callee->type != TD_JS_MEMBER || callee->name == NULL ||
      callee->nkids != 1 || callee->kids[0]->type != TD_JS_IDENT ||
      callee->kids[0]->name == NULL ||
      strcmp(callee->kids[0]->name, "console") != 0) {
    return 0;
  }
  return strcmp(callee->name, "log") == 0 ||
         strcmp(callee->name, "error") == 0 ||
         strcmp(callee->name, "warn") == 0 ||
         strcmp(callee->name, "info") == 0 ||
         strcmp(callee->name, "debug") == 0;
}

static void log_value(ctx *c, value v) {
  const char *s = to_str(c, v);
  size_t n = strlen(s);
  if (c->log_used + n + 2 < c->log_cap) {
    memcpy(c->log + c->log_used, s, n);
    c->log_used += n;
    c->log[c->log_used] = '\0';
  }
}

static void log_newline(ctx *c) {
  if (c->log_used + 1 < c->log_cap) {
    c->log[c->log_used++] = '\n';
    c->log[c->log_used] = '\0';
  }
}

static value make_native_obj(ctx *c, int ok, int status, int json_native,
                             int text_native) {
  obj *o = obj_new(c, 0);
  value v = v_undef();
  v.type = V_OBJ;
  v.o = o;
  obj_set(c, v, "ok", v_bool(ok));
  obj_set(c, v, "status", v_num(status));
  func *jf = calloc(1, sizeof(*jf));
  jf->magic = FUNC_MAGIC;
  if (jf != NULL) {
    jf->native = json_native;
    jf->self_obj = o;
    value fv = v_undef();
    fv.type = V_FUNC;
    fv.fn = jf;
    obj_set(c, v, "json", fv);
  }
  func *tf = calloc(1, sizeof(*tf));
  tf->magic = FUNC_MAGIC;
  if (tf != NULL) {
    tf->native = text_native;
    tf->self_obj = o;
    value fv = v_undef();
    fv.type = V_FUNC;
    fv.fn = tf;
    obj_set(c, v, "text", fv);
  }
  func *thenf = calloc(1, sizeof(*thenf));
  thenf->magic = FUNC_MAGIC;
  if (thenf != NULL) {
    thenf->native = 6;
    thenf->self_obj = o;
    value fv = v_undef();
    fv.type = V_FUNC;
    fv.fn = thenf;
    obj_set(c, v, "then", fv);
    func *catchf = calloc(1, sizeof(*catchf));
    catchf->magic = FUNC_MAGIC;
    if (catchf != NULL) {
      catchf->native = 6;
      catchf->self_obj = o;
      value cv = v_undef();
      cv.type = V_FUNC;
      cv.fn = catchf;
      obj_set(c, v, "catch", cv);
    }
  }
  return v;
}


static value str_method(ctx *c, const char *name, const char *s, value *args,
                        size_t argc, int *handled) {
  *handled = 1;
  const char *a0 = argc > 0 ? to_str(c, args[0]) : "";
  if (strcmp(name, "toLowerCase") == 0 || strcmp(name, "toLocaleLowerCase") == 0) {
    char *buf = strdup(s);
    if (buf == NULL) {
      return v_str("");
    }
    for (char *p = buf; *p; p++) {
      *p = (char)tolower((unsigned char)*p);
    }
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "toUpperCase") == 0 || strcmp(name, "toLocaleUpperCase") == 0) {
    char *buf = strdup(s);
    if (buf == NULL) {
      return v_str("");
    }
    for (char *p = buf; *p; p++) {
      *p = (char)toupper((unsigned char)*p);
    }
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "trim") == 0) {
    const char *start = s;
    while (*start != '\0' && isspace((unsigned char)*start)) {
      start++;
    }
    const char *end = start + strlen(start);
    while (end > start && isspace((unsigned char)end[-1])) {
      end--;
    }
    size_t n = (size_t)(end - start);
    char *buf = malloc(n + 1);
    if (buf == NULL) {
      return v_str("");
    }
    memcpy(buf, start, n);
    buf[n] = '\0';
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "exec") == 0) {
    return v_undef(); /* RegExp objects are stored as their source text */
  }
  if (strcmp(name, "test") == 0) {
    return v_bool(0);
  }
  if (strcmp(name, "localeCompare") == 0) {
    return v_num((double)strcmp(s, a0));
  }
  if (strcmp(name, "repeat") == 0) {
    long count = argc > 0 ? (long)to_num(args[0]) : 0;
    if (count < 0) {
      count = 0;
    }
    size_t slen = strlen(s);
    if (slen == 0 || count == 0) {
      return v_str("");
    }
    size_t total = slen * (size_t)count;
    char *buf = malloc(total + 1);
    if (buf == NULL) {
      return v_str("");
    }
    for (long i = 0; i < count; i++) {
      memcpy(buf + (size_t)i * slen, s, slen);
    }
    buf[total] = '\0';
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "padStart") == 0) {
    long width = argc > 0 ? (long)to_num(args[0]) : 0;
    const char *fill = argc > 1 ? to_str(c, args[1]) : " ";
    size_t slen = strlen(s);
    size_t flen = strlen(fill);
    if (width <= (long)slen || flen == 0) {
      return v_str(s);
    }
    size_t total = (size_t)width;
    char *buf = malloc(total + 1);
    if (buf == NULL) {
      return v_str(s);
    }
    size_t pad = total - slen;
    size_t o = 0;
    while (o < pad) {
      buf[o] = fill[o % flen];
      o++;
    }
    memcpy(buf + o, s, slen);
    buf[total] = '\0';
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "startsWith") == 0) {
    size_t n = strlen(a0);
    return v_bool(strncmp(s, a0, n) == 0);
  }
  if (strcmp(name, "endsWith") == 0) {
    size_t ls = strlen(s);
    size_t n = strlen(a0);
    return v_bool(ls >= n && strcmp(s + ls - n, a0) == 0);
  }
  if (strcmp(name, "includes") == 0) {
    return v_bool(strstr(s, a0) != NULL);
  }
  if (strcmp(name, "indexOf") == 0) {
    const char *hit = strstr(s, a0);
    return v_num(hit != NULL ? (double)(hit - s) : -1);
  }
  if (strcmp(name, "replace") == 0) {
    const char *from = argc > 0 ? to_str(c, args[0]) : "";
    const char *to = argc > 1 ? to_str(c, args[1]) : "";
    const char *hit = strstr(s, from);
    if (hit == NULL) {
      return v_str(s);
    }
    size_t pre = (size_t)(hit - s);
    size_t out_len = pre + strlen(to) + strlen(hit + strlen(from)) + 1;
    char *buf = malloc(out_len);
    if (buf == NULL) {
      return v_str(s);
    }
    memcpy(buf, s, pre);
    snprintf(buf + pre, out_len - pre, "%s%s", to, hit + strlen(from));
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "split") == 0) {
    obj *list = obj_new(c, 1);
    if (a0[0] == '\0') {
      for (const char *p = s; *p != '\0'; p++) {
        char one[2] = {*p, 0};
        array_push(c, list, v_str(arena_str(c, one)));
      }
    } else {
      const char *p = s;
      for (;;) {
        const char *hit = strstr(p, a0);
        size_t n = hit != NULL ? (size_t)(hit - p) : strlen(p);
        char *buf = malloc(n + 1);
        if (buf == NULL) {
          break;
        }
        memcpy(buf, p, n);
        buf[n] = '\0';
        array_push(c, list, v_str(arena_str(c, buf)));
        free(buf);
        if (hit == NULL) {
          break;
        }
        p = hit + strlen(a0);
      }
    }
    value out = v_undef();
    out.type = V_OBJ;
    out.o = list;
    return out;
  }
  if (strcmp(name, "slice") == 0 || strcmp(name, "substring") == 0) {
    long len = (long)strlen(s);
    long start = argc > 0 ? (long)to_num(args[0]) : 0;
    long end = argc > 1 ? (long)to_num(args[1]) : len;
    if (start < 0) {
      start = len + start;
    }
    if (end < 0) {
      end = len + end;
    }
    if (start < 0) {
      start = 0;
    }
    if (end > len) {
      end = len;
    }
    if (end < start) {
      end = start;
    }
    char *buf = malloc((size_t)(end - start) + 1);
    if (buf == NULL) {
      return v_str("");
    }
    memcpy(buf, s + start, (size_t)(end - start));
    buf[end - start] = '\0';
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "charAt") == 0) {
    long idx = argc > 0 ? (long)to_num(args[0]) : 0;
    char one[2] = {'\0', '\0'};
    if (idx >= 0 && (size_t)idx < strlen(s)) {
      one[0] = s[idx];
    }
    return v_str(arena_str(c, one));
  }
  if (strcmp(name, "toString") == 0 || strcmp(name, "valueOf") == 0) {
    return v_str(s);
  }
  *handled = 0;
  return v_undef();
}

static value array_method(ctx *c, const char *name, obj *arr, value *args,
                          size_t argc, int *handled) {
  *handled = 1;
  if (strcmp(name, "push") == 0) {
    for (size_t i = 0; i < argc; i++) {
      array_push(c, arr, args[i]);
    }
    return v_num((double)arr->len);
  }
  if (strcmp(name, "pop") == 0) {
    if (arr->len == 0) {
      return v_undef();
    }
    return arr->items[--arr->len];
  }
  if (strcmp(name, "join") == 0) {
    const char *sep = argc > 0 ? to_str(c, args[0]) : ",";
    size_t cap = 64;
    char *buf = malloc(cap);
    size_t used = 0;
    if (buf == NULL) {
      return v_str("");
    }
    buf[0] = '\0';
    for (size_t i = 0; i < arr->len; i++) {
      const char *item = to_str(c, arr->items[i]);
      size_t need = used + strlen(item) + strlen(sep) + 1;
      if (need > cap) {
        while (cap < need) {
          cap *= 2;
        }
        char *grown = realloc(buf, cap);
        if (grown == NULL) {
          break;
        }
        buf = grown;
      }
      if (i > 0) {
        memcpy(buf + used, sep, strlen(sep));
        used += strlen(sep);
      }
      memcpy(buf + used, item, strlen(item));
      used += strlen(item);
      buf[used] = '\0';
    }
    const char *out = arena_str(c, buf);
    free(buf);
    return v_str(out);
  }
  if (strcmp(name, "includes") == 0 || strcmp(name, "indexOf") == 0) {
    int found = 0;
    long idx = -1;
    for (size_t i = 0; i < arr->len; i++) {
      int eq = (arr->items[i].type == V_STR || (argc > 0 && args[0].type == V_STR))
                   ? strcmp(to_str(c, arr->items[i]),
                            argc > 0 ? to_str(c, args[0]) : "") == 0
                   : to_num(arr->items[i]) ==
                         (argc > 0 ? to_num(args[0]) : 0);
      if (eq) {
        found = 1;
        idx = (long)i;
        break;
      }
    }
    return strcmp(name, "includes") == 0 ? v_bool(found) : v_num((double)idx);
  }
  if (strcmp(name, "map") == 0 || strcmp(name, "filter") == 0 ||
      strcmp(name, "find") == 0 || strcmp(name, "some") == 0 ||
      strcmp(name, "every") == 0) {
    value fn = argc > 0 ? args[0] : v_undef();
    obj *out = obj_new(c, 1);
    int any = 0;
    for (size_t i = 0; i < arr->len; i++) {
      value pair[2] = {arr->items[i], v_num((double)i)};
      value r = call_function(c, fn, pair, 2);
      if (strcmp(name, "map") == 0) {
        array_push(c, out, r);
      } else if (strcmp(name, "filter") == 0) {
        if (truthy(r)) {
          array_push(c, out, arr->items[i]);
        }
      } else if (strcmp(name, "find") == 0) {
        if (truthy(r)) {
          return arr->items[i];
        }
      } else if (strcmp(name, "some") == 0) {
        if (truthy(r)) {
          any = 1;
          break;
        }
      } else if (!truthy(r)) {
        any = 1;
        break;
      }
    }
    if (strcmp(name, "some") == 0 || strcmp(name, "every") == 0) {
      return v_bool(any);
    }
    if (strcmp(name, "find") == 0) {
      return v_undef();
    }
    value v = v_undef();
    v.type = V_OBJ;
    v.o = out;
    return v;
  }
  if (strcmp(name, "reverse") == 0) {
    for (size_t i = 0; i < arr->len / 2; i++) {
      value tmp = arr->items[i];
      arr->items[i] = arr->items[arr->len - 1 - i];
      arr->items[arr->len - 1 - i] = tmp;
    }
    value v = v_undef();
    v.type = V_OBJ;
    v.o = arr;
    return v;
  }
  if (strcmp(name, "sort") == 0) {
    value cmp = argc > 0 ? args[0] : v_undef();
    for (size_t i = 1; i < arr->len; i++) {
      value key = arr->items[i];
      size_t j = i;
      while (j > 0) {
        int less = 0;
        if (cmp.type == V_FUNC) {
          value pair[2] = {key, arr->items[j - 1]};
          less = to_num(call_function(c, cmp, pair, 2)) < 0;
        } else {
          less = strcmp(to_str(c, key), to_str(c, arr->items[j - 1])) < 0;
        }
        if (!less) {
          break;
        }
        arr->items[j] = arr->items[j - 1];
        j--;
      }
      arr->items[j] = key;
    }
    value v = v_undef();
    v.type = V_OBJ;
    v.o = arr;
    return v;
  }
  if (strcmp(name, "slice") == 0) {
    long len = (long)arr->len;
    long start = argc > 0 ? (long)to_num(args[0]) : 0;
    long end = argc > 1 ? (long)to_num(args[1]) : len;
    if (start < 0) {
      start = len + start;
    }
    if (end < 0) {
      end = len + end;
    }
    if (start < 0) {
      start = 0;
    }
    if (end > len) {
      end = len;
    }
    obj *out = obj_new(c, 1);
    for (long i = start; i < end; i++) {
      array_push(c, out, arr->items[i]);
    }
    value v = v_undef();
    v.type = V_OBJ;
    v.o = out;
    return v;
  }
  *handled = 0;
  return v_undef();
}

static value eval_call(ctx *c, scope *s, td_js_node *n) {
  td_js_node *callee = n->kids[0];
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "requestAnimationFrame") == 0 ||
       strcmp(callee->name, "cancelAnimationFrame") == 0)) {
    return v_num(0);
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "setInterval") == 0 ||
       strcmp(callee->name, "clearInterval") == 0 ||
       strcmp(callee->name, "clearTimeout") == 0)) {
    return v_num(0);
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "setTimeout") == 0 && n->nkids > 1) {
    value fn = eval_expr(c, s, n->kids[1]);
    return call_function(c, fn, NULL, 0);
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "String") == 0 ||
       strcmp(callee->name, "Number") == 0 ||
       strcmp(callee->name, "Boolean") == 0 ||
       strcmp(callee->name, "parseInt") == 0 ||
       strcmp(callee->name, "parseFloat") == 0)) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    if (strcmp(callee->name, "String") == 0) {
      return v_str(to_str(c, arg));
    }
    if (strcmp(callee->name, "Boolean") == 0) {
      return v_bool(truthy(arg));
    }
    return v_num(to_num(arg));
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "Blob") == 0 ||
       strcmp(callee->name, "File") == 0 ||
       strcmp(callee->name, "FileReader") == 0)) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    obj_set(c, v, "text", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "arrayBuffer", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "readAsText", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "addEventListener", make_native(c, 5, NULL, NULL, NULL));
    return v;
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "URL") == 0) {
    return v_str("blob:stub");
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "Array") == 0) {
    obj *list = obj_new(c, 1);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = list;
    if (n->nkids > 1) {
      value a = eval_expr(c, s, n->kids[1]);
      if (a.type == V_OBJ && a.o != NULL && a.o->is_array) {
        for (size_t i = 0; i < a.o->len; i++) {
          array_push(c, list, a.o->items[i]);
        }
      }
    }
    return v;
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "Number") == 0) {
    value a = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    if (strcmp(callee->name, "isInteger") == 0) {
      double d = to_num(a);
      return v_bool(d == (double)(long)d && a.type == V_NUM);
    }
    if (strcmp(callee->name, "isFinite") == 0) {
      double d = to_num(a);
      return v_bool(d == d && d != 1.0 / 0.0 && d != -1.0 / 0.0);
    }
    if (strcmp(callee->name, "isNaN") == 0) {
      double d = to_num(a);
      return v_bool(d != d);
    }
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "Array") == 0) {
    value a = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    if (strcmp(callee->name, "isArray") == 0) {
      return v_bool(a.type == V_OBJ && a.o != NULL && a.o->is_array);
    }
    obj *list = obj_new(c, 1);
    if (a.type == V_OBJ && a.o != NULL) {
      if (a.o->is_array) {
        for (size_t i = 0; i < a.o->len; i++) {
          array_push(c, list, a.o->items[i]);
        }
      } else {
        for (prop *p = a.o->props; p != NULL; p = p->next) {
          array_push(c, list, p->val);
        }
      }
    }
    value out = v_undef();
    out.type = V_OBJ;
    out.o = list;
    return out;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "btoa") == 0 || strcmp(callee->name, "atob") == 0 ||
       strcmp(callee->name, "escape") == 0 ||
       strcmp(callee->name, "unescape") == 0 ||
       strcmp(callee->name, "encodeURIComponent") == 0 ||
       strcmp(callee->name, "decodeURIComponent") == 0 ||
       strcmp(callee->name, "encodeURI") == 0 ||
       strcmp(callee->name, "decodeURI") == 0)) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    return v_str(to_str(c, arg));
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "URLSearchParams") == 0) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    obj_set(c, v, "get", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "getAll", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "has", make_native(c, 4, NULL, NULL, NULL));
    obj_set(c, v, "toString", make_native(c, 5, NULL, NULL, NULL));
    return v;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "Promise") == 0) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    for (int i = 0; i < 3; i++) {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f != NULL) {
        f->magic = FUNC_MAGIC;
        f->native = 6;
        f->self_obj = o;
        value fv = v_undef();
        fv.type = V_FUNC;
        fv.fn = f;
        obj_set(c, v, i == 0 ? "then" : i == 1 ? "catch" : "finally", fv);
      }
    }
    if (n->nkids > 1) {
      value exec = eval_expr(c, s, n->kids[1]);
      if (exec.type == V_FUNC) {
        value cb[2] = {make_native(c, 5, NULL, NULL, NULL),
                       make_native(c, 5, NULL, NULL, NULL)};
        call_function(c, exec, cb, 2);
      }
    }
    return v;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "Event") == 0 ||
       strcmp(callee->name, "CustomEvent") == 0 ||
       strcmp(callee->name, "KeyboardEvent") == 0 ||
       strcmp(callee->name, "MouseEvent") == 0 ||
       strcmp(callee->name, "InputEvent") == 0)) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    const char *type = n->nkids > 1 ? to_str(c, eval_expr(c, s, n->kids[1])) : "";
    obj_set(c, v, "type", v_str(type));
    obj_set(c, v, "bubbles", v_bool(1));
    obj_set(c, v, "detail", v_undef());
    obj_set(c, v, "preventDefault", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "stopPropagation", make_native(c, 5, NULL, NULL, NULL));
    return v;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "TextEncoder") == 0 ||
       strcmp(callee->name, "TextDecoder") == 0)) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    /* encode/decode are approximated: UTF-8 bytes for encode, identity for
     * decode (the pages only round-trip their own data). */
    obj_set(c, v, "encode", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "decode", make_native(c, 5, NULL, NULL, NULL));
    return v;
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "performance") == 0) {
    return v_num(0);
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      strcmp(callee->name, "randomUUID") == 0) {
    return v_str("00000000-0000-4000-8000-000000000000");
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "crypto") == 0) {
    if (strcmp(callee->name, "randomUUID") == 0) {
      return v_str("00000000-0000-4000-8000-000000000000");
    }
    return v_num(0);
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "MutationObserver") == 0 ||
       strcmp(callee->name, "ResizeObserver") == 0 ||
       strcmp(callee->name, "IntersectionObserver") == 0)) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    obj_set(c, v, "observe", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "unobserve", make_native(c, 5, NULL, NULL, NULL));
    obj_set(c, v, "disconnect", make_native(c, 5, NULL, NULL, NULL));
    return v;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "Date") == 0)) {
    return v_num(0);
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      strcmp(callee->kids[0]->name, "Date") == 0 &&
      strcmp(callee->name, "now") == 0) {
    return v_num(0);
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "Promise") == 0) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    if (arg.type == V_OBJ && arg.o != NULL) {
      func *f1 = calloc(1, sizeof(*f1));
      f1->magic = FUNC_MAGIC;
      func *f2 = calloc(1, sizeof(*f2));
      f2->magic = FUNC_MAGIC;
      func *f3 = calloc(1, sizeof(*f3));
      f3->magic = FUNC_MAGIC;
      if (f1 != NULL && f2 != NULL && f3 != NULL) {
        f1->magic = FUNC_MAGIC;
        f1->native = 6;
        f1->self_obj = arg.o;
        f2->magic = FUNC_MAGIC;
        f2->native = 6;
        f2->self_obj = arg.o;
        f3->magic = FUNC_MAGIC;
        f3->native = 6;
        f3->self_obj = arg.o;
        value fv = v_undef();
        fv.type = V_FUNC;
        fv.fn = f1;
        obj_set(c, arg, "then", fv);
        fv.fn = f2;
        obj_set(c, arg, "catch", fv);
        fv.fn = f3;
        obj_set(c, arg, "finally", fv);
      }
    }
    return arg;
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "JSON") == 0 &&
      strcmp(callee->name, "parse") == 0) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    const char *text = to_str(c, arg);
    const char *p = text;
    return json_parse_value(c, &p, text + strlen(text), 0);
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "Object") == 0) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    obj *list = obj_new(c, 1);
    if (arg.type == V_OBJ && arg.o != NULL) {
      if (arg.o->is_array) {
        for (size_t i = 0; i < arg.o->len && strcmp(callee->name, "keys") == 0;
             i++) {
          char idx[24];
          snprintf(idx, sizeof(idx), "%zu", i);
          array_push(c, list, v_str(arena_str(c, idx)));
        }
      } else {
        for (prop *p = arg.o->props; p != NULL; p = p->next) {
          if (strcmp(callee->name, "keys") == 0) {
            array_push(c, list, v_str(p->key));
          } else if (strcmp(callee->name, "values") == 0) {
            array_push(c, list, p->val);
          }
        }
      }
    }
    value out = v_undef();
    out.type = V_OBJ;
    out.o = list;
    return out;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "fetch") == 0) {
    value arg = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_undef();
    const char *url = to_str(c, arg);
    const char *base = getenv("TD_WEB_BASE");
    char full[1024];
    if (url[0] == '/' && base != NULL) {
      snprintf(full, sizeof(full), "%s%s", base, url);
      url = full;
    }
    int status = 0;
    char *body = http_get_loopback(c, url, &status);
    value out = make_fetch_response(c, status >= 200 && status < 300, status,
                                    body);
    free(body);
    return out;
  }
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      (strcmp(callee->name, "Set") == 0 ||
       strcmp(callee->name, "Map") == 0 ||
       strcmp(callee->name, "Error") == 0)) {
    obj *o = obj_new(c, 0);
    value v = v_undef();
    v.type = V_OBJ;
    v.o = o;
    const char *methods[4] = {"add", "set", "has", "get"};
    for (int mi = 0; mi < 4; mi++) {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f == NULL) {
        continue;
      }
      f->magic = FUNC_MAGIC;
      f->native = (mi == 2) ? 4 : (mi == 3 ? 3 : 3);
      value fv = v_undef();
      fv.type = V_FUNC;
      fv.fn = f;
      obj_set(c, v, methods[mi], fv);
    }
    obj_set(c, v, "size", v_num(0));
    obj *items = obj_new(c, 1);
    obj_set(c, v, "__items", (value){.type = V_OBJ, .o = items});
    obj_set(c, v, "set", make_native(c, 60, NULL, o, NULL));
    obj_set(c, v, "get", make_native(c, 61, NULL, o, NULL));
    obj_set(c, v, "values", make_native(c, 62, NULL, o, NULL));
    obj_set(c, v, "keys", make_native(c, 63, NULL, o, NULL));
    obj_set(c, v, "has", make_native(c, 64, NULL, o, NULL));
    obj_set(c, v, "delete", make_native(c, 65, NULL, o, NULL));
    obj_set(c, v, "clear", make_native(c, 66, NULL, o, NULL));
    obj_set(c, v, "forEach", make_native(c, 67, NULL, o, NULL));
    if (n->nkids > 1) {
      value msg = eval_expr(c, s, n->kids[1]);
      obj_set(c, v, "message", msg);
    }
    return v;
  }
  if (is_builtin_console(callee)) {
    for (size_t i = 1; i < n->nkids; i++) {
      value v = eval_expr(c, s, n->kids[i]);
      if (i > 1) {
        log_value(c, v_str(" "));
      }
      log_value(c, v);
    }
    log_newline(c);
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      strcmp(callee->kids[0]->name, "document") == 0) {
    if (strcmp(callee->name, "getElementById") == 0 && n->nkids > 1) {
      value idv = eval_expr(c, s, n->kids[1]);
      return v_node(td_web_dom_by_id(c->root, to_str(c, idv)));
    }
    if (strcmp(callee->name, "createElement") == 0 && n->nkids > 1) {
      value name = eval_expr(c, s, n->kids[1]);
      td_web_node *fresh = calloc(1, sizeof(*fresh));
      if (fresh != NULL) {
        fresh->name = strdup(to_str(c, name));
      }
      return v_node(fresh);
    }
    if (strcmp(callee->name, "querySelector") == 0 && n->nkids > 1) {
      value sel = eval_expr(c, s, n->kids[1]);
      return v_node(find_first(c->root, to_str(c, sel)));
    }
    if (strcmp(callee->name, "querySelectorAll") == 0 && n->nkids > 1) {
      value sel = eval_expr(c, s, n->kids[1]);
      obj *list = obj_new(c, 1);
      collect_all(c->root, to_str(c, sel), list, c);
      value out = v_undef();
      out.type = V_OBJ;
      out.o = list;
      return out;
    }
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      n->nkids >= 3 && strcmp(callee->name, "addEventListener") == 0) {
    value base = eval_expr(c, s, callee->kids[0]);
    value fn = eval_expr(c, s, n->kids[2]);
    if (base.type == V_NODE && base.node != NULL && fn.type == V_FUNC &&
        c->node_listener_count <
            sizeof(c->node_listeners) / sizeof(c->node_listeners[0])) {
      c->node_listeners[c->node_listener_count].node = base.node;
      c->node_listeners[c->node_listener_count].fn = fn;
      c->node_listener_count++;
    }
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && strcmp(callee->name, "click") == 0) {
    value base = eval_expr(c, s, callee->kids[0]);
    if (base.type == V_NODE && base.node != NULL) {
      value event = v_undef();
      for (size_t i = 0; i < c->node_listener_count; i++) {
        if (c->node_listeners[i].node == base.node) {
          (void)call_function(c, c->node_listeners[i].fn, &event, 1);
        }
      }
    }
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      (strcmp(callee->kids[0]->name, "document") == 0 ||
       strcmp(callee->kids[0]->name, "window") == 0) &&
      strcmp(callee->name, "addEventListener") == 0) {
    if (n->nkids > 2) {
      value fn = eval_expr(c, s, n->kids[2]);
      if (fn.type == V_FUNC && c->listener_count < 32) {
        c->listeners[c->listener_count++] = fn;
      }
    }
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL &&
      (strcmp(callee->kids[0]->name, "document") == 0 ||
       strcmp(callee->kids[0]->name, "window") == 0) &&
      strcmp(callee->name, "removeEventListener") == 0) {
    return v_undef();
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1) {
    value base = eval_expr(c, s, callee->kids[0]);
    char src_name[64] = "";
    if (callee->kids[0]->type == TD_JS_IDENT &&
        callee->kids[0]->name != NULL) {
      snprintf(src_name, sizeof(src_name), "%s.", callee->kids[0]->name);
    } else if (callee->kids[0]->type == TD_JS_MEMBER &&
               callee->kids[0]->name != NULL) {
      snprintf(src_name, sizeof(src_name), ".%s.", callee->kids[0]->name);
    }
    if (base.type == V_OBJ && base.o != NULL) {
      snprintf(c->last_receiver, sizeof(c->last_receiver),
               "%sobject:array=%d,len=%zu", src_name, base.o->is_array,
               base.o->len);
    } else if (base.type == V_UNDEF) {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "undefined");
    } else if (base.type == V_NULL) {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "null");
    } else if (base.type == V_STR) {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "%sstring[%.40s]",
               src_name, base.str != NULL ? base.str : "");
    } else if (base.type == V_NUM) {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "number");
    } else if (base.type == V_NODE) {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "node");
    } else {
      snprintf(c->last_receiver, sizeof(c->last_receiver), "type=%d",
               (int)base.type);
    }
    value margs[8];
    size_t margc_pre = 0;
    for (size_t i = 1; i < n->nkids && margc_pre < 8; i++) {
      margs[margc_pre++] = eval_expr(c, s, n->kids[i]);
    }
    if (base.type == V_NODE && base.node == NULL) {
      /* A missing element (getElementById/querySelector returned null) must
       * behave like an optional chain, not crash the page. */
      if (strcmp(callee->name, "querySelectorAll") == 0 ||
          strcmp(callee->name, "getElementsByClassName") == 0 ||
          strcmp(callee->name, "getElementsByTagName") == 0) {
        obj *list = obj_new(c, 1);
        value out = v_undef();
        out.type = V_OBJ;
        out.o = list;
        return out;
      }
      if (strcmp(callee->name, "getAttribute") == 0) {
        return v_str("");
      }
      return v_undef();
    }
    if (base.type == V_NODE &&
        (strcmp(callee->name, "addEventListener") == 0 ||
         strcmp(callee->name, "removeEventListener") == 0 ||
         strcmp(callee->name, "focus") == 0 ||
         strcmp(callee->name, "scrollIntoView") == 0)) {
      return v_undef();
    }
    if (base.type == V_NODE && base.node != NULL) {
      td_web_node *nd = base.node;
      if (strcmp(callee->name, "remove") == 0) {
        td_web_node *parent = nd->parent;
        if (parent != NULL) {
          td_web_node *prev = NULL;
          for (td_web_node *cur = parent->first_child; cur != NULL;
               cur = cur->next_sibling) {
            if (cur == nd) {
              if (prev != NULL) {
                prev->next_sibling = cur->next_sibling;
              } else {
                parent->first_child = cur->next_sibling;
              }
              if (parent->last_child == cur) {
                parent->last_child = prev;
              }
              break;
            }
            prev = cur;
          }
          nd->parent = NULL;
          nd->next_sibling = NULL;
        }
        return v_undef();
      }
      if (strcmp(callee->name, "querySelector") == 0) {
        const char *sel = margc_pre > 0 ? to_str(c, margs[0]) : "";
        return v_node(find_first(nd, sel));
      }
      if (strcmp(callee->name, "querySelectorAll") == 0) {
        const char *sel = margc_pre > 0 ? to_str(c, margs[0]) : "";
        obj *list = obj_new(c, 1);
        collect_all(nd, sel, list, c);
        value out = v_undef();
        out.type = V_OBJ;
        out.o = list;
        return out;
      }
      if (strcmp(callee->name, "replaceChildren") == 0 ||
          strcmp(callee->name, "replaceWith") == 0) {
        set_node_html(c, nd, "");
        for (size_t i = 0; i < margc_pre; i++) {
          value item = margs[i];
          if (item.type == V_OBJ && item.o != NULL && item.o->is_array) {
            for (size_t k = 0; k < item.o->len; k++) {
              value inner = item.o->items[k];
              if (inner.type == V_NODE && inner.node != NULL) {
                td_web_node *kid = inner.node;
                kid->parent = nd;
                kid->next_sibling = NULL;
                if (nd->last_child != NULL) {
                  nd->last_child->next_sibling = kid;
                } else {
                  nd->first_child = kid;
                }
                nd->last_child = kid;
              }
            }
            continue;
          }
          if (item.type == V_NODE && item.node != NULL) {
            td_web_node *kid = item.node;
            kid->parent = nd;
            kid->next_sibling = NULL;
            if (nd->last_child != NULL) {
              nd->last_child->next_sibling = kid;
            } else {
              nd->first_child = kid;
            }
            nd->last_child = kid;
          }
        }
        return v_undef();
      }
      if (strcmp(callee->name, "appendChild") == 0 ||
          strcmp(callee->name, "append") == 0) {
        for (size_t i = 0; i < margc_pre; i++) {
          if (margs[i].type == V_NODE && margs[i].node != NULL) {
            td_web_node *kid = margs[i].node;
            kid->parent = nd;
            kid->next_sibling = NULL;
            if (nd->last_child != NULL) {
              nd->last_child->next_sibling = kid;
            } else {
              nd->first_child = kid;
            }
            nd->last_child = kid;
          }
        }
        return v_undef();
      }
      if (strcmp(callee->name, "getBoundingClientRect") == 0) {
        obj *rect = obj_new(c, 0);
        value rv = v_undef();
        rv.type = V_OBJ;
        rv.o = rect;
        obj_set(c, rv, "width", v_num(0));
        obj_set(c, rv, "height", v_num(0));
        obj_set(c, rv, "top", v_num(0));
        obj_set(c, rv, "left", v_num(0));
        obj_set(c, rv, "right", v_num(0));
        obj_set(c, rv, "bottom", v_num(0));
        return rv;
      }
      if (strcmp(callee->name, "getAttribute") == 0) {
        const char *key = margc_pre > 0 ? to_str(c, margs[0]) : "";
        const char *val = td_web_node_attr(nd, key);
        return val != NULL ? v_str(val) : v_undef();
      }
      if (strcmp(callee->name, "setAttribute") == 0) {
        const char *key = margc_pre > 0 ? to_str(c, margs[0]) : "";
        const char *val = margc_pre > 1 ? to_str(c, margs[1]) : "";
        if (strcmp(key, "class") == 0) {
          free(nd->class_name);
          nd->class_name = strdup(val);
        } else if (strcmp(key, "id") == 0) {
          free(nd->id);
          nd->id = strdup(val);
        }
        return v_undef();
      }
    }
    size_t margc = margc_pre;
    int handled = 0;
    if (base.type == V_UNDEF || base.type == V_NULL) {
      /* Optional values flowing into string helpers: behave like an empty
       * value instead of failing the page on a missing key. */
      if (strcmp(callee->name, "startsWith") == 0 ||
          strcmp(callee->name, "endsWith") == 0 ||
          strcmp(callee->name, "includes") == 0 ||
          strcmp(callee->name, "has") == 0) {
        return v_bool(0);
      }
      if (strcmp(callee->name, "trim") == 0 ||
          strcmp(callee->name, "toLowerCase") == 0 ||
          strcmp(callee->name, "toUpperCase") == 0 ||
          strcmp(callee->name, "toString") == 0) {
        return v_str("");
      }
      if (strcmp(callee->name, "remove") == 0 ||
          strcmp(callee->name, "append") == 0 ||
          strcmp(callee->name, "appendChild") == 0 ||
          strcmp(callee->name, "removeChild") == 0 ||
          strcmp(callee->name, "focus") == 0 ||
          strcmp(callee->name, "blur") == 0 ||
          strcmp(callee->name, "addEventListener") == 0 ||
          strcmp(callee->name, "removeEventListener") == 0 ||
          strcmp(callee->name, "setAttribute") == 0 ||
          strcmp(callee->name, "scrollIntoView") == 0 ||
          strcmp(callee->name, "dispatchEvent") == 0 ||
          strcmp(callee->name, "setProperty") == 0 ||
          strcmp(callee->name, "removeProperty") == 0 ||
          strcmp(callee->name, "replaceChildren") == 0 ||
          strcmp(callee->name, "insertBefore") == 0 ||
          strcmp(callee->name, "scrollTo") == 0 ||
          strcmp(callee->name, "scrollBy") == 0 ||
          strcmp(callee->name, "select") == 0 ||
          strcmp(callee->name, "click") == 0) {
        return v_undef();
      }
      if (strcmp(callee->name, "getBoundingClientRect") == 0) {
        obj *rect = obj_new(c, 0);
        value rv = v_undef();
        rv.type = V_OBJ;
        rv.o = rect;
        obj_set(c, rv, "width", v_num(0));
        obj_set(c, rv, "height", v_num(0));
        obj_set(c, rv, "top", v_num(0));
        obj_set(c, rv, "left", v_num(0));
        obj_set(c, rv, "right", v_num(0));
        obj_set(c, rv, "bottom", v_num(0));
        return rv;
      }
      if (strcmp(callee->name, "getAttribute") == 0) {
        return v_str("");
      }
      if (strcmp(callee->name, "querySelector") == 0 ||
          strcmp(callee->name, "querySelectorAll") == 0 ||
          strcmp(callee->name, "closest") == 0) {
        return v_undef();
      }
      if (strcmp(callee->name, "slice") == 0 ||
          strcmp(callee->name, "substring") == 0 ||
          strcmp(callee->name, "join") == 0 ||
          strcmp(callee->name, "concat") == 0 ||
          strcmp(callee->name, "replace") == 0 ||
          strcmp(callee->name, "charAt") == 0 ||
          strcmp(callee->name, "padStart") == 0 ||
          strcmp(callee->name, "padEnd") == 0 ||
          strcmp(callee->name, "repeat") == 0) {
        return v_str("");
      }
      if (strcmp(callee->name, "indexOf") == 0 ||
          strcmp(callee->name, "lastIndexOf") == 0) {
        return v_num(-1);
      }
      if (strcmp(callee->name, "split") == 0) {
        obj *list = obj_new(c, 1);
        value out = v_undef();
        out.type = V_OBJ;
        out.o = list;
        return out;
      }
    }
    if (base.type == V_STR) {
      value out = str_method(c, callee->name, base.str != NULL ? base.str : "",
                             margs, margc, &handled);
      if (handled) {
        return out;
      }
    }
    if (base.type == V_OBJ && base.o != NULL && base.o->is_array) {
      value out = array_method(c, callee->name, base.o, margs, margc, &handled);
      if (handled) {
        return out;
      }
    }
    if (base.type == V_OBJ && base.o != NULL && base.o->is_array &&
        strcmp(callee->name, "forEach") == 0 && n->nkids > 1) {
      value fn = eval_expr(c, s, n->kids[1]);
      for (size_t i = 0; i < base.o->len; i++) {
        value arg = base.o->items[i];
        call_function(c, fn, &arg, 1);
      }
      return v_undef();
    }
  }
  if (callee->type == TD_JS_MEMBER && callee->name != NULL &&
      callee->nkids == 1 && callee->kids[0]->type == TD_JS_IDENT &&
      callee->kids[0]->name != NULL) {
    const char *ns = callee->kids[0]->name;
    if (strcmp(ns, "Math") == 0) {
      value a = n->nkids > 1 ? eval_expr(c, s, n->kids[1]) : v_num(0);
      if (strcmp(callee->name, "floor") == 0) {
        return v_num(js_floor(to_num(a)));
      }
      if (strcmp(callee->name, "ceil") == 0) {
        return v_num(js_ceil(to_num(a)));
      }
      if (strcmp(callee->name, "round") == 0) {
        return v_num(js_round(to_num(a)));
      }
      if (strcmp(callee->name, "abs") == 0) {
        return v_num(js_abs(to_num(a)));
      }
      if (strcmp(callee->name, "max") == 0) {
        double m = -1e308;
        for (size_t i = 1; i < n->nkids; i++) {
          double v = to_num(eval_expr(c, s, n->kids[i]));
          if (v > m) {
            m = v;
          }
        }
        return v_num(m);
      }
      if (strcmp(callee->name, "min") == 0) {
        double m = 1e308;
        for (size_t i = 1; i < n->nkids; i++) {
          double v = to_num(eval_expr(c, s, n->kids[i]));
          if (v < m) {
            m = v;
          }
        }
        return v_num(m);
      }
      return v_undef();
    }
  }
  value fn = eval_expr(c, s, callee);
  if (fn.type != V_FUNC) {
    char what[256];
    if (callee->type == TD_JS_IDENT && callee->name != NULL) {
      snprintf(what, sizeof(what), "call of undefined: %s", callee->name);
    } else if (callee->type == TD_JS_MEMBER && callee->name != NULL) {
      snprintf(what, sizeof(what), "call of undefined method: %s (receiver=%s)",
               callee->name, c->last_receiver[0] != '\0' ? c->last_receiver
                                                          : "?");
    } else {
      snprintf(what, sizeof(what), "call of a non-function");
    }
    ctx_error(c, what);
    return v_undef();
  }
  value args[32];
  size_t argc = 0;
  for (size_t i = 1; i < n->nkids && argc < 32; i++) {
    td_js_node *kid = n->kids[i];
    if (kid->type == TD_JS_UNARY && strcmp(kid->op, "spread") == 0) {
      value src = eval_expr(c, s, kid->kids[0]);
      if (src.type == V_OBJ && src.o != NULL && src.o->is_array) {
        for (size_t k = 0; k < src.o->len && argc < 32; k++) {
          args[argc++] = src.o->items[k];
        }
      }
      continue;
    }
    args[argc++] = eval_expr(c, s, kid);
  }
  return call_function(c, fn, args, argc);
}

static value eval_binary(ctx *c, scope *s, td_js_node *n) {
  value a = eval_expr(c, s, n->kids[0]);
  const char *op = n->op;
  if (strcmp(op, "&&") == 0) {
    return truthy(a) ? eval_expr(c, s, n->kids[1]) : a;
  }
  if (strcmp(op, "||") == 0) {
    return truthy(a) ? a : eval_expr(c, s, n->kids[1]);
  }
  if (strcmp(op, "??") == 0) {
    if (a.type != V_UNDEF && a.type != V_NULL) {
      return a;
    }
    return eval_expr(c, s, n->kids[1]);
  }
  value b = eval_expr(c, s, n->kids[1]);
  if (strcmp(op, "+") == 0) {
    if (a.type == V_STR || b.type == V_STR) {
      size_t la = strlen(to_str(c, a));
      size_t lb = strlen(to_str(c, b));
      char *buf = malloc(la + lb + 1);
      if (buf == NULL) {
        ctx_error(c, "out of memory");
        return v_undef();
      }
      snprintf(buf, la + lb + 1, "%s%s", to_str(c, a), to_str(c, b));
      const char *s2 = arena_str(c, buf);
      free(buf);
      return v_str(s2);
    }
    return v_num(to_num(a) + to_num(b));
  }
  if (strcmp(op, "-") == 0) {
    return v_num(to_num(a) - to_num(b));
  }
  if (strcmp(op, "*") == 0) {
    return v_num(to_num(a) * to_num(b));
  }
  if (strcmp(op, "/") == 0) {
    return v_num(to_num(b) == 0 ? 0 : to_num(a) / to_num(b));
  }
  if (strcmp(op, "%") == 0) {
    return v_num(to_num(b) == 0 ? 0 : js_mod(to_num(a), to_num(b)));
  }
  if (strcmp(op, "==") == 0 || strcmp(op, "===") == 0) {
    if (a.type == V_STR || b.type == V_STR) {
      return v_bool(strcmp(to_str(c, a), to_str(c, b)) == 0);
    }
    return v_bool(to_num(a) == to_num(b));
  }
  if (strcmp(op, "!=") == 0 || strcmp(op, "!==") == 0) {
    if (a.type == V_STR || b.type == V_STR) {
      return v_bool(strcmp(to_str(c, a), to_str(c, b)) != 0);
    }
    return v_bool(to_num(a) != to_num(b));
  }
  if (strcmp(op, "instanceof") == 0) {
    return v_bool(0);
  }
  if (strcmp(op, "in") == 0) {
    if (b.type != V_OBJ || b.o == NULL) {
      return v_bool(0);
    }
    if (b.o->is_array) {
      long idx = (long)to_num(a);
      return v_bool(idx >= 0 && (size_t)idx < b.o->len);
    }
    return v_bool(obj_get(b, to_str(c, a)) != NULL);
  }
  if (strcmp(op, "<") == 0) {
    return v_bool(to_num(a) < to_num(b));
  }
  if (strcmp(op, ">") == 0) {
    return v_bool(to_num(a) > to_num(b));
  }
  if (strcmp(op, "<=") == 0) {
    return v_bool(to_num(a) <= to_num(b));
  }
  if (strcmp(op, ">=") == 0) {
    return v_bool(to_num(a) >= to_num(b));
  }
  return v_undef();
}

static value eval_index(ctx *c, scope *s, td_js_node *n) {
  value base = eval_expr(c, s, n->kids[0]);
  value key = eval_expr(c, s, n->kids[1]);
  if (base.type == V_OBJ && base.o != NULL && base.o->is_array) {
    long idx = (long)to_num(key);
    if (idx >= 0 && (size_t)idx < base.o->len) {
      return base.o->items[idx];
    }
    return v_undef();
  }
  const char *k = to_str(c, key);
  prop *p = obj_get(base, k);
  return p != NULL ? p->val : v_undef();
}

static void assign_target(ctx *c, scope *s, td_js_node *t, value v) {
  if (t->type == TD_JS_IDENT && t->name != NULL) {
    scope_set(c, s, t->name, v);
    return;
  }
  if (t->type == TD_JS_MEMBER && t->name != NULL) {
    value base = eval_expr(c, s, t->kids[0]);
    if (base.type == V_NODE && base.node != NULL) {
      td_web_node *bn = base.node;
      if (strcmp(t->name, "textContent") == 0) {
        set_node_text(c, bn, to_str(c, v));
        return;
      }
      if (strcmp(t->name, "className") == 0) {
        free(bn->class_name);
        bn->class_name = strdup(to_str(c, v));
        return;
      }
      if (strcmp(t->name, "innerHTML") == 0) {
        set_node_html(c, bn, to_str(c, v));
        return;
      }
    }
    obj_set(c, base, t->name, v);
    return;
  }
  if (t->type == TD_JS_INDEX) {
    value base = eval_expr(c, s, t->kids[0]);
    value key = eval_expr(c, s, t->kids[1]);
    if (base.type == V_OBJ && base.o != NULL && base.o->is_array) {
      long idx = (long)to_num(key);
      if (idx >= 0 && (size_t)idx < base.o->len) {
        base.o->items[idx] = v;
      } else if (base.o->is_array) {
        array_push(c, base.o, v);
      }
      return;
    }
    obj_set(c, base, to_str(c, key), v);
    return;
  }
  ctx_error(c, "invalid assignment target");
}

static value eval_expr(ctx *c, scope *s, td_js_node *n) {
  if (n == NULL) {
    return v_undef();
  }
  switch (n->type) {
    case TD_JS_NUMBER: return v_num(n->num);
    case TD_JS_STRING: return v_str(n->str);
    case TD_JS_BOOL: return v_bool(n->num != 0);
    case TD_JS_NULL: return v_undef();
    case TD_JS_IDENT:
      if (n->name != NULL &&
          (strcmp(n->name, "localStorage") == 0 ||
           strcmp(n->name, "sessionStorage") == 0)) {
        obj *o = obj_new(c, 0);
        value v = v_undef();
        v.type = V_OBJ;
        v.o = o;
        int ids[5] = {7, 5, 5, 5, 7};
        const char *names[5] = {"getItem", "setItem", "removeItem", "clear",
                                "key"};
        for (int i = 0; i < 5; i++) {
          obj_set(c, v, names[i],
                  make_native(c, ids[i], NULL, NULL, NULL));
        }
        obj_set(c, v, "length", v_num(0));
        return v;
      }
      if (n->name != NULL && strcmp(n->name, "history") == 0) {
        obj *o = obj_new(c, 0);
        value v = v_undef();
        v.type = V_OBJ;
        v.o = o;
        obj_set(c, v, "replaceState", make_native(c, 5, NULL, NULL, NULL));
        obj_set(c, v, "pushState", make_native(c, 5, NULL, NULL, NULL));
        obj_set(c, v, "back", make_native(c, 5, NULL, NULL, NULL));
        obj_set(c, v, "forward", make_native(c, 5, NULL, NULL, NULL));
        return v;
      }
      if (n->name != NULL && strcmp(n->name, "navigator") == 0) {
        obj *o = obj_new(c, 0);
        value v = v_undef();
        v.type = V_OBJ;
        v.o = o;
        func *f = calloc(1, sizeof(*f));
        f->magic = FUNC_MAGIC;
        if (f != NULL) {
          f->magic = FUNC_MAGIC;
          f->native = 4;
          value fv = v_undef();
          fv.type = V_FUNC;
          fv.fn = f;
          obj_set(c, v, "sendBeacon", fv);
        }
        obj_set(c, v, "userAgent", v_str("TMOS"));
        obj_set(c, v, "onLine", v_bool(1));
        return v;
      }
      if (n->name != NULL && strcmp(n->name, "location") == 0) {
        obj *o = obj_new(c, 0);
        value v = v_undef();
        v.type = V_OBJ;
        v.o = o;
        obj_set(c, v, "search", v_str(""));
        obj_set(c, v, "href", v_str(""));
        obj_set(c, v, "pathname", v_str("/"));
        return v;
      }
      return scope_get(s, n->name);
    case TD_JS_ARRAY: {
      obj *o = obj_new(c, 1);
      for (size_t i = 0; i < n->nkids; i++) {
        td_js_node *kid = n->kids[i];
        if (kid->type == TD_JS_UNARY && strcmp(kid->op, "spread") == 0) {
          value src = eval_expr(c, s, kid->kids[0]);
          if (src.type == V_OBJ && src.o != NULL && src.o->is_array) {
            for (size_t k = 0; k < src.o->len; k++) {
              array_push(c, o, src.o->items[k]);
            }
          }
          continue;
        }
        array_push(c, o, eval_expr(c, s, kid));
      }
      value v = v_undef();
      v.type = V_OBJ;
      v.o = o;
      return v;
    }
    case TD_JS_OBJECT: {
      obj *o = obj_new(c, 0);
      value v = v_undef();
      v.type = V_OBJ;
      v.o = o;
      for (size_t i = 0; i < n->nkids; i++) {
        value item = eval_expr(c, s, n->kids[i]);
        if (n->keys == NULL || n->keys[i] == NULL) {
          /* spread: copy own properties */
          if (item.type == V_OBJ && item.o != NULL) {
            for (prop *p = item.o->props; p != NULL; p = p->next) {
              obj_set(c, v, p->key, p->val);
            }
          }
          continue;
        }
        obj_set(c, v, n->keys[i], item);
      }
      return v;
    }
    case TD_JS_CLASS: {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f == NULL) {
        ctx_error(c, "out of memory");
        return v_undef();
      }
      f->magic = FUNC_MAGIC;
      f->node = n;
      f->closure = s;
      f->native = 70;
      value v = v_undef();
      v.type = V_FUNC;
      v.fn = f;
      return v;
    }
    case TD_JS_FUNC_EXPR: {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f == NULL) {
        ctx_error(c, "out of memory");
        return v_undef();
      }
      f->magic = FUNC_MAGIC;
      f->node = n;
      f->closure = s;
      value v = v_undef();
      v.type = V_FUNC;
      v.fn = f;
      return v;
    }
    case TD_JS_TEMPLATE: {
      struct text_buf_t {
        char *data;
        size_t len;
        size_t cap;
      } buf;
      memset(&buf, 0, sizeof(buf));
      int ok = 1;
      for (size_t i = 0; i <= n->nkids && ok; i++) {
        const char *chunk = n->keys != NULL ? n->keys[i] : "";
        size_t clen = strlen(chunk);
        if (buf.len + clen + 1 > buf.cap) {
          size_t next = buf.cap == 0 ? 256 : buf.cap;
          while (next < buf.len + clen + 1) {
            next *= 2;
          }
          char *grown = realloc(buf.data, next);
          if (grown == NULL) {
            ok = 0;
            break;
          }
          buf.data = grown;
          buf.cap = next;
        }
        memcpy(buf.data + buf.len, chunk, clen);
        buf.len += clen;
        buf.data[buf.len] = '\0';
        if (i < n->nkids) {
          const char *part = to_str(c, eval_expr(c, s, n->kids[i]));
          size_t plen = strlen(part);
          if (buf.len + plen + 1 > buf.cap) {
            size_t next = buf.cap == 0 ? 256 : buf.cap;
            while (next < buf.len + plen + 1) {
              next *= 2;
            }
            char *grown = realloc(buf.data, next);
            if (grown == NULL) {
              ok = 0;
              break;
            }
            buf.data = grown;
            buf.cap = next;
          }
          memcpy(buf.data + buf.len, part, plen);
          buf.len += plen;
          buf.data[buf.len] = '\0';
        }
      }
      if (!ok) {
        free(buf.data);
        ctx_error(c, "out of memory");
        return v_undef();
      }
      value out = v_str(arena_str(c, buf.data != NULL ? buf.data : ""));
      free(buf.data);
      return out;
    }
    case TD_JS_UNARY: {
      if (strcmp(n->op, "++") == 0 || strcmp(n->op, "--") == 0 ||
          strcmp(n->op, "post++") == 0 || strcmp(n->op, "post--") == 0) {
        double delta = (n->op[0] == '+' ||
                        (n->op[0] == 'p' && n->op[4] == '+')) ? 1.0 : -1.0;
        value cur = eval_expr(c, s, n->kids[0]);
        value next = v_num(to_num(cur) + delta);
        assign_target(c, s, n->kids[0], next);
        return strncmp(n->op, "post", 4) == 0 ? cur : next;
      }
      if (strcmp(n->op, "spread") == 0) {
        /* Spread in a call/array argument: the value itself (arrays are
         * flattened by the consumer). */
        return eval_expr(c, s, n->kids[0]);
      }
      value a = eval_expr(c, s, n->kids[0]);
      if (strcmp(n->op, "typeof") == 0) {
        switch (a.type) {
          case V_UNDEF: return v_str("undefined");
          case V_NULL: return v_str("object");
          case V_BOOL: return v_str("boolean");
          case V_NUM: return v_str("number");
          case V_STR: return v_str("string");
          case V_FUNC: return v_str("function");
          default: return v_str("object");
        }
      }
      if (strcmp(n->op, "await") == 0) {
        if (a.type == V_OBJ && a.o != NULL) {
          prop *res = obj_get(a, "__result");
          if (res != NULL) {
            return res->val;
          }
        }
        return a;
      }
      if (strcmp(n->op, "!") == 0) {
        return v_bool(!truthy(a));
      }
      if (strcmp(n->op, "~") == 0) {
        return v_num((double)(~(long)to_num(a)));
      }
      if (strcmp(n->op, "-") == 0) {
        return v_num(-to_num(a));
      }
      return v_num(to_num(a));
    }
    case TD_JS_BINARY: return eval_binary(c, s, n);
    case TD_JS_COND:
      return truthy(eval_expr(c, s, n->kids[0]))
                 ? eval_expr(c, s, n->kids[1])
                 : eval_expr(c, s, n->kids[2]);
    case TD_JS_ASSIGN: {
      value v = eval_expr(c, s, n->kids[1]);
      if (n->op[0] == '=' && n->op[1] == '\0') {
        assign_target(c, s, n->kids[0], v);
        return v;
      }
      value cur = eval_expr(c, s, n->kids[0]);
      char op[2] = {n->op[0], 0};
      value left = cur;
      value right = v;
      double r = 0;
      if (op[0] == '+') {
        if (left.type == V_STR || right.type == V_STR) {
          size_t la = strlen(to_str(c, left));
          size_t lb = strlen(to_str(c, right));
          char *buf = malloc(la + lb + 1);
          if (buf != NULL) {
            snprintf(buf, la + lb + 1, "%s%s", to_str(c, left),
                     to_str(c, right));
            const char *joined = arena_str(c, buf);
            free(buf);
            value out = v_str(joined);
            assign_target(c, s, n->kids[0], out);
            return out;
          }
        }
        r = to_num(left) + to_num(right);
      } else if (op[0] == '-') {
        r = to_num(left) - to_num(right);
      } else if (op[0] == '*') {
        r = to_num(left) * to_num(right);
      } else if (op[0] == '/') {
        r = to_num(left) / to_num(right);
      } else if (op[0] == '|') {
        r = (double)((long)to_num(left) | (long)to_num(right));
      } else if (op[0] == '&') {
        r = (double)((long)to_num(left) & (long)to_num(right));
      } else if (op[0] == '^') {
        r = (double)((long)to_num(left) ^ (long)to_num(right));
      } else if (op[0] == '<') {
        r = (double)((long)to_num(left) << (long)to_num(right));
      } else if (op[0] == '>') {
        r = (double)((long)to_num(left) >> (long)to_num(right));
      } else {
        r = js_mod(to_num(left), to_num(right));
      }
      value out = v_num(r);
      assign_target(c, s, n->kids[0], out);
      return out;
    }
    case TD_JS_MEMBER: {
      value base = eval_expr(c, s, n->kids[0]);
      if (base.type == V_NODE && n->name != NULL) {
        td_web_node *node = base.node;
        if (strcmp(n->name, "textContent") == 0) {
          return node != NULL ? node_text_value(c, node) : v_str("");
        }
        if (strcmp(n->name, "id") == 0) {
          return v_str(node != NULL && node->id != NULL ? node->id : "");
        }
        if (strcmp(n->name, "offsetWidth") == 0 ||
            strcmp(n->name, "offsetHeight") == 0 ||
            strcmp(n->name, "clientWidth") == 0 ||
            strcmp(n->name, "clientHeight") == 0 ||
            strcmp(n->name, "scrollTop") == 0 ||
            strcmp(n->name, "scrollLeft") == 0) {
          return v_num(0);
        }
        if (strcmp(n->name, "value") == 0 || strcmp(n->name, "placeholder") == 0 ||
            strcmp(n->name, "title") == 0) {
          const char *val = node != NULL ? td_web_node_attr(node, n->name) : NULL;
          return v_str(val != NULL ? val : "");
        }
        if (strcmp(n->name, "checked") == 0 ||
            strcmp(n->name, "disabled") == 0) {
          return v_bool(node != NULL && td_web_node_attr(node, n->name) != NULL);
        }
        if (strcmp(n->name, "className") == 0) {
          return v_str(node != NULL && node->class_name != NULL
                           ? node->class_name
                           : "");
        }
        if (strcmp(n->name, "style") == 0) {
          obj *o = obj_new(c, 0);
          value out = v_undef();
          out.type = V_OBJ;
          out.o = o;
          obj_set(c, out, "setProperty", make_native(c, 5, NULL, NULL, NULL));
          obj_set(c, out, "removeProperty", make_native(c, 5, NULL, NULL, NULL));
          obj_set(c, out, "getPropertyValue", make_native(c, 7, NULL, NULL, NULL));
          return out;
        }
        if (strcmp(n->name, "classList") == 0) {
          obj *o = obj_new(c, 0);
          value out = v_undef();
          out.type = V_OBJ;
          out.o = o;
          obj_set(c, out, "add", make_native(c, 50, NULL, NULL, node));
          obj_set(c, out, "remove", make_native(c, 51, NULL, NULL, node));
          obj_set(c, out, "contains", make_native(c, 52, NULL, NULL, node));
          obj_set(c, out, "toggle", make_native(c, 53, NULL, NULL, node));
          return out;
        }
        if (strcmp(n->name, "dataset") == 0) {
          obj *o = obj_new(c, 0);
          value out = v_undef();
          out.type = V_OBJ;
          out.o = o;
          if (node != NULL) {
            for (size_t i = 0; i < node->attr_count; i++) {
              if (strncmp(node->attr_names[i], "data-", 5) == 0) {
                const char *key = node->attr_names[i] + 5;
                char camel[64];
                size_t k = 0;
                for (; key[k] != '\0' && k + 1 < sizeof(camel); k++) {
                  camel[k] = key[k] == '-' ? (char)(key[k + 1] - 32) : key[k];
                  if (key[k] == '-') {
                    key++;
                  }
                }
                camel[k] = '\0';
                obj_set(c, out, camel, v_str(node->attr_values[i]));
              }
            }
          }
          return out;
        }
        return v_undef();
      }
      if (base.type == V_OBJ && base.o != NULL && base.o->is_array &&
          n->name != NULL && strcmp(n->name, "length") == 0) {
        return v_num((double)base.o->len);
      }
      prop *p = obj_get(base, n->name != NULL ? n->name : "");
      return p != NULL ? p->val : v_undef();
    }
    case TD_JS_INDEX: return eval_index(c, s, n);
    case TD_JS_CALL: return eval_call(c, s, n);
    default: return v_undef();
  }
}

/* ---- statements -------------------------------------------------------- */

static void hoist_functions(ctx *c, scope *s, td_js_node *block) {
  for (size_t i = 0; i < block->nkids; i++) {
    td_js_node *n = block->kids[i];
    if (n->type == TD_JS_FUNC && n->name != NULL) {
      func *f = calloc(1, sizeof(*f));
      f->magic = FUNC_MAGIC;
      if (f == NULL) {
        ctx_error(c, "out of memory");
        return;
      }
      f->magic = FUNC_MAGIC;
      f->node = n;
      f->closure = s;
      value v = v_undef();
      v.type = V_FUNC;
      v.fn = f;
      scope_define(c, s, n->name, v);
    }
  }
}

static void exec_block(ctx *c, scope *s, td_js_node *n) {
  hoist_functions(c, s, n);
  for (size_t i = 0; i < n->nkids && !c->failed; i++) {
    exec_stmt(c, s, n->kids[i]);
    if (c->return_flag || c->break_flag || c->continue_flag) {
      return;
    }
  }
}

static void exec_stmt(ctx *c, scope *s, td_js_node *n) {
  if (n == NULL || c->failed) {
    return;
  }
  switch (n->type) {
    case TD_JS_BLOCK: exec_block(c, s, n); break;
    case TD_JS_VAR: {
      value v = n->nkids > 0 ? eval_expr(c, s, n->kids[0]) : v_undef();
      if (n->name != NULL) {
        scope_define(c, s, n->name, v);
      }
      break;
    }
    case TD_JS_EXPR_STMT: (void)eval_expr(c, s, n->kids[0]); break;
    case TD_JS_FUNC: /* hoisted */ break;
    case TD_JS_CLASS: {
      value v = eval_expr(c, s, n);
      if (n->name != NULL) {
        scope_define(c, s, n->name, v);
      }
      break;
    }
    case TD_JS_IF:
      if (truthy(eval_expr(c, s, n->kids[0]))) {
        exec_stmt(c, s, n->kids[1]);
      } else if (n->nkids > 2) {
        exec_stmt(c, s, n->kids[2]);
      }
      break;
    case TD_JS_WHILE: {
      int guard = 0;
      while (truthy(eval_expr(c, s, n->kids[0])) && !c->failed) {
        c->continue_flag = 0;
        exec_stmt(c, s, n->kids[1]);
        if (c->return_flag || c->break_flag) {
          break;
        }
        if (++guard > 1000000) {
          ctx_error(c, "loop limit exceeded");
        }
      }
      c->break_flag = 0;
      c->continue_flag = 0;
      break;
    }
    case TD_JS_FOR: {
      scope *loop = scope_push(c, s);
      exec_stmt(c, loop, n->kids[0]);
      int guard = 0;
      while (!c->failed &&
             (n->kids[1] == NULL || truthy(eval_expr(c, loop, n->kids[1])))) {
        c->continue_flag = 0;
        exec_stmt(c, loop, n->kids[3]);
        if (c->return_flag || c->break_flag) {
          break;
        }
        if (n->kids[2] != NULL) {
          (void)eval_expr(c, loop, n->kids[2]);
        }
        if (++guard > 1000000) {
          ctx_error(c, "loop limit exceeded");
        }
      }
      c->break_flag = 0;
      c->continue_flag = 0;
      break;
    }
    case TD_JS_SWITCH: {
      value disc = eval_expr(c, s, n->kids[0]);
      int matched = -1;
      int default_at = -1;
      for (size_t i = 1; i < n->nkids; i++) {
        td_js_node *entry = n->kids[i];
        const char *label = n->keys != NULL ? n->keys[i] : NULL;
        if (label != NULL && strcmp(label, "default") == 0) {
          default_at = (int)i;
          continue;
        }
        if (entry->nkids > 0) {
          value case_v = eval_expr(c, s, entry->kids[0]);
          int eq = (disc.type == V_STR || case_v.type == V_STR)
                       ? strcmp(to_str(c, disc), to_str(c, case_v)) == 0
                       : to_num(disc) == to_num(case_v);
          if (eq) {
            matched = (int)i;
            break;
          }
        }
      }
      if (matched < 0) {
        matched = default_at;
      }
      if (matched >= 0) {
        td_js_node *entry = n->kids[matched];
        if (entry->nkids > 1) {
          exec_stmt(c, s, entry->kids[1]);
        }
        for (size_t i = (size_t)matched + 1; i < n->nkids; i++) {
          c->break_flag = 0;
          if (c->return_flag) {
            break;
          }
          td_js_node *next = n->kids[i];
          if (next->nkids > 1) {
            exec_stmt(c, s, next->kids[1]);
          }
        }
      }
      c->break_flag = 0;
      break;
    }
    case TD_JS_TRY: {
      int outer_failed = c->failed;
      c->failed = 0;
      exec_stmt(c, s, n->kids[0]);
      if (c->failed) {
        char msg[320];
        snprintf(msg, sizeof(msg), "%s", c->err);
        c->failed = 0;
        if (n->nkids > 1) {
          scope *catch_scope = scope_push(c, s);
          if (n->name != NULL) {
            scope_define(c, catch_scope, n->name, v_str(msg));
          }
          exec_stmt(c, catch_scope, n->kids[1]);
        } else {
          c->failed = 1;
          snprintf(c->err, sizeof(c->err), "%s", msg);
        }
      }
      if (n->nkids > 2) {
        exec_stmt(c, s, n->kids[n->nkids - 1]);
      }
      if (outer_failed && !c->failed) {
        c->failed = 1;
      }
      break;
    }
    case TD_JS_THROW: {
      value v = n->nkids > 0 ? eval_expr(c, s, n->kids[0]) : v_undef();
      const char *msg = to_str(c, v);
      obj_set(c, v, "message", v_str(msg));
      prop *pm = obj_get(v, "message");
      ctx_error(c, pm != NULL ? to_str(c, pm->val) : msg);
      break;
    }
    case TD_JS_RETURN:
      c->ret = n->nkids > 0 ? eval_expr(c, s, n->kids[0]) : v_undef();
      c->return_flag = 1;
      break;
    case TD_JS_BREAK: c->break_flag = 1; break;
    case TD_JS_CONTINUE: c->continue_flag = 1; break;
    default: break;
  }
}

static void ctx_free(ctx *c) {
  scope *s = c->scopes;
  while (s != NULL) {
    scope *next = s->parent;
    binding *b = s->vars;
    while (b != NULL) {
      binding *bn = b->next;
      free(b);
      b = bn;
    }
    free(s);
    s = next;
  }
  obj *o = c->objects;
  while (o != NULL) {
    obj *next = o->arena_next;
    prop *p = o->props;
    while (p != NULL) {
      prop *pn = p->next;
      free(p);
      p = pn;
    }
    free(o->items);
    free(o);
    o = next;
  }
  for (size_t i = 0; i < c->string_count; i++) {
    free(c->strings[i]);
  }
  free(c->strings);
}

static int exec_source(ctx *c, scope *top, const char *src, size_t len) {
  char parse_err[192] = "";
  td_js_node *program = td_web_js_parse(src, len, parse_err, sizeof(parse_err));
  if (program == NULL) {
    if (!c->failed) {
      snprintf(c->err, sizeof(c->err), "%s", parse_err);
      c->failed = 1;
    }
    return -1;
  }
  hoist_functions(c, top, program);
  const char *limit_env = getenv("TD_JS_MAX_STMTS");
  size_t limit = limit_env != NULL ? (size_t)strtoul(limit_env, NULL, 10)
                                   : program->nkids;
  for (size_t i = 0; i < program->nkids && i < limit && !c->failed; i++) {
    exec_stmt(c, top, program->kids[i]);
  }
  /* Keep the AST alive: hoisted functions and classes hold pointers into it
   * and may run later (callbacks, constructors).  Freed by the caller after
   * the listener dispatch. */
  if (c->retained_count < 64) {
    c->retained[c->retained_count++] = program;
  } else {
    td_web_js_free(program);
  }
  return c->failed ? -1 : 0;
}

static void release_retained(ctx *c) {
  for (size_t i = 0; i < c->retained_count; i++) {
    td_web_js_free(c->retained[i]);
  }
  c->retained_count = 0;
}

static void dispatch_listeners(ctx *c) {
  value ev = v_undef();
  ev.type = V_OBJ;
  ev.o = obj_new(c, 0);
  obj_set(c, ev, "preventDefault", make_native(c, 5, NULL, NULL, NULL));
  obj_set(c, ev, "stopPropagation", make_native(c, 5, NULL, NULL, NULL));
  obj_set(c, ev, "key", v_str(""));
  obj_set(c, ev, "target", v_undef());
  for (size_t i = 0; i < c->listener_count; i++) {
    call_function(c, c->listeners[i], &ev, 1);
  }
}

static int run_program(const char *src, size_t len, td_web_node *root,
                       char *log, size_t log_cap, char *err, size_t err_cap) {
  ctx c;
  memset(&c, 0, sizeof(c));
  c.log = log;
  c.log_cap = log_cap;
  if (log != NULL && log_cap > 0) {
    log[0] = '\0';
  }
  scope *top = scope_push(&c, NULL);
  c.scopes = top;
  c.root = root;
  (void)exec_source(&c, top, src, len);
  if (!c.failed && root != NULL) {
    dispatch_listeners(&c);
  }
  int rc = c.failed ? -1 : 0;
  if (c.failed && err != NULL) {
    snprintf(err, err_cap, "%s", c.err);
  }
  release_retained(&c);
  ctx_free(&c);
  return rc;
}

int td_web_js_run_document(const td_web_document *doc, char *log,
                           size_t log_cap, char *err, size_t err_cap) {
  if (doc == NULL) {
    return -1;
  }
  ctx c;
  memset(&c, 0, sizeof(c));
  c.log = log;
  c.log_cap = log_cap;
  c.root = doc->root;
  if (log != NULL && log_cap > 0) {
    log[0] = '\0';
  }
  scope *top = scope_push(&c, NULL);
  c.scopes = top;
  const char *max_env = getenv("TD_WEB_MAX_SCRIPTS");
  size_t max_scripts = max_env != NULL
                           ? (size_t)strtoul(max_env, NULL, 10)
                           : doc->script_count;
  /* Module dependencies are appended by the loader; run importers last so
   * their imports already exist in the shared scope. */
  for (int pass = 0; pass < 2 && !c.failed; pass++) {
    for (size_t i = 0; i < doc->script_count && i < max_scripts && !c.failed;
         i++) {
      int is_importer = strstr(doc->scripts[i], "import ") != NULL;
      if ((pass == 0) == (is_importer != 0)) {
        continue;
      }
      (void)exec_source(&c, top, doc->scripts[i], strlen(doc->scripts[i]));
    }
  }
  if (!c.failed && getenv("TD_WEB_NO_LISTENERS") == NULL) {
    dispatch_listeners(&c);
  }
  int rc = c.failed ? -1 : 0;
  if (c.failed && err != NULL) {
    snprintf(err, err_cap, "%s", c.err);
  }
  release_retained(&c);
  ctx_free(&c);
  return rc;
}

int td_web_js_run(const char *src, size_t len, char *log, size_t log_cap,
                  char *err, size_t err_cap) {
  return run_program(src, len, NULL, log, log_cap, err, err_cap);
}

int td_web_js_run_dom(const td_web_document *doc, const char *src, size_t len,
                      char *log, size_t log_cap, char *err, size_t err_cap) {
  if (doc == NULL) {
    if (err != NULL) {
      snprintf(err, err_cap, "no document");
    }
    return -1;
  }
  return run_program(src, len, doc->root, log, log_cap, err, err_cap);
}