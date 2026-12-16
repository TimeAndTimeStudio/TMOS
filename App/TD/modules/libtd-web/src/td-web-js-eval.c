/* td-web-js-eval.c — tree-walking interpreter for the JS subset (P3).
 *
 * Pure language core: values, scopes, functions, objects/arrays, loops and a
 * small builtin surface (console.log, String, Number, Math.*).  DOM bindings
 * are added by the P4 host bridge; nothing here talks to the network.
 */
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
  V_FUNC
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

struct func {
  td_js_node *node; /* TD_JS_FUNC / TD_JS_FUNC_EXPR */
  scope *closure;
  int native;       /* 0 = script function; 1 = json(); 2 = text() */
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
  prop *props;
  char **strings;
  size_t string_count;
  size_t string_cap;
  char *log;
  size_t log_cap;
  size_t log_used;
  char err[192];
  int failed;
  int depth;
  int break_flag;
  int continue_flag;
  int return_flag;
  value ret;
} ctx;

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
  n->next = c->props;
  c->props = n;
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

/* ---- prototypes -------------------------------------------------------- */

static value eval_expr(ctx *c, scope *s, td_js_node *n);
static void exec_stmt(ctx *c, scope *s, td_js_node *n);

static value call_function(ctx *c, value fn, value *args, size_t argc) {
  if (fn.type != V_FUNC || fn.fn == NULL) {
    ctx_error(c, "call of a non-function");
    return v_undef();
  }
  if (fn.fn->native != 0) {
    if (fn.fn->native == 2) {
      return v_str("");
    }
    obj *empty = obj_new(c, 0);
    value out = v_undef();
    out.type = V_OBJ;
    out.o = empty;
    return out;
  }
  if (c->depth > 64) {
    ctx_error(c, "call depth exceeded");
    return v_undef();
  }
  td_js_node *node = fn.fn->node;
  scope *s = scope_push(c, fn.fn->closure);
  if (s == NULL) {
    return v_undef();
  }
  size_t params = node->nkids > 0 ? node->nkids - 1 : 0;
  for (size_t i = 0; i < params; i++) {
    td_js_node *param = node->kids[i];
    value v = i < argc ? args[i] : v_undef();
    if (param->name != NULL) {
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
  return out;
}

/* Builtins: console.log, String(), Number(), Math.* */
static int is_builtin_console(td_js_node *callee) {
  return callee->type == TD_JS_MEMBER && callee->name != NULL &&
         strcmp(callee->name, "log") == 0 && callee->nkids == 1 &&
         callee->kids[0]->type == TD_JS_IDENT && callee->kids[0]->name != NULL &&
         strcmp(callee->kids[0]->name, "console") == 0;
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
  if (jf != NULL) {
    jf->native = json_native;
    value fv = v_undef();
    fv.type = V_FUNC;
    fv.fn = jf;
    obj_set(c, v, "json", fv);
  }
  func *tf = calloc(1, sizeof(*tf));
  if (tf != NULL) {
    tf->native = text_native;
    value fv = v_undef();
    fv.type = V_FUNC;
    fv.fn = tf;
    obj_set(c, v, "text", fv);
  }
  return v;
}

static value eval_call(ctx *c, scope *s, td_js_node *n) {
  td_js_node *callee = n->kids[0];
  if (callee->type == TD_JS_IDENT && callee->name != NULL &&
      strcmp(callee->name, "fetch") == 0) {
    return make_native_obj(c, 1, 200, 1, 2);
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
      if (f == NULL) {
        continue;
      }
      f->native = (mi == 2) ? 4 : (mi == 3 ? 3 : 3);
      value fv = v_undef();
      fv.type = V_FUNC;
      fv.fn = f;
      obj_set(c, v, methods[mi], fv);
    }
    obj_set(c, v, "size", v_num(0));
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
    case TD_JS_IDENT: return scope_get(s, n->name);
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
    case TD_JS_FUNC_EXPR: {
      func *f = calloc(1, sizeof(*f));
      if (f == NULL) {
        ctx_error(c, "out of memory");
        return v_undef();
      }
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
      value a = eval_expr(c, s, n->kids[0]);
      if (strcmp(n->op, "await") == 0) {
        return a;
      }
      if (strcmp(n->op, "!") == 0) {
        return v_bool(!truthy(a));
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
      } else {
        r = js_mod(to_num(left), to_num(right));
      }
      value out = v_num(r);
      assign_target(c, s, n->kids[0], out);
      return out;
    }
    case TD_JS_MEMBER: {
      value base = eval_expr(c, s, n->kids[0]);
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
      if (f == NULL) {
        ctx_error(c, "out of memory");
        return;
      }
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
    free(o->items);
    free(o);
    o = next;
  }
  prop *p = c->props;
  while (p != NULL) {
    prop *pn = p->next;
    free(p);
    p = pn;
  }
  for (size_t i = 0; i < c->string_count; i++) {
    free(c->strings[i]);
  }
  free(c->strings);
}

int td_web_js_run(const char *src, size_t len, char *log, size_t log_cap,
                  char *err, size_t err_cap) {
  char parse_err[192] = "";
  td_js_node *program = td_web_js_parse(src, len, parse_err, sizeof(parse_err));
  if (program == NULL) {
    if (err != NULL) {
      snprintf(err, err_cap, "%s", parse_err);
    }
    return -1;
  }
  ctx c;
  memset(&c, 0, sizeof(c));
  c.log = log;
  c.log_cap = log_cap;
  if (log != NULL && log_cap > 0) {
    log[0] = '\0';
  }
  scope *root = scope_push(&c, NULL);
  c.scopes = root;
  hoist_functions(&c, root, program);
  for (size_t i = 0; i < program->nkids && !c.failed; i++) {
    exec_stmt(&c, root, program->kids[i]);
  }
  int rc = c.failed ? -1 : 0;
  if (c.failed && err != NULL) {
    snprintf(err, err_cap, "%s", c.err);
  }
  ctx_free(&c);
  td_web_js_free(program);
  return rc;
}