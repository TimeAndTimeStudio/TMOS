/* td-web.h — TMOS web engine: HTML tokenizer + DOM (phase P0/P1).
 *
 * Part of the self-hosted engine that renders the HTML/CSS the TM* apps under
 * App/ trees actually use, written in C with no third-party engine.  Keep this API
 * small: everything here is source-compatible for the modules that will follow
 * (CSS cascade, layout, JS interpreter).
 */
#ifndef TD_WEB_H
#define TD_WEB_H

#include <stddef.h>
#include <stdint.h>

#include "td-core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TD_WEB_ABI_VERSION 1u

TD_MODULE_DECLARE(td_web_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_web_selftest(void);

/* ---- HTML tokenizer ---------------------------------------------------- */

typedef enum {
  TD_WEB_TOKEN_TEXT = 0,
  TD_WEB_TOKEN_START,
  TD_WEB_TOKEN_END,
  TD_WEB_TOKEN_COMMENT,
  TD_WEB_TOKEN_DOCTYPE
} td_web_token_type;

typedef struct {
  /* Name and value point into the source buffer (NUL terminated copies for
   * names; values are spans handled by token_text). */
  char name[32];
  const char *value;
  size_t value_len;
} td_web_attr;

#define TD_WEB_MAX_ATTRS 24

typedef struct {
  td_web_token_type type;
  char name[32];               /* tag name, lowercased; "" when not a tag */
  int self_closing;
  size_t attr_count;
  td_web_attr attrs[TD_WEB_MAX_ATTRS];
  const char *text;            /* payload for TEXT/COMMENT/DOCTYPE */
  size_t text_len;
} td_web_token;

/* Return 0 to keep tokenizing, non-zero to stop early. */
typedef int (*td_web_token_cb)(const td_web_token *tok, void *user);

/* Tokenize src[0..len).  Returns the number of tokens delivered, or
 * (size_t)-1 when the callback asked to stop. */
size_t td_web_html_tokens(const char *src, size_t len, td_web_token_cb cb,
                          void *user);

/* Decode HTML entities (&amp; &#65; &#x41; …) into out.  Always NUL
 * terminates when out_cap > 0.  Returns the number of bytes written. */
size_t td_web_entity_decode(const char *src, size_t len, char *out,
                            size_t out_cap);

/* ---- DOM --------------------------------------------------------------- */

typedef struct td_web_node td_web_node;
struct td_web_node {
  char *name;          /* element name, NULL for the document node */
  char *text;          /* text for text nodes, NULL for elements */
  char *id;            /* decoded id attribute, or NULL */
  char *class_name;    /* decoded class attribute, or NULL */
  td_web_node *parent;
  td_web_node *first_child;
  td_web_node *last_child;
  td_web_node *next_sibling;
};

/* Parse a document.  Returns the document root (never NULL on success, NULL
 * only when allocation fails).  Free with td_web_dom_free. */
td_web_node *td_web_dom_parse(const char *src, size_t len);
void td_web_dom_free(td_web_node *node);

td_web_node *td_web_dom_by_id(const td_web_node *root, const char *id);
td_web_node *td_web_dom_by_class(const td_web_node *root, const char *cls);
size_t td_web_dom_count(const td_web_node *root, const char *tag);

/* Concatenate descendant text into out (NUL terminated).  Returns the number
 * of bytes written. */
size_t td_web_dom_text(const td_web_node *node, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* TD_WEB_H */