/* test-clipboard-ui.c — clipboard history panel model (phase M7, pure fixture). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  td_clipui *c = td_clipui_create();
  CHECK(c != NULL);
  CHECK_EQ_INT((int)td_clipui_count(c), 0);
  CHECK(td_clipui_text(c, 0) == NULL);
  CHECK(td_clipui_mime(c, 0) == NULL);
  CHECK_EQ_INT(td_clipui_pinned(c, 0), -1);

  /* --- publish validation --- */
  CHECK_EQ_INT(td_clipui_publish(NULL, "text/plain", "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", ""), TD_ERR_INVALID);
  char big[TD_CLIPUI_TEXT_MAX + 8];
  memset(big, 'a', sizeof(big) - 1);
  big[sizeof(big) - 1] = '\0';
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", big), TD_ERR_INVALID);
  CHECK_EQ_INT((int)td_clipui_count(c), 0);

  /* --- newest first, default mime, explicit mime --- */
  CHECK_EQ_INT(td_clipui_publish(c, NULL, "one"), TD_OK);
  CHECK_EQ_INT(td_clipui_publish(c, "text/html", "two"), TD_OK);
  CHECK_EQ_INT((int)td_clipui_count(c), 2);
  CHECK(strcmp(td_clipui_text(c, 0), "two") == 0);
  CHECK(strcmp(td_clipui_text(c, 1), "one") == 0);
  CHECK(strcmp(td_clipui_mime(c, 0), "text/html") == 0);
  CHECK(strcmp(td_clipui_mime(c, 1), "text/plain") == 0);

  /* --- dedupe moves an existing text to the top, keeping its pin --- */
  CHECK_EQ_INT(td_clipui_pin(c, 1, 1), TD_OK); /* pin "one" */
  CHECK_EQ_INT(td_clipui_pinned(c, 1), 1);
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", "one"), TD_OK);
  CHECK_EQ_INT((int)td_clipui_count(c), 2);
  CHECK(strcmp(td_clipui_text(c, 0), "one") == 0);
  CHECK(strcmp(td_clipui_text(c, 1), "two") == 0);
  CHECK_EQ_INT(td_clipui_pinned(c, 0), 1);

  /* --- pin validation --- */
  CHECK_EQ_INT(td_clipui_pin(c, 9, 1), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipui_pinned(c, 9), -1);

  /* --- cap drops the oldest unpinned entry --- */
  char buf[64];
  for (int i = 0; i < TD_CLIPUI_MAX + 4; i++) {
    snprintf(buf, sizeof(buf), "extra-%d", i);
    CHECK_EQ_INT(td_clipui_publish(c, "text/plain", buf), TD_OK);
  }
  CHECK_EQ_INT((int)td_clipui_count(c), TD_CLIPUI_MAX);
  CHECK(strcmp(td_clipui_text(c, 0), "extra-19") == 0);
  /* "one" is pinned and still present; "two" was dropped as oldest unpinned. */
  int found_one = 0;
  int found_two = 0;
  for (uint32_t i = 0; i < td_clipui_count(c); i++) {
    if (strcmp(td_clipui_text(c, i), "one") == 0) {
      found_one = 1;
    }
    if (strcmp(td_clipui_text(c, i), "two") == 0) {
      found_two = 1;
    }
  }
  CHECK(found_one);
  CHECK(!found_two);

  /* --- clear keeps pinned entries only --- */
  CHECK_EQ_INT(td_clipui_clear(c), TD_OK);
  CHECK_EQ_INT((int)td_clipui_count(c), 1);
  CHECK(strcmp(td_clipui_text(c, 0), "one") == 0);

  /* --- all-pinned at the cap refuses a new copy --- */
  td_clipui_destroy(c);
  c = td_clipui_create();
  CHECK(c != NULL);
  for (int i = 0; i < TD_CLIPUI_MAX; i++) {
    snprintf(buf, sizeof(buf), "pin-%d", i);
    CHECK_EQ_INT(td_clipui_publish(c, "text/plain", buf), TD_OK);
    CHECK_EQ_INT(td_clipui_pin(c, 0, 1), TD_OK);
  }
  CHECK_EQ_INT((int)td_clipui_count(c), TD_CLIPUI_MAX);
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", "nope"), TD_ERR_BUSY);
  CHECK_EQ_INT((int)td_clipui_count(c), TD_CLIPUI_MAX);

  /* --- selection + move wrap-around --- */
  CHECK_EQ_INT(td_clipui_selected(c), -1);
  CHECK_EQ_INT(td_clipui_select(c, 2), TD_OK);
  CHECK_EQ_INT(td_clipui_selected(c), 2);
  CHECK_EQ_INT(td_clipui_move(c, 1), 3);
  CHECK_EQ_INT(td_clipui_move(c, -4), TD_CLIPUI_MAX - 1);
  CHECK_EQ_INT(td_clipui_move(c, 1), 0);
  CHECK_EQ_INT(td_clipui_select(c, 99), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipui_selected(c), 0);

  /* --- activate copies the selected text --- */
  CHECK_EQ_INT(td_clipui_activate(c, buf, sizeof(buf)), TD_OK);
  CHECK(strcmp(buf, td_clipui_text(c, 0)) == 0);
  CHECK_EQ_INT(td_clipui_activate(NULL, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipui_activate(c, NULL, 0), TD_ERR_INVALID);
  td_clipui_destroy(c);

  c = td_clipui_create();
  CHECK(c != NULL);
  CHECK_EQ_INT(td_clipui_activate(c, buf, sizeof(buf)), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipui_move(c, 1), -1);
  CHECK_EQ_INT(td_clipui_clear(c), TD_OK);

  /* --- label flattens line breaks and truncates --- */
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain", "a\tb\nc"), TD_OK);
  CHECK_EQ_INT(td_clipui_label(c, 0, buf, sizeof(buf)), 5);
  CHECK(strcmp(buf, "a b c") == 0);
  CHECK_EQ_INT(td_clipui_publish(c, "text/plain",
                                 "0123456789abcdefghij"), TD_OK);
  CHECK_EQ_INT(td_clipui_label(c, 0, buf, 8), 20);
  CHECK(strcmp(buf, "0123...") == 0);
  CHECK_EQ_INT(td_clipui_label(c, 0, buf, 4), 20);
  CHECK(strcmp(buf, "...") == 0);
  CHECK_EQ_INT(td_clipui_label(c, 5, buf, sizeof(buf)), -1);
  CHECK_EQ_INT(td_clipui_label(NULL, 0, buf, sizeof(buf)), -1);

  td_clipui_destroy(c);
  td_clipui_destroy(NULL); /* tolerated */

  if (g_failures != 0) {
    fprintf(stderr, "test-clipboard-ui: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-clipboard-ui: ok\n");
  return 0;
}
