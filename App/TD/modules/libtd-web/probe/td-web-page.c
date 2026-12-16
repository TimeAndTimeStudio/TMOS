/* td-web-page.c — load a real page with libtd-web and print what the native
 * engine sees: DOM, stylesheet, scripts and the laid-out text lines.
 *
 * Usage: td-web-page PAGE.html [viewport_width]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-web.h"
#include "td-web-js.h"

struct line {
  int y;
  int x;
  int font;
  uint32_t argb;
  char text[128];
};

struct rec {
  struct line lines[512];
  int count;
  int fills;
};

static void on_fill(void *user, td_web_rect r, uint32_t argb) {
  struct rec *rec = user;
  (void)r;
  (void)argb;
  rec->fills++;
}

static void on_text(void *user, int x, int baseline, const char *text,
                    size_t len, int font_px, uint32_t argb) {
  struct rec *rec = user;
  if (rec->count >= (int)(sizeof(rec->lines) / sizeof(rec->lines[0]))) {
    return;
  }
  struct line *l = &rec->lines[rec->count++];
  l->y = baseline;
  l->x = x;
  l->font = font_px;
  l->argb = argb;
  size_t n = len < sizeof(l->text) - 1 ? len : sizeof(l->text) - 1;
  memcpy(l->text, text, n);
  l->text[n] = '\0';
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s PAGE.html [width]\n", argv[0]);
    return 2;
  }
  int width = argc > 2 ? atoi(argv[2]) : 1000;
  char err[192] = "";
  td_web_document *doc = td_web_load(argv[1], err, sizeof(err));
  if (doc == NULL) {
    fprintf(stderr, "load failed: %s\n", err);
    return 1;
  }

  size_t divs = td_web_dom_count(doc->root, "div");
  size_t buttons = td_web_dom_count(doc->root, "button");
  size_t links = td_web_dom_count(doc->root, "a");
  printf("dom: div=%zu button=%zu a=%zu\n", divs, buttons, links);
  printf("css: rules=%zu\n", doc->sheet != NULL ? doc->sheet->count : 0);
  size_t script_bytes = 0;
  for (size_t i = 0; i < doc->script_count; i++) {
    script_bytes += strlen(doc->scripts[i]);
  }
  printf("js: scripts=%zu bytes=%zu\n", doc->script_count, script_bytes);

  const td_web_node *title = td_web_dom_by_id(doc->root, "app-grid");
  if (title == NULL) {
    title = td_web_dom_by_class(doc->root, "app-grid");
  }
  printf("grid: %s\n", title != NULL ? (title->name != NULL ? title->name : "?")
                                      : "(missing)");

  if (getenv("TD_WEB_RUN") != NULL) {
    char log[2048] = "";
    const char *only = getenv("TD_WEB_ONLY_SCRIPT");
    if (only != NULL) {
      size_t idx = (size_t)atoi(only);
      char jerr[192] = "";
      int rc = idx < doc->script_count
                   ? td_web_js_run_dom(doc, doc->scripts[idx],
                                       strlen(doc->scripts[idx]), log,
                                       sizeof(log), jerr, sizeof(jerr))
                   : -1;
      printf("only[%zu]: rc=%d err=%s\n", idx, rc, jerr);
      td_web_document_free(doc);
      return 0;
    }
    char jerr[192] = "";
    int rc = td_web_js_run_document(doc, log, sizeof(log), jerr, sizeof(jerr));
    printf("js: rc=%d err=%s scripts=%zu\n", rc, jerr, doc->script_count);
    if (log[0] != '\0') {
      printf("log: %.200s\n", log);
    }
  }

  if (getenv("TD_WEB_DUMP") != NULL) {
    const td_web_node *g = td_web_dom_by_id(doc->root, "grid");
    printf("grid=%p\n", (const void *)g);
    if (g != NULL) {
      printf("grid children=%zu count(article)=%zu\n",
             (size_t)(g->first_child != NULL), td_web_dom_count(g, "article"));
      for (const td_web_node *c = g->first_child; c != NULL;
           c = c->next_sibling) {
        char txt[128] = "";
        td_web_dom_text(c, txt, sizeof(txt));
        printf("child tag=%s text=[%.80s]\n", c->name != NULL ? c->name : "?",
               txt);
      }
    }
  }

  if (getenv("TD_WEB_NO_PAINT") != NULL) {
    printf("done (no paint)\n");
    td_web_document_free(doc);
    return 0;
  }

  struct rec rec;
  memset(&rec, 0, sizeof(rec));
  td_web_painter painter = {on_fill, on_text};
  int height = 0;
  if (td_web_paint(doc->root, doc->sheet, width, &painter, &rec, &height) !=
      0) {
    fprintf(stderr, "paint failed\n");
    td_web_document_free(doc);
    return 1;
  }
  printf("layout: width=%d height=%d fills=%d lines=%d\n", width, height,
         rec.fills, rec.count);
  for (int i = 0; i < rec.count && i < 24; i++) {
    printf("line y=%d x=%d font=%d #%08X %s\n", rec.lines[i].y, rec.lines[i].x,
           rec.lines[i].font, rec.lines[i].argb, rec.lines[i].text);
  }
  td_web_document_free(doc);
  return 0;
}