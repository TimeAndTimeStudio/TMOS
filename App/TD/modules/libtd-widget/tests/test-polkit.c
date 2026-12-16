/* test-polkit.c — polkit authentication agent + prompt model (plan 4.6.6). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  /* Prompt style: square, apps tone, 20em field, no caret, no scrim. */
  td_polkit_style s = td_polkit_prompt_style();
  CHECK_EQ_INT(s.radius, 0);
  CHECK_EQ_INT(s.field_em, TD_POLKIT_FIELD_EM);
  CHECK_EQ_INT(s.field_em, 20);
  CHECK_EQ_INT(s.caret, 0);
  CHECK_EQ_INT(s.scrim, 0);

  /* Field width = 20 * em. */
  CHECK_EQ_INT(td_polkit_field_width(1), 20);
  CHECK_EQ_INT(td_polkit_field_width(16), 320);
  CHECK_EQ_INT(td_polkit_field_width(0), 0);
  CHECK_EQ_INT(td_polkit_field_width(-5), 0);

  /* Centred square dots. */
  uint32_t count = 99;
  int32_t off = 99;
  /* 320px field, 10px dot, 6px gap -> capacity 20; 3 dots centred. */
  CHECK_EQ_INT(td_polkit_dots(320, 10, 6, 3, &count, &off), TD_OK);
  CHECK_EQ_INT(count, 3);
  CHECK_EQ_INT(off, 139); /* (320 - (30 + 12)) / 2 */
  /* More than fits: clamped to capacity, centred. */
  CHECK_EQ_INT(td_polkit_dots(320, 10, 6, 25, &count, &off), TD_OK);
  CHECK_EQ_INT(count, 20);
  CHECK_EQ_INT(off, 3); /* (320 - (200 + 114)) / 2 */
  /* Empty field password. */
  CHECK_EQ_INT(td_polkit_dots(320, 10, 6, 0, &count, &off), TD_OK);
  CHECK_EQ_INT(count, 0);
  CHECK_EQ_INT(off, 0);
  /* Field smaller than one dot -> nothing fits. */
  CHECK_EQ_INT(td_polkit_dots(8, 10, 6, 4, &count, &off), TD_OK);
  CHECK_EQ_INT(count, 0);
  CHECK_EQ_INT(off, 0);
  /* Exact fit (2 dots + 1 gap = 26). */
  CHECK_EQ_INT(td_polkit_dots(26, 10, 6, 9, &count, &off), TD_OK);
  CHECK_EQ_INT(count, 2);
  CHECK_EQ_INT(off, 0);
  /* Validation. */
  CHECK_EQ_INT(td_polkit_dots(320, 10, 6, 3, NULL, &off), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_dots(320, 10, 6, 3, &count, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_dots(320, 0, 6, 3, &count, &off), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_dots(320, 10, -1, 3, &count, &off), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_dots(-1, 10, 6, 3, &count, &off), TD_ERR_INVALID);

  /* Agent request queue. */
  td_polkit_agent *a = td_polkit_agent_create();
  CHECK(a != NULL);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 0);
  CHECK_EQ_INT(td_polkit_agent_active(a), -1);
  CHECK_EQ_INT(td_polkit_agent_answer(a, TD_POLKIT_AUTHENTICATE), -1);

  CHECK_EQ_INT(td_polkit_agent_request(a, 1, "org.td.mount", "Authentication is\n"
                                            "required to mount",
                                        "cookie-1"),
               TD_OK);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 1);
  CHECK_EQ_INT(td_polkit_agent_active(a), 1);
  CHECK(strcmp(td_polkit_agent_action(a, 1), "org.td.mount") == 0);
  CHECK(strstr(td_polkit_agent_message(a, 1), "required to mount") != NULL);
  CHECK(strcmp(td_polkit_agent_cookie(a, 1), "cookie-1") == 0);

  CHECK_EQ_INT(td_polkit_agent_request(a, 2, "org.td.wifi", "Connect?", NULL),
               TD_OK);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 2);
  CHECK_EQ_INT(td_polkit_agent_active(a), 1); /* FIFO */
  CHECK(strcmp(td_polkit_agent_cookie(a, 2), "") == 0); /* cookie default empty */

  /* Duplicate id replaces in place (order preserved). */
  CHECK_EQ_INT(td_polkit_agent_request(a, 1, "org.td.mount2", "again", "cookie-x"),
               TD_OK);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 2);
  CHECK_EQ_INT(td_polkit_agent_active(a), 1);
  CHECK(strcmp(td_polkit_agent_action(a, 1), "org.td.mount2") == 0);
  CHECK(strcmp(td_polkit_agent_cookie(a, 1), "cookie-x") == 0);

  /* Unknown id -> NULL. */
  CHECK(td_polkit_agent_action(a, 9) == NULL);
  CHECK(td_polkit_agent_message(a, 9) == NULL);
  CHECK(td_polkit_agent_cookie(a, 9) == NULL);

  /* Answer the front request; the next becomes active. */
  CHECK_EQ_INT(td_polkit_agent_answer(a, TD_POLKIT_AUTHENTICATE), 1);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 1);
  CHECK_EQ_INT(td_polkit_agent_active(a), 2);
  CHECK(td_polkit_agent_action(a, 1) == NULL);
  /* An invalid result is rejected without changing the queue. */
  CHECK_EQ_INT(td_polkit_agent_answer(a, 2), -1);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 1);
  /* Cancel pops it. */
  CHECK_EQ_INT(td_polkit_agent_answer(a, TD_POLKIT_CANCEL), 2);
  CHECK_EQ_INT((int)td_polkit_agent_pending(a), 0);
  CHECK_EQ_INT(td_polkit_agent_active(a), -1);

  /* Validation / NULL safety. */
  CHECK_EQ_INT(td_polkit_agent_request(a, 3, "", "m", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_agent_request(a, 3, NULL, "m", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_agent_request(a, 3, "org.td.x", "", NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_agent_request(a, 3, "org.td.x", NULL, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_polkit_agent_request(NULL, 3, "org.td.x", "m", NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT((int)td_polkit_agent_pending(NULL), 0);
  CHECK_EQ_INT(td_polkit_agent_active(NULL), -1);
  CHECK(td_polkit_agent_action(NULL, 1) == NULL);
  CHECK_EQ_INT(td_polkit_agent_answer(NULL, TD_POLKIT_AUTHENTICATE), -1);
  td_polkit_agent_destroy(NULL); /* NULL-safe */

  td_polkit_agent_destroy(a);
  if (g_failures != 0) {
    fprintf(stderr, "test-polkit: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
