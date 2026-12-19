#include <stdlib.h>
#include <unistd.h>
/* test-web.c — tokenizer, entity and DOM tests for libtd-web (P0/P1). */
#include <stdio.h>
#include <string.h>

#include "td-core.h"
#include "td-web.h"
#include "td-web-js.h"
#include "test.h"

struct tok_stats {
  size_t starts;
  size_t ends;
  size_t texts;
  size_t comments;
  char first_tag[32];
  size_t attrs;
};

static int on_tok(const td_web_token *tok, void *user) {
  struct tok_stats *s = user;
  if (tok->type == TD_WEB_TOKEN_START) {
    s->starts++;
    s->attrs += tok->attr_count;
    if (s->first_tag[0] == '\0') {
      snprintf(s->first_tag, sizeof(s->first_tag), "%s", tok->name);
    }
  } else if (tok->type == TD_WEB_TOKEN_END) {
    s->ends++;
  } else if (tok->type == TD_WEB_TOKEN_TEXT) {
    s->texts++;
  } else if (tok->type == TD_WEB_TOKEN_COMMENT) {
    s->comments++;
  }
  return 0;
}

static void test_tokens(void) {
  const char *doc =
      "<!DOCTYPE html><div id=\"a\" class='b c'><p>Hi &amp; bye</p><!-- note "
      "--><br><img src=x></div>";
  struct tok_stats s;
  memset(&s, 0, sizeof(s));
  size_t n = td_web_html_tokens(doc, strlen(doc), on_tok, &s);
  CHECK(n >= 9);
  CHECK_EQ_INT((int)s.starts, 4); /* div p br img */
  CHECK_EQ_INT((int)s.ends, 2); /* </p> </div> */
  CHECK_EQ_INT((int)s.comments, 1);
  CHECK(strcmp(s.first_tag, "div") == 0);
  CHECK_EQ_INT((int)s.attrs, 3); /* div id + class, img src */
}

static void test_entities(void) {
  char out[64];
  size_t n = td_web_entity_decode("a &amp; b &lt;c&gt; &#65;&#x42; &bogus;",
                                40,
                                  out, sizeof(out));
  CHECK(n > 0);
  CHECK(strcmp(out, "a & b <c> AB &bogus;") == 0);
  n = td_web_entity_decode("&#x1F600;", 9, out, sizeof(out));
  CHECK_EQ_INT((int)n, 4);
  CHECK(memcmp(out, "\xF0\x9F\x98\x80", 4) == 0);
}

static void test_dom(void) {
  const char *doc =
      "<div id=\"main\" class=\"root wide\"><p>Hello &amp; <b>world</b></p>"
      "<ul><li class=\"item\">one</li><li class=\"item\">two</li></ul>"
      "<script>if (a < b) { x(); }</script></div>";
  td_web_node *root = td_web_dom_parse(doc, strlen(doc));
  CHECK(root != NULL);
  td_web_node *main = td_web_dom_by_id(root, "main");
  CHECK(main != NULL);
  CHECK(main->class_name != NULL && strcmp(main->class_name, "root wide") == 0);
  CHECK_EQ_INT((int)td_web_dom_count(root, "li"), 2);
  CHECK_EQ_INT((int)td_web_dom_count(root, "script"), 1);
  td_web_node *item = td_web_dom_by_class(root, "item");
  CHECK(item != NULL);
  char text[64];
  td_web_dom_text(item, text, sizeof(text));
  CHECK(strcmp(text, "one") == 0);

  char js[64];
  td_web_dom_text(td_web_dom_by_class(root, "root"), js, sizeof(js));
  CHECK(strstr(js, "Hello & world") != NULL);

  td_web_dom_free(root);
}

