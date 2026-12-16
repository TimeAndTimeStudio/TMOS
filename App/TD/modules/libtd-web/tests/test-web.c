/* test-web.c — tokenizer, entity and DOM tests for libtd-web (P0/P1). */
#include <stdio.h>
#include <string.h>

#include "td-core.h"
#include "td-web.h"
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

  if (g_failures != 0) {
    fprintf(stderr, "test-web: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-web: ok\n");
  return 0;
}