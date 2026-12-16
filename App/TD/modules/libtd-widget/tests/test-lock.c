/* test-lock.c — lock screen + login geometry and lock state (phase M6, 4.6.4). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  /* Geometry constants from the spec. */
  CHECK_EQ_INT(TD_LOCK_ENTRY_W, 440);
  CHECK_EQ_INT(TD_LOCK_ENTRY_H, 82);
  CHECK_EQ_INT(TD_LOCK_BUTTON_H, 50);
  CHECK_EQ_INT(TD_LOCK_GLYPH_PX, 44);
  CHECK_EQ_INT(TD_LOCK_GLYPH_SPACING, 6);
  CHECK_EQ_INT(TD_LOCK_USER_ROW_H, 100);
  CHECK_EQ_INT(TD_LOCK_USER_CHIP, 110);
  CHECK_EQ_INT(TD_LOCK_USERNAME_PX, 38);
  CHECK_EQ_INT(td_lock_glyph_advance(), 50);

  /* Centred layout on 1920x1080. */
  td_lock_boxes b;
  CHECK_EQ_INT(td_lock_layout(1920, 1080, &b), TD_OK);
  CHECK_EQ_INT(b.user_row.x, 740);
  CHECK_EQ_INT(b.user_row.y, 412);
  CHECK_EQ_INT(b.user_row.w, 440);
  CHECK_EQ_INT(b.user_row.h, 100);
  CHECK_EQ_INT(b.chip.x, 740);
  CHECK_EQ_INT(b.chip.y, 412);
  CHECK_EQ_INT(b.chip.w, 110);
  CHECK_EQ_INT(b.chip.h, 100);
  CHECK_EQ_INT(b.entry.x, 740);
  CHECK_EQ_INT(b.entry.y, 524);
  CHECK_EQ_INT(b.entry.w, 440);
  CHECK_EQ_INT(b.entry.h, 82);
  CHECK_EQ_INT(b.button.x, 740);
  CHECK_EQ_INT(b.button.y, 618);
  CHECK_EQ_INT(b.button.w, 440);
  CHECK_EQ_INT(b.button.h, 50);
  /* The button is TD_LOCK_GAP below the entry's bottom. */
  CHECK_EQ_INT(b.button.y, b.entry.y + b.entry.h + TD_LOCK_GAP);
  CHECK_EQ_INT(b.entry.y, b.user_row.y + b.user_row.h + TD_LOCK_GAP);

  /* A small screen clamps to the top-left rather than going negative. */
  CHECK_EQ_INT(td_lock_layout(400, 200, &b), TD_OK);
  CHECK_EQ_INT(b.entry.x, 0);
  CHECK_EQ_INT(b.user_row.y, 0);

  /* Validation. */
  CHECK_EQ_INT(td_lock_layout(0, 1080, &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_layout(1920, 0, &b), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_layout(1920, 1080, NULL), TD_ERR_INVALID);

  /* Lock state: unlocked, empty. */
  td_lock *l = td_lock_create();
  CHECK(l != NULL);
  CHECK_EQ_INT(td_lock_phase_of(l), TD_LOCK_UNLOCKED);
  CHECK_EQ_INT(td_lock_is_locked(l), 0);
  CHECK_EQ_INT(td_lock_length(l), 0);
  CHECK(strcmp(td_lock_entry(l), "") == 0);

  /* Lock, then type. */
  CHECK_EQ_INT(td_lock_lock(l), TD_OK);
  CHECK_EQ_INT(td_lock_is_locked(l), 1);
  CHECK_EQ_INT(td_lock_attempts(l), 0);
  CHECK_EQ_INT(td_lock_type(l, 'a'), TD_OK);
  CHECK_EQ_INT(td_lock_type(l, 'b'), TD_OK);
  CHECK_EQ_INT(td_lock_type(l, 'c'), TD_OK);
  CHECK_EQ_INT(td_lock_length(l), 3);
  CHECK(strcmp(td_lock_entry(l), "abc") == 0);

  /* A multi-byte glyph counts as one. */
  CHECK_EQ_INT(td_lock_type(l, 0x0E01), TD_OK); /* Thai 'ko kai' */
  CHECK_EQ_INT(td_lock_length(l), 4);
  CHECK_EQ_INT(td_lock_backspace(l), TD_OK);
  CHECK_EQ_INT(td_lock_length(l), 3); /* the whole Thai glyph is gone */
  CHECK(strcmp(td_lock_entry(l), "abc") == 0);

  /* Backspace on empty is a no-op; clear empties. */
  CHECK_EQ_INT(td_lock_clear(l), TD_OK);
  CHECK_EQ_INT(td_lock_length(l), 0);
  CHECK_EQ_INT(td_lock_backspace(l), TD_OK);
  CHECK_EQ_INT(td_lock_length(l), 0);

  /* Rejected codepoints. */
  CHECK_EQ_INT(td_lock_type(l, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_type(l, 0xD800), TD_ERR_INVALID); /* surrogate */
  CHECK_EQ_INT(td_lock_type(l, 0x110000), TD_ERR_INVALID); /* out of range */

  /* Wrong password: stays locked, attempts++, entry cleared. */
  CHECK_EQ_INT(td_lock_type(l, 'x'), TD_OK);
  CHECK_EQ_INT(td_lock_submit(l, "abc"), TD_LOCK_AUTH_FAIL);
  CHECK_EQ_INT(td_lock_is_locked(l), 1);
  CHECK_EQ_INT(td_lock_attempts(l), 1);
  CHECK_EQ_INT(td_lock_length(l), 0);
  CHECK_EQ_INT(td_lock_submit(l, "abc"), TD_LOCK_AUTH_FAIL);
  CHECK_EQ_INT(td_lock_attempts(l), 2);

  /* Correct password: unlocks, resets attempts. */
  CHECK_EQ_INT(td_lock_type(l, 'a'), TD_OK);
  CHECK_EQ_INT(td_lock_type(l, 'b'), TD_OK);
  CHECK_EQ_INT(td_lock_type(l, 'c'), TD_OK);
  CHECK_EQ_INT(td_lock_submit(l, "abc"), TD_LOCK_AUTH_OK);
  CHECK_EQ_INT(td_lock_phase_of(l), TD_LOCK_UNLOCKED);
  CHECK_EQ_INT(td_lock_attempts(l), 0);
  CHECK_EQ_INT(td_lock_length(l), 0);

  /* Empty entry vs NULL expected unlocks. */
  CHECK_EQ_INT(td_lock_submit(l, NULL), TD_LOCK_AUTH_OK);

  /* An over-long entry is rejected; the buffer holds 255 bytes. */
  CHECK_EQ_INT(td_lock_clear(l), TD_OK);
  for (int i = 0; i < 255; i++) {
    CHECK_EQ_INT(td_lock_type(l, 'a'), TD_OK);
  }
  CHECK_EQ_INT(td_lock_length(l), 255);
  CHECK_EQ_INT(td_lock_type(l, 'a'), TD_ERR_NOMEM);

  /* NULL safety. */
  CHECK_EQ_INT(td_lock_phase_of(NULL), TD_LOCK_UNLOCKED);
  CHECK_EQ_INT(td_lock_is_locked(NULL), 0);
  CHECK_EQ_INT(td_lock_lock(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_unlock(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_type(NULL, 'a'), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_backspace(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_clear(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_length(NULL), -1);
  CHECK(strcmp(td_lock_entry(NULL), "") == 0);
  CHECK_EQ_INT(td_lock_submit(NULL, "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lock_attempts(NULL), -1);
  td_lock_destroy(NULL); /* NULL-safe */

  td_lock_destroy(l);
  if (g_failures != 0) {
    fprintf(stderr, "test-lock: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