static void test_css(void) {
  const char *css =
      "/* theme */\n"
      "h1, .title { color: red; margin: 4px }\n"
      "div p { color: blue }\n"
      "p { color: black !important }\n"
      "@media (max-width: 10px) { body { color: pink } }\n"
      ".card:hover { color: gray }\n";
  td_web_stylesheet *sheet = td_web_css_parse(css, strlen(css));
  CHECK(sheet != NULL);
  if (sheet == NULL) {
    return;
  }

  const char *doc = "<div id=\"x\" class=\"card\"><p class=\"title\">hi</p>"
                    "<span>s</span></div>";
  td_web_node *root = td_web_dom_parse(doc, strlen(doc));
  CHECK(root != NULL);
  td_web_node *para = td_web_dom_by_class(root, "title");
  CHECK(para != NULL);
  td_web_node *span = td_web_dom_count(root, "span") == 1
                          ? td_web_dom_by_class(root, "card")->first_child
                                ->next_sibling
                          : NULL;
  CHECK(span != NULL);

  td_web_decl out[32];
  size_t n = td_web_css_cascade(sheet, para, out, 32);
  CHECK(n >= 3);
  CHECK(td_web_css_lookup(out, n, "color") != NULL);
  CHECK(strcmp(td_web_css_lookup(out, n, "color"), "black") == 0);
  CHECK(strcmp(td_web_css_lookup(out, n, "margin"), "4px") == 0);

  /* span matches none of the tag/class rules above. */
  n = td_web_css_cascade(sheet, span, out, 32);
  CHECK_EQ_INT((int)n, 0);
  CHECK(td_web_css_lookup(out, n, "color") == NULL);

  /* Unsupported pseudo selectors never match. */
  CHECK(td_web_selector_match(".card:hover", para) == 0);
  CHECK(td_web_selector_match("div p", para) == 1);
  CHECK(td_web_selector_match("div > p", para) == 0);
  CHECK(td_web_selector_match("#x p", para) == 1);

  /* Inline style declarations parse and win by being applied last. */
  td_web_decl *inline_decls = NULL;
  size_t inline_count = td_web_css_parse_decls("color: purple; padding:2px",
                                               strlen("color: purple; padding:2px"),
                                               &inline_decls);
  CHECK_EQ_INT((int)inline_count, 2);
  CHECK(strcmp(td_web_css_lookup(inline_decls, inline_count, "color"),
               "purple") == 0);
  td_web_css_decls_free(inline_decls, inline_count);

  td_web_dom_free(root);
  td_web_css_free(sheet);
}

struct rec_paint {
  int fills;
  int max_fill_w;
  int fills100;
  int min_x100;
  int max_x100;
  int pos_ok;
  int abs_ok;
  int texts;
  td_web_rect last_fill;
  int last_baseline;
  uint32_t last_argb;
  char seen[256];
};

static void rec_fill(void *user, td_web_rect r, uint32_t argb) {
  struct rec_paint *rec = user;
  rec->fills++;
  if (r.w > rec->max_fill_w) {
    rec->max_fill_w = r.w;
  }
  if (r.x >= 30 && r.y >= 10) {
    rec->pos_ok++;
  }
  if (r.x >= 50 && r.y >= 20) {
    rec->abs_ok++;
  }
  if (r.w >= 100 && r.w <= 110) {
    if (rec->fills100 == 0 || r.x < rec->min_x100) rec->min_x100 = r.x;
    if (rec->fills100 == 0 || r.x > rec->max_x100) rec->max_x100 = r.x;
    rec->fills100++;
  }
  rec->last_fill = r;
  (void)argb;
}

static void rec_text(void *user, int x, int baseline, const char *text,
                     size_t len, int font_px, uint32_t argb) {
  struct rec_paint *rec = user;
  (void)x;
  (void)font_px;
  rec->texts++;
  rec->last_baseline = baseline;
  rec->last_argb = argb;
  size_t used = strlen(rec->seen);
  if (used + len + 2 < sizeof(rec->seen)) {
    if (used > 0) {
      rec->seen[used++] = ' ';
    }
    memcpy(rec->seen + used, text, len);
    rec->seen[used + len] = '\0';
  }
}

static void test_layout(void) {
  const char *css =
      "body { background: #101010 }\n"
      ".card { background: #202020; padding: 8px; border: 2px }\n"
      ".title { font-size: 20px; color: #ffffff }\n"
      ".hidden { display: none }\n";
  td_web_stylesheet *sheet = td_web_css_parse(css, strlen(css));
  CHECK(sheet != NULL);
  const char *doc =
      "<div class=\"card\"><h1 class=\"title\">Hello</h1>"
      "<p>World</p><span class=\"hidden\">nope</span></div>";
  td_web_node *root = td_web_dom_parse(doc, strlen(doc));
  CHECK(root != NULL);
  if (sheet == NULL || root == NULL) {
    td_web_css_free(sheet);
    td_web_dom_free(root);
    return;
  }

  struct rec_paint rec;
  memset(&rec, 0, sizeof(rec));
  td_web_painter painter = {rec_fill, rec_text};
  int height = 0;
  CHECK_EQ_INT(td_web_paint(root, sheet, 400, &painter, &rec, &height), 0);
  CHECK(height > 0);
  CHECK(rec.texts == 2);
  CHECK(strstr(rec.seen, "Hello") != NULL);
  CHECK(strstr(rec.seen, "World") != NULL);
  CHECK(strstr(rec.seen, "nope") == NULL);
  CHECK(rec.fills >= 5); /* card background + 4 borders */
  CHECK(rec.last_fill.w <= 400);
  CHECK(rec.last_baseline > 0);
  CHECK_EQ_INT((int)(rec.last_argb >> 24), 0xFF);

  /* Narrow viewport must not crash and must still paint both texts. */
  memset(&rec, 0, sizeof(rec));
  CHECK_EQ_INT(td_web_paint(root, sheet, 60, &painter, &rec, &height), 0);
  CHECK(rec.texts >= 2);

  td_web_css_free(sheet);
  td_web_dom_free(root);
}

