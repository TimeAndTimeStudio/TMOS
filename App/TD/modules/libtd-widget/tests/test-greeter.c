/* test-greeter.c — greeter user list + selection (phase M6, plan 4.6.4). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  td_greeter *g = td_greeter_create();
  CHECK(g != NULL);
  CHECK_EQ_INT(td_greeter_count(g), 0);
  CHECK_EQ_INT(td_greeter_selected(g), -1); /* nothing selected yet */

  /* Add users. */
  CHECK_EQ_INT(td_greeter_add_user(g, "alice", "Alice", "/a.png"), TD_OK);
  CHECK_EQ_INT(td_greeter_add_user(g, "bob", NULL, NULL), TD_OK); /* name only */
  CHECK_EQ_INT(td_greeter_add_user(g, "carol", "", NULL), TD_OK); /* empty disp */
  CHECK_EQ_INT(td_greeter_count(g), 3);
  CHECK(strcmp(td_greeter_username_at(g, 0), "alice") == 0);
  CHECK(strcmp(td_greeter_display_at(g, 0), "Alice") == 0);
  CHECK(strcmp(td_greeter_avatar_at(g, 0), "/a.png") == 0);
  CHECK(strcmp(td_greeter_display_at(g, 1), "") == 0); /* NULL -> "" */
  CHECK(strcmp(td_greeter_avatar_at(g, 1), "") == 0);

  /* Label: display name, or username when the display name is empty. */
  CHECK(strcmp(td_greeter_label_at(g, 0), "Alice") == 0);
  CHECK(strcmp(td_greeter_label_at(g, 1), "bob") == 0);
  CHECK(strcmp(td_greeter_label_at(g, 2), "carol") == 0);
  CHECK(td_greeter_label_at(g, 3) == NULL);
  CHECK(td_greeter_username_at(g, 3) == NULL);

  /* Duplicate username replaces in place. */
  CHECK_EQ_INT(td_greeter_add_user(g, "bob", "Bobby", "/b.png"), TD_OK);
  CHECK_EQ_INT(td_greeter_count(g), 3);
  CHECK(strcmp(td_greeter_username_at(g, 1), "bob") == 0);
  CHECK(strcmp(td_greeter_display_at(g, 1), "Bobby") == 0);
  CHECK(strcmp(td_greeter_avatar_at(g, 1), "/b.png") == 0);
  CHECK(strcmp(td_greeter_username_at(g, 2), "carol") == 0);

  /* Selection. */
  CHECK_EQ_INT(td_greeter_select(g, 2), TD_OK);
  CHECK_EQ_INT(td_greeter_selected(g), 2);
  CHECK_EQ_INT(td_greeter_select(g, 0), TD_OK);
  CHECK_EQ_INT(td_greeter_selected(g), 0);
  CHECK_EQ_INT(td_greeter_select(g, 3), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_greeter_selected(g), 0); /* unchanged on failure */

  /* Validation. */
  CHECK_EQ_INT(td_greeter_add_user(g, "", "x", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_greeter_add_user(g, NULL, "x", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_greeter_add_user(NULL, "x", NULL, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_greeter_count(NULL), 0);
  CHECK_EQ_INT(td_greeter_selected(NULL), -1);
  CHECK_EQ_INT(td_greeter_select(NULL, 0), TD_ERR_INVALID);
  td_greeter_destroy(NULL); /* NULL-safe */

  td_greeter_destroy(g);
  if (g_failures != 0) {
    fprintf(stderr, "test-greeter: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
