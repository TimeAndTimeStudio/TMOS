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
  char **attr_names;   /* all attributes, lowercase names */
  char **attr_values;
  size_t attr_count;
  td_web_node *parent;
  td_web_node *first_child;
  td_web_node *last_child;
  td_web_node *next_sibling;
};

/* Parse a document.  Returns the document root (never NULL on success, NULL
 * only when allocation fails).  Free with td_web_dom_free. */
td_web_node *td_web_dom_parse(const char *src, size_t len);
void td_web_dom_free(td_web_node *node);

/* Attribute lookup (case-sensitive names as stored, lowercase). */
const char *td_web_node_attr(const td_web_node *node, const char *name);

td_web_node *td_web_dom_by_id(const td_web_node *root, const char *id);
td_web_node *td_web_dom_by_class(const td_web_node *root, const char *cls);
size_t td_web_dom_count(const td_web_node *root, const char *tag);

/* Concatenate descendant text into out (NUL terminated).  Returns the number
 * of bytes written. */
size_t td_web_dom_text(const td_web_node *node, char *out, size_t cap);

/* ---- CSS --------------------------------------------------------------- */

typedef struct {
  char *property;   /* lowercased, owned by the sheet */
  char *value;      /* trimmed, owned by the sheet */
  int important;
} td_web_decl;

typedef struct {
  char *selector;        /* one comma-separated selector, trimmed */
  td_web_decl *decls;
  size_t decl_count;
} td_web_css_rule;

typedef struct {
  td_web_css_rule *rules;
  size_t count;
} td_web_stylesheet;

/* Parse a stylesheet.  At-rules are skipped; comments are stripped. */
td_web_stylesheet *td_web_css_parse(const char *src, size_t len);
void td_web_css_free(td_web_stylesheet *sheet);

/* Parse a `style="..."` declaration list (owned values, free with
 * td_web_css_decls_free). */
size_t td_web_css_parse_decls(const char *src, size_t len, td_web_decl **out);
void td_web_css_decls_free(td_web_decl *decls, size_t count);

/* 1 when the selector matches node (tag, .class, #id, *, descendant). */
int td_web_selector_match(const char *selector, const td_web_node *node);

/* Cascade for one node: matching declarations ordered from weakest to
 * strongest (specificity, then !important).  Pointers are borrowed from the
 * sheet.  Returns the number written (may exceed cap). */
size_t td_web_css_cascade(const td_web_stylesheet *sheet,
                          const td_web_node *node, td_web_decl *out,
                          size_t cap);

/* Last declaration for `property` in a cascade result, or NULL. */
const char *td_web_css_lookup(const td_web_decl *decls, size_t count,
                              const char *property);

/* ---- computed style ---------------------------------------------------- */

typedef enum {
  TD_WEB_DISPLAY_NONE = 0,
  TD_WEB_DISPLAY_BLOCK,
  TD_WEB_DISPLAY_INLINE,
  TD_WEB_DISPLAY_FLEX
} td_web_display;

typedef struct {
  td_web_display display;
  uint32_t color;        /* 0xAARRGGBB */
  uint32_t background;   /* 0xAARRGGBB; alpha 0 means transparent */
  int font_px;
  int margin[4];         /* top right bottom left */
  int padding[4];
  int border[4];
  int width;             /* -1 = auto */
  int height;            /* -1 = auto */
  int width_pct;         /* 0 = not set, 1..100 */
  int height_pct;        /* 0 = not set, 1..100 */
  int overflow_hidden;   /* 1 = clip descendants */
  int position;          /* 0 static, 1 relative, 2 absolute, 3 fixed */
  int left;
  int top;
  int line_height;       /* 0 = derived from font_px */
} td_web_style;

/* Fill defaults for a node (UA display/font-size) then apply declarations. */
void td_web_style_init(td_web_style *st, const td_web_node *node);
void td_web_style_apply(td_web_style *st, const td_web_decl *decls,
                        size_t count);

/* ---- layout + paint ---------------------------------------------------- */

typedef struct {
  int x;
  int y;
  int w;
  int h;
} td_web_rect;

typedef struct {
  /* Fill a rectangle (backgrounds, borders). */
  void (*fill_rect)(void *user, td_web_rect r, uint32_t argb);
  /* Draw one line of text at (x, baseline). */
  void (*draw_text)(void *user, int x, int baseline, const char *text,
                    size_t len, int font_px, uint32_t argb);
} td_web_painter;

/* Lay out and paint a document into a viewport of `viewport_w` logical pixels.
 * Returns 0 on success and stores the content height in *height_out when it is
 * not NULL.  Block layout plus inline text runs; flex containers are laid out
 * as blocks (documented limitation until the flex pass lands). */
int td_web_paint(const td_web_node *root, const td_web_stylesheet *sheet,
                 int viewport_w, const td_web_painter *painter, void *user,
                 int *height_out);

/* ---- document loader (P1) --------------------------------------------- */

typedef struct td_web_document {
  td_web_node *root;
  td_web_stylesheet *sheet;
  char **scripts;      /* concatenated external + inline script sources */
  size_t script_count;
} td_web_document;

/* Load an HTML file, its <link rel=stylesheet> files, <style> blocks and
 * <script src> files (same directory only; no network).  Returns NULL and
 * fills err on failure. */
td_web_document *td_web_load(const char *html_path, char *err, size_t err_cap);
void td_web_document_free(td_web_document *doc);

#ifdef __cplusplus
}
#endif

#endif /* TD_WEB_H */