static void test_js_parse(void) {
  const char *src =
      "var x = 1 + 2 * 3;\n"
      "function add(a, b) { return a + b; }\n"
      "if (x > 5) { console.log('big', x); } else { x = 0; }\n"
      "for (var i = 0; i < 3; i = i + 1) { x += i; }\n"
      "var o = { a: 1, b: 2 };\n"
      "var arr = [1, 2, 3];\n";
  char err[192] = "";
  td_js_node *prog = td_web_js_parse(src, strlen(src), err, sizeof(err));
  CHECK(prog != NULL);
  if (prog == NULL) {
    fprintf(stderr, "js parse: %s\n", err);
    return;
  }
  CHECK_EQ_INT((int)prog->type, (int)TD_JS_PROGRAM);
  CHECK_EQ_INT((int)prog->nkids, 6);

  td_js_node *var = prog->kids[0];
  CHECK_EQ_INT((int)var->nkids, 1); /* block with one declaration */
  td_js_node *decl = var->kids[0];
  CHECK_EQ_INT((int)decl->type, (int)TD_JS_VAR);
  CHECK(strcmp(decl->name, "x") == 0);
  td_js_node *init = decl->kids[0];
  CHECK(strcmp(init->op, "+") == 0);
  CHECK(strcmp(init->kids[1]->op, "*") == 0);

  td_js_node *fn = prog->kids[1];
  CHECK_EQ_INT((int)fn->type, (int)TD_JS_FUNC);
  CHECK(strcmp(fn->name, "add") == 0);
  CHECK_EQ_INT((int)fn->nkids, 3); /* a, b, body */

  td_js_node *iff = prog->kids[2];
  CHECK_EQ_INT((int)iff->type, (int)TD_JS_IF);
  CHECK_EQ_INT((int)iff->nkids, 3);

  td_js_node *loop = prog->kids[3];
  CHECK_EQ_INT((int)loop->type, (int)TD_JS_FOR);
  CHECK_EQ_INT((int)loop->nkids, 4);

  td_js_node *obj = prog->kids[4]->kids[0]->kids[0];
  CHECK_EQ_INT((int)obj->type, (int)TD_JS_OBJECT);
  CHECK_EQ_INT((int)obj->nkids, 2);
  CHECK(strcmp(obj->keys[0], "a") == 0);
  CHECK(strcmp(obj->keys[1], "b") == 0);

  td_js_node *arr = prog->kids[5]->kids[0]->kids[0];
  CHECK_EQ_INT((int)arr->type, (int)TD_JS_ARRAY);
  CHECK_EQ_INT((int)arr->nkids, 3);

  td_web_js_free(prog);

  /* Modern syntax the app pages use: arrows, templates, spread, string keys,
   * async/await and the fetch response shape. */
  const char *modern =
      "async function api(url, options = {}) {"
      "  const response = await fetch(url, { ...options, headers: {"
      "    ...(options.body ? { 'Content-Type': 'application/json' } : {}),"
      "    ...(options.headers || {}) } });"
      "  return response;"
      "}"
      "const twice = (a) => a * 2;"
      "const name = 'x';"
      "api('/api/apps');";
  CHECK(td_web_js_parse(modern, strlen(modern), err, sizeof(err)) != NULL);

  /* Syntax errors are reported, not crashed on. */
  const char *bad = "var = ;";
  CHECK(td_web_js_parse(bad, strlen(bad), err, sizeof(err)) == NULL);
  CHECK(err[0] != '\0');
}

