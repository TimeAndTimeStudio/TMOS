/* test-entry.c — single-line text entry (phase M4, plan 4.6).
 *
 * Pure: editing (insert/backspace/delete), UTF-8-aware caret movement (never
 * splitting a multi-byte character), password masking, and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_entry *e = td_entry_create();
  CHECK(e != NULL);
  CHECK(strcmp(td_entry_text(e), "") == 0);
  CHECK_EQ_INT(td_entry_length(e), 0);
  CHECK_EQ_INT(td_entry_codepoints(e), 0);
  CHECK_EQ_INT(td_entry_caret(e), 0);
  CHECK_EQ_INT(td_entry_focused(e), 0);
  CHECK_EQ_INT(td_entry_is_password(e), 0);

  /* Geometry + hit. */
  CHECK_EQ_INT(td_entry_set_rect(e, 0, 0, 440, 82), TD_OK);
  td_rect r;
  CHECK_EQ_INT(td_entry_rect(e, &r), TD_OK);
  CHECK_EQ_INT(r.w, 440);
  CHECK_EQ_INT(td_entry_hit(e, 10, 10), 1);
  CHECK_EQ_INT(td_entry_hit(e, 440, 10), 0);
  CHECK_EQ_INT(td_entry_set_focus(e, 1), TD_OK);
  CHECK_EQ_INT(td_entry_focused(e), 1);

  /* ASCII editing. */
  CHECK_EQ_INT(td_entry_insert(e, "hello"), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hello") == 0);
  CHECK_EQ_INT(td_entry_length(e), 5);
  CHECK_EQ_INT(td_entry_caret(e), 5);
  CHECK_EQ_INT(td_entry_backspace(e), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hell") == 0);
  CHECK_EQ_INT(td_entry_caret(e), 4);
  CHECK_EQ_INT(td_entry_move_caret(e, -2), TD_OK);
  CHECK_EQ_INT(td_entry_caret(e), 2);
  CHECK_EQ_INT(td_entry_insert(e, "X"), TD_OK);
  CHECK(strcmp(td_entry_text(e), "heXll") == 0);
  CHECK_EQ_INT(td_entry_caret(e), 3);
  /* Forward delete removes the character at the caret. */
  CHECK_EQ_INT(td_entry_move_caret(e, -1), TD_OK);
  CHECK_EQ_INT(td_entry_delete(e), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hell") == 0);
  /* A no-op insert is fine. */
  CHECK_EQ_INT(td_entry_insert(e, ""), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hell") == 0);
  /* Backspace at start / delete at end do nothing. */
  CHECK_EQ_INT(td_entry_set_caret(e, 0), TD_OK);
  CHECK_EQ_INT(td_entry_backspace(e), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hell") == 0);
  CHECK_EQ_INT(td_entry_set_caret(e, 4), TD_OK);
  CHECK_EQ_INT(td_entry_delete(e), TD_OK);
  CHECK(strcmp(td_entry_text(e), "hell") == 0);

  /* UTF-8: "ก" is 3 bytes but one code point. */
  CHECK_EQ_INT(td_entry_clear(e), TD_OK);
  CHECK_EQ_INT(td_entry_insert(e, "ก"), TD_OK); /* U+0E01 */
  CHECK_EQ_INT(td_entry_length(e), 3);
  CHECK_EQ_INT(td_entry_codepoints(e), 1);
  CHECK_EQ_INT(td_entry_caret(e), 3);
  /* Backspace removes the whole code point, not one byte. */
  CHECK_EQ_INT(td_entry_backspace(e), TD_OK);
  CHECK_EQ_INT(td_entry_length(e), 0);
  CHECK(strcmp(td_entry_text(e), "") == 0);

  /* Mixed: "aกb". */
  CHECK_EQ_INT(td_entry_insert(e, "aกb"), TD_OK);
  CHECK_EQ_INT(td_entry_length(e), 5);
  CHECK_EQ_INT(td_entry_codepoints(e), 3);
  /* Move one code point left lands before 'b'. */
  CHECK_EQ_INT(td_entry_move_caret(e, -1), TD_OK);
  CHECK_EQ_INT(td_entry_caret(e), 4);
  /* Backspace deletes the whole Thai code point. */
  CHECK_EQ_INT(td_entry_backspace(e), TD_OK);
  CHECK(strcmp(td_entry_text(e), "ab") == 0);
  CHECK_EQ_INT(td_entry_length(e), 2);
  CHECK_EQ_INT(td_entry_caret(e), 1);

  /* set_caret snaps down to a code-point boundary. */
  CHECK_EQ_INT(td_entry_clear(e), TD_OK);
  CHECK_EQ_INT(td_entry_insert(e, "aกb"), TD_OK);
  CHECK_EQ_INT(td_entry_set_caret(e, 2), TD_OK); /* inside 'ก' */
  CHECK_EQ_INT(td_entry_caret(e), 1);            /* snapped to its start */
  CHECK_EQ_INT(td_entry_set_caret(e, 100), TD_OK);
  CHECK_EQ_INT(td_entry_caret(e), 5); /* clamped to end */
  CHECK_EQ_INT(td_entry_set_caret(e, -5), TD_OK);
  CHECK_EQ_INT(td_entry_caret(e), 0);
  CHECK_EQ_INT(td_entry_move_caret(e, 100), TD_OK);
  CHECK_EQ_INT(td_entry_caret(e), 5);

  /* Password masking: one '*' per code point, no caret. */
  CHECK_EQ_INT(td_entry_set_password(e, 1), TD_OK);
  CHECK_EQ_INT(td_entry_is_password(e), 1);
  char buf[16];
  int n = td_entry_display(e, buf, sizeof(buf));
  CHECK_EQ_INT(n, 3);
  CHECK(strcmp(buf, "***") == 0);
  CHECK_EQ_INT(td_entry_display(e, buf, 3), TD_ERR_INVALID); /* too small */
  CHECK_EQ_INT(td_entry_set_password(e, 0), TD_OK);
  n = td_entry_display(e, buf, sizeof(buf));
  CHECK_EQ_INT(n, 5);
  CHECK(strcmp(buf, "aกb") == 0);

  /* Validation. */
  CHECK_EQ_INT(td_entry_set_rect(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_set_rect(e, 0, 0, -1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_rect(e, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_hit(NULL, 0, 0), 0);
  CHECK_EQ_INT(td_entry_insert(NULL, "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_insert(e, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_backspace(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_delete(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_move_caret(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_set_caret(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_caret(NULL), -1);
  CHECK(strcmp(td_entry_text(NULL), "") == 0);
  CHECK_EQ_INT(td_entry_length(NULL), 0);
  CHECK_EQ_INT(td_entry_codepoints(NULL), 0);
  CHECK_EQ_INT(td_entry_clear(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_set_focus(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_focused(NULL), 0);
  CHECK_EQ_INT(td_entry_set_password(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_is_password(NULL), 0);
  CHECK_EQ_INT(td_entry_display(NULL, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_display(e, NULL, 8), TD_ERR_INVALID);
  CHECK_EQ_INT(td_entry_display(e, buf, 0), TD_ERR_INVALID);
  td_entry_destroy(NULL); /* NULL-safe */

  td_entry_destroy(e);
  if (g_failures != 0) {
    fprintf(stderr, "test-entry: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
