/* test-wayland-clipboard.c — server-owned clipboard/primary-selection store
 * (phase M7, pure fixture). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-wayland.h"

int main(void) {
  /* NULL safety. */
  td_clipboard_destroy(NULL);
  CHECK_EQ_INT(td_clipboard_clear(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT((int)td_clipboard_mime_count(NULL, 0), 0);
  CHECK_EQ_INT((int)td_clipboard_history_count(NULL), 0);

  td_clipboard *cb = td_clipboard_create();
  CHECK(cb != NULL);
  if (cb == NULL) {
    return 1;
  }

  /* Regular selection: set + get + mime table. */
  const char *hello = "hello clipboard";
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain;charset=utf-8", hello,
                                strlen(hello)),
               TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), 1);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 1), 0);

  char mime[TD_CLIPBOARD_MIME_MAX];
  CHECK_EQ_INT(td_clipboard_mime_at(cb, 0, 0, mime, sizeof(mime)), TD_OK);
  CHECK(strcmp(mime, "text/plain;charset=utf-8") == 0);
  CHECK_EQ_INT(td_clipboard_mime_at(cb, 0, 1, mime, sizeof(mime)),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipboard_mime_at(cb, 0, 0, NULL, 0), TD_ERR_INVALID);

  char out[64];
  size_t out_len = 0;
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain;charset=utf-8", out,
                                sizeof(out), &out_len),
               TD_OK);
  CHECK(strcmp(out, hello) == 0);
  CHECK_EQ_INT((int)out_len, (int)strlen(hello));

  /* Missing mime / primary / too-small buffer. */
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "image/png", out, sizeof(out), NULL),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipboard_get(cb, 1, "text/plain;charset=utf-8", out,
                                sizeof(out), NULL),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain;charset=utf-8", out, 4,
                                &out_len),
               TD_ERR_IO);
  CHECK_EQ_INT((int)out_len, (int)strlen(hello));
  CHECK_EQ_INT(td_clipboard_get(NULL, 0, "text/plain", out, sizeof(out), NULL),
               TD_ERR_INVALID);

  /* Multiple mime types; replacing one keeps the table size. */
  const char png[4] = {1, 2, 3, 4};
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "image/png", png, sizeof(png)), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), 2);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "image/png", png, sizeof(png)), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), 2);
  unsigned char bin[8];
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "image/png", bin, sizeof(bin), &out_len),
               TD_OK);
  CHECK_EQ_INT((int)out_len, 4);
  CHECK(memcmp(bin, png, 4) == 0);

  /* Table capacity: 8 mimes max. */
  char name[32];
  for (int i = 2; i < TD_CLIPBOARD_MAX_MIME; i++) {
    snprintf(name, sizeof(name), "application/x-td-%d", i);
    CHECK_EQ_INT(td_clipboard_set(cb, 0, name, "x", 1), TD_OK);
  }
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), TD_CLIPBOARD_MAX_MIME);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "application/x-td-overflow", "x", 1),
               TD_ERR_NOMEM);

  /* Primary selection is independent. */
  CHECK_EQ_INT(td_clipboard_set(cb, 1, "text/plain", "primary", 7), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 1), 1);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), TD_CLIPBOARD_MAX_MIME);
  CHECK_EQ_INT(td_clipboard_get(cb, 1, "text/plain", out, sizeof(out), NULL),
               TD_OK);
  CHECK(strcmp(out, "primary") == 0);

  /* Invalid arguments and oversize data. */
  CHECK_EQ_INT(td_clipboard_set(NULL, 0, "text/plain", "x", 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "", "x", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, NULL, "x", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain", NULL, 5),
               TD_ERR_INVALID);
  char tiny[2] = {0, 0};
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain", tiny,
                                (size_t)TD_CLIPBOARD_MAX_DATA + 1),
               TD_ERR_INVALID);
  /* len == 0 with NULL data is an empty but present entry. */
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain;charset=utf-8", NULL, 0),
               TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), TD_CLIPBOARD_MAX_MIME);

  /* Clear one selection, keep the other. */
  CHECK_EQ_INT(td_clipboard_clear(cb, 0), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 0), 0);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 1), 1);
  CHECK_EQ_INT(td_clipboard_clear(cb, 1), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_mime_count(cb, 1), 0);
  td_clipboard_destroy(cb);

  /* Text history: newest first, consecutive dedupe, non-text ignored. */
  cb = td_clipboard_create();
  CHECK(cb != NULL);
  if (cb == NULL) {
    return 1;
  }
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 0);

  const char *one = "one";
  const char *two = "two";
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain;charset=utf-8", one, 3),
               TD_OK);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 1);
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain;charset=utf-8", two, 3),
               TD_OK);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 2);
  /* Same text again collapses. */
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain;charset=utf-8", two, 3),
               TD_OK);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 2);
  /* Non-text selections do not enter the history. */
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "image/png", png, 4), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 2);
  /* Primary text does not enter the regular history either. */
  CHECK_EQ_INT(td_clipboard_set(cb, 1, "text/plain", "p", 1), TD_OK);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 2);

  char hpreview[TD_CLIPBOARD_PREVIEW_MAX];
  char hmime[TD_CLIPBOARD_MIME_MAX];
  size_t hsize = 0;
  CHECK_EQ_INT(td_clipboard_history_at(cb, 0, hmime, sizeof(hmime), hpreview,
                                       sizeof(hpreview), &hsize),
               TD_OK);
  CHECK(strcmp(hpreview, "two") == 0);
  CHECK(strcmp(hmime, "text/plain;charset=utf-8") == 0);
  CHECK_EQ_INT((int)hsize, 3);
  CHECK_EQ_INT(td_clipboard_history_at(cb, 1, NULL, 0, hpreview,
                                       sizeof(hpreview), NULL),
               TD_OK);
  CHECK(strcmp(hpreview, "one") == 0);
  CHECK_EQ_INT(td_clipboard_history_at(cb, 2, NULL, 0, NULL, 0, NULL),
               TD_ERR_INVALID);

  /* History is capped at 8, newest first. */
  char text[32];
  for (int i = 0; i < 10; i++) {
    snprintf(text, sizeof(text), "entry-%d", i);
    CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain", text, strlen(text)),
                 TD_OK);
  }
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), TD_CLIPBOARD_HISTORY_MAX);
  CHECK_EQ_INT(td_clipboard_history_at(cb, 0, NULL, 0, hpreview,
                                       sizeof(hpreview), NULL),
               TD_OK);
  CHECK(strcmp(hpreview, "entry-9") == 0);
  CHECK_EQ_INT(td_clipboard_history_at(cb, TD_CLIPBOARD_HISTORY_MAX - 1, NULL,
                                       0, hpreview, sizeof(hpreview), NULL),
               TD_OK);
  CHECK(strcmp(hpreview, "entry-2") == 0);

  /* Selecting a history entry restores it without duplicating. */
  CHECK_EQ_INT(td_clipboard_history_select(cb, 1), TD_OK);
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain", out, sizeof(out), NULL),
               TD_OK);
  CHECK(strcmp(out, "entry-8") == 0);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), TD_CLIPBOARD_HISTORY_MAX);
  CHECK_EQ_INT(td_clipboard_history_select(cb, TD_CLIPBOARD_HISTORY_MAX),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_history_select(NULL, 0), TD_ERR_INVALID);

  /* Preview sanitises newlines/tabs/control bytes. */
  CHECK_EQ_INT(td_clipboard_set(cb, 0, "text/plain", "a\nb\tc\x01" "d", 7),
               TD_OK);
  CHECK_EQ_INT(td_clipboard_history_at(cb, 0, NULL, 0, hpreview,
                                       sizeof(hpreview), NULL),
               TD_OK);
  CHECK(strcmp(hpreview, "a b cd") == 0);

  td_clipboard_destroy(cb);
  /* destroy(NULL) is a no-op (see above); destroy twice is not required. */

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-clipboard: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-clipboard: ok\n");
  return 0;
}