static void test_js_run(void) {
  char log[512];
  char err[192];
  const char *fact =
      "function fact(n) { if (n <= 1) { return 1; } return n * fact(n - 1); }"
      "var r = fact(5);"
      "console.log('fact', r);";
  CHECK_EQ_INT(td_web_js_run(fact, strlen(fact), log, sizeof(log), err,
                             sizeof(err)),
               0);
  CHECK(strstr(log, "fact 120") != NULL);

  const char *mixed =
      "var s = 0;"
      "for (var i = 0; i < 5; i = i + 1) { s += i; }"
      "var o = { a: 2, b: 3 };"
      "var arr = [1, 2, 3];"
      "console.log(s + o.a + arr.length, 'x' + 1);";
  CHECK_EQ_INT(td_web_js_run(mixed, strlen(mixed), log, sizeof(log), err,
                             sizeof(err)),
               0);
  CHECK(strstr(log, "15 x1") != NULL);

  const char *loops =
      "var n = 0;"
      "while (true) { n = n + 1; if (n >= 3) { break; } }"
      "console.log(n);";
  CHECK_EQ_INT(td_web_js_run(loops, strlen(loops), log, sizeof(log), err,
                             sizeof(err)),
               0);
  CHECK(strstr(log, "3") != NULL);

  const char *tmpl =
      "const twice = (a) => a * 2;"
      "const name = 'x';"
      "console.log(`${name}=${twice(3)}`);";
  CHECK_EQ_INT(td_web_js_run(tmpl, strlen(tmpl), log, sizeof(log), err,
                             sizeof(err)),
               0);
  CHECK(strstr(log, "x=6") != NULL);

  CHECK_EQ_INT(td_web_js_run("var x = ;", 10, log, sizeof(log), err,
                             sizeof(err)),
               -1);
  CHECK(err[0] != '\0');
}

static void test_dom_fixture(void) {
  char tmpl[] = "/tmp/td-web-page.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return;
  }
  char html_path[512];
  snprintf(html_path, sizeof(html_path), "%s/index.html", dir);
  FILE *f = fopen(html_path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>.loud{color:#ff0000}</style></head><body>"
          "<div id=\"out\">stale</div>"
          "<script>document.getElementById('out').textContent = 'fresh ' + "
          "(2 + 3);</script></body></html>",
          f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(html_path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc == NULL) {
    remove(html_path);
    rmdir(dir);
    return;
  }
  char log[128] = "";
  for (size_t i = 0; i < doc->script_count; i++) {
    char jerr[128] = "";
    CHECK_EQ_INT(td_web_js_run_dom(doc, doc->scripts[i],
                                   strlen(doc->scripts[i]), log, sizeof(log),
                                   jerr, sizeof(jerr)),
                 0);
  }
  td_web_node *out = td_web_dom_by_id(doc->root, "out");
  CHECK(out != NULL);
  char text[64] = "";
  td_web_dom_text(out, text, sizeof(text));
  CHECK(strcmp(text, "fresh 5") == 0);

  struct rec_paint rec;
  memset(&rec, 0, sizeof(rec));
  td_web_painter painter = {rec_fill, rec_text};
  int height = 0;
  CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec,
                            &height),
               0);
  CHECK(strstr(rec.seen, "fresh 5") != NULL);
  CHECK(height > 0);

  td_web_document_free(doc);
  remove(html_path);
  rmdir(dir);
}

static void test_percent_width(void) {
  const char *css = "width:50%; height:25%; overflow:hidden";
  td_web_decl *decls = NULL;
  size_t count = td_web_css_parse_decls(css, strlen(css), &decls);
  CHECK(count >= 3);
  td_web_style st;
  td_web_style_init(&st, NULL);
  td_web_style_apply(&st, decls, count);
  CHECK_EQ_INT(st.width_pct, 50);
  CHECK_EQ_INT(st.height_pct, 25);
  CHECK_EQ_INT(st.overflow_hidden, 1);
  td_web_css_decls_free(decls, count);

  char tmpl[] = "/tmp/td-web-pct.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return;
  }
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>div{width:50%;border:2px solid #ffffff}"
          "</style></head><body><div>x</div></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    struct rec_paint rec;
    memset(&rec, 0, sizeof(rec));
    td_web_painter painter = {rec_fill, rec_text};
    CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec, NULL),
                 TD_OK);
    CHECK(rec.max_fill_w >= 200 && rec.max_fill_w <= 210);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

