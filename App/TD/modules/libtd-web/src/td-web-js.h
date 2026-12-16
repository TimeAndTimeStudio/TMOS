/* td-web-js.h — JavaScript subset: lexer, parser and AST (phase P3).
 *
 * The interpreter in td-web-js.c walks this tree.  The subset is what the TM*
 * pages use: var/let/const, functions, if/while/for, objects/arrays, calls and
 * member access.  Anything outside it is a parse error the caller can report
 * (P4 falls back to the shipped runtime in that case).
 */
#ifndef TD_WEB_JS_H
#define TD_WEB_JS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  TD_JS_PROGRAM = 0,
  TD_JS_BLOCK,
  TD_JS_VAR,       /* name, kids[0] = init (optional) */
  TD_JS_FUNC,      /* name, params in list, kids[0] = body block */
  TD_JS_IF,        /* kids[0] cond, kids[1] then, kids[2] else (optional) */
  TD_JS_WHILE,     /* kids[0] cond, kids[1] body */
  TD_JS_FOR,       /* kids[0] init, kids[1] cond, kids[2] step, kids[3] body */
  TD_JS_RETURN,    /* kids[0] value (optional) */
  TD_JS_BREAK,
  TD_JS_CONTINUE,
  TD_JS_EXPR_STMT, /* kids[0] expr */
  TD_JS_ASSIGN,    /* op ("=", "+=", …), kids[0] target, kids[1] value */
  TD_JS_COND,      /* kids[0] test, kids[1] then, kids[2] else */
  TD_JS_BINARY,    /* op, kids[0] left, kids[1] right */
  TD_JS_UNARY,     /* op, kids[0] */
  TD_JS_CALL,      /* kids[0] callee, the rest are arguments */
  TD_JS_MEMBER,    /* name, kids[0] object */
  TD_JS_INDEX,     /* kids[0] object, kids[1] key */
  TD_JS_IDENT,     /* name */
  TD_JS_NUMBER,    /* num */
  TD_JS_STRING,    /* str */
  TD_JS_BOOL,      /* num (0/1) */
  TD_JS_NULL,
  TD_JS_OBJECT,    /* pairs: name[i] + kids[i] */
  TD_JS_ARRAY,     /* kids = elements */
  TD_JS_FUNC_EXPR, /* like TD_JS_FUNC, anonymous when name is NULL */
  TD_JS_TEMPLATE,  /* keys[] = literal chunks, kids[] = interpolations */
  TD_JS_THROW,     /* kids[0] value */
  TD_JS_CLASS,     /* name, keys = method names, kids = method functions */
  TD_JS_SWITCH,    /* kids[0] discriminant, then case blocks in keys[] */
  TD_JS_TRY,       /* kids: try, catch (opt), finally (opt); name = catch var */
  TD_JS_FOR_OF,    /* kids[0] target, kids[1] iterable, kids[2] body */
  TD_JS_FOR_IN     /* kids[0] target, kids[1] object, kids[2] body */
} td_js_type;

typedef struct td_js_node td_js_node;
struct td_js_node {
  td_js_type type;
  char op[16];
  char *name;
  char *str;
  double num;
  td_js_node **kids;
  size_t nkids;
  char **keys; /* object literal keys / template chunks */
  size_t key_count;
};

/* Parse a program.  Returns NULL on a syntax error and fills err. */
td_js_node *td_web_js_parse(const char *src, size_t len, char *err,
                            size_t err_cap);
void td_web_js_free(td_js_node *node);

/* Run a script.  console.log output is appended to log (NUL terminated);
 * returns 0 on success, -1 on a parse/runtime error (err is filled). */
int td_web_js_run(const char *src, size_t len, char *log, size_t log_cap,
                  char *err, size_t err_cap);

struct td_web_document;

/* Run a script with the document host bridge: document.getElementById /
 * querySelector / querySelectorAll, element.textContent, classList,
 * addEventListener (no-op), timers, and fetch() over the page's own files. */
int td_web_js_run_dom(const struct td_web_document *doc, const char *src,
                      size_t len, char *log, size_t log_cap, char *err,
                      size_t err_cap);

/* Run every <script> of the page in ONE shared scope (page scripts are not
 * ES modules in this engine), then dispatch the recorded listeners. */
int td_web_js_run_document(const struct td_web_document *doc, char *log,
                           size_t log_cap, char *err, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* TD_WEB_JS_H */