static void test_dom_events(void) {
  char tmpl[] = "/tmp/td-web-events.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return;
  }
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><body><button id=\"b\">x</button>"
          "<div id=\"out\">old</div><script>"
          "let n = 0;"
          "document.getElementById('b').addEventListener('click', () => {"
          "  n += 7; document.getElementById('out').textContent = 'n=' + n;"
          "});"
          "document.getElementById('b').click();"
          "</script></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    char log[128] = "";
    for (size_t i = 0; i < doc->script_count; i++) {
      char jerr[128] = "";
      CHECK_EQ_INT(td_web_js_run_dom(doc, doc->scripts[i],
                                     strlen(doc->scripts[i]), log, sizeof(log),
                                     jerr, sizeof(jerr)), 0);
    }
    td_web_node *out = td_web_dom_by_id(doc->root, "out");
    CHECK(out != NULL);
    char text[64] = "";
    td_web_dom_text(out, text, sizeof(text));
    CHECK(strcmp(text, "n=7") == 0);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

static void test_overflow_clip(void) {
  char tmpl[] = "/tmp/td-web-clip.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) return;
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>"
          "#box{width:100px;height:50px;overflow:hidden}"
          "#inner{width:200px;height:200px;border:2px solid #ffffff}"
          "</style></head><body><div id=\"box\"><div id=\"inner\">x"
          "</div></div></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    struct rec_paint rec;
    memset(&rec, 0, sizeof(rec));
    td_web_painter painter = {rec_fill, rec_text};
    CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec, NULL),
                 TD_OK);
    CHECK(rec.max_fill_w > 0);
    CHECK(rec.max_fill_w <= 104);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

static void test_flex_row(void) {
  char tmpl[] = "/tmp/td-web-flex.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) return;
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>#row{display:flex}"
          ".item{width:100px;height:20px;border:2px solid #ffffff}"
          "</style></head><body><div id=\"row\">"
          "<div class=\"item\">a</div><div class=\"item\">b</div>"
          "</div></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    struct rec_paint rec;
    memset(&rec, 0, sizeof(rec));
    td_web_painter painter = {rec_fill, rec_text};
    CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec, NULL),
                 TD_OK);
    CHECK(rec.fills100 >= 2);
    CHECK(rec.max_x100 > rec.min_x100);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

static void test_position_relative(void) {
  char tmpl[] = "/tmp/td-web-rel.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) return;
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>#rel{position:relative;left:30px;top:10px;"
          "width:100px;height:30px;border:2px solid #ffffff}"
          "</style></head><body><div id=\"rel\">x</div></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    struct rec_paint rec;
    memset(&rec, 0, sizeof(rec));
    td_web_painter painter = {rec_fill, rec_text};
    CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec, NULL),
                 TD_OK);
    CHECK(rec.pos_ok > 0);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

static void test_position_absolute(void) {
  char tmpl[] = "/tmp/td-web-abs.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) return;
  char path[512];
  snprintf(path, sizeof(path), "%s/index.html", dir);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("<html><head><style>#abs{position:absolute;left:50px;top:20px;"
          "width:100px;height:30px;border:2px solid #ffffff}"
          "</style></head><body><div id=\"abs\">x</div></body></html>", f);
    fclose(f);
  }
  char err[192] = "";
  td_web_document *doc = td_web_load(path, err, sizeof(err));
  CHECK(doc != NULL);
  if (doc != NULL) {
    struct rec_paint rec;
    memset(&rec, 0, sizeof(rec));
    td_web_painter painter = {rec_fill, rec_text};
    CHECK_EQ_INT(td_web_paint(doc->root, doc->sheet, 400, &painter, &rec, NULL),
                 TD_OK);
    CHECK(rec.abs_ok > 0);
    td_web_document_free(doc);
  }
  remove(path);
  rmdir(dir);
}

int main(void) {
  const td_module_info *info = td_web_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_WEB_ABI_VERSION),
               0);
  {
    td_module_info bad = *info;
    bad.abi_version = TD_WEB_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_WEB_ABI_VERSION) != 0);
  }
  CHECK_EQ_INT(td_web_selftest(), 0);

  test_tokens();
  test_entities();
  test_dom();
  test_css();
  test_layout();
  test_js_parse();
  test_js_run();
  test_dom_fixture();
  test_dom_events();
  test_percent_width();
  test_overflow_clip();
  test_flex_row();
  test_position_relative();
  test_position_absolute();

  if (g_failures != 0) {
    fprintf(stderr, "test-web: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-web: ok\n");
  return 0;
}