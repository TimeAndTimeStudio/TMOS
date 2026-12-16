/* test-tray.c — status notifier (tray) model (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  /* --- status names/parse --- */
  CHECK(strcmp(td_tray_status_name(TD_TRAY_PASSIVE), "passive") == 0);
  CHECK(strcmp(td_tray_status_name(TD_TRAY_ACTIVE), "active") == 0);
  CHECK(strcmp(td_tray_status_name(TD_TRAY_NEEDS_ATTENTION),
               "needs-attention") == 0);
  CHECK(td_tray_status_name(99) == NULL);
  int v = -1;
  CHECK_EQ_INT(td_tray_status_parse("active", &v), TD_OK);
  CHECK_EQ_INT(v, TD_TRAY_ACTIVE);
  CHECK_EQ_INT(td_tray_status_parse("Needs-Attention", &v), TD_OK);
  CHECK_EQ_INT(v, TD_TRAY_NEEDS_ATTENTION);
  CHECK_EQ_INT(td_tray_status_parse("passive", &v), TD_OK);
  CHECK_EQ_INT(v, TD_TRAY_PASSIVE);
  CHECK_EQ_INT(td_tray_status_parse("bogus", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_status_parse(NULL, &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_status_parse("active", NULL), TD_ERR_INVALID);

  /* --- menu --- */
  td_tray_menu *menu = td_tray_menu_create();
  CHECK(menu != NULL);
  CHECK_EQ_INT(td_tray_menu_count(menu), 0);
  CHECK_EQ_INT(td_tray_menu_append(menu, "Open", TD_TRAY_ENTRY_NORMAL), TD_OK);
  CHECK_EQ_INT(td_tray_menu_append(menu, "sep", TD_TRAY_ENTRY_SEPARATOR), TD_OK);
  CHECK_EQ_INT(td_tray_menu_append(menu, "Quit", TD_TRAY_ENTRY_NORMAL), TD_OK);
  CHECK_EQ_INT(td_tray_menu_count(menu), 3);
  CHECK(strcmp(td_tray_menu_label_at(menu, 0), "Open") == 0);
  CHECK_EQ_INT(td_tray_menu_kind_at(menu, 0), TD_TRAY_ENTRY_NORMAL);
  CHECK(td_tray_menu_label_at(menu, 1) == NULL); /* separator label */
  CHECK_EQ_INT(td_tray_menu_kind_at(menu, 1), TD_TRAY_ENTRY_SEPARATOR);
  CHECK(strcmp(td_tray_menu_label_at(menu, 2), "Quit") == 0);
  CHECK(td_tray_menu_label_at(menu, 3) == NULL);
  CHECK_EQ_INT(td_tray_menu_kind_at(menu, 3), -1);
  /* Validation. */
  CHECK_EQ_INT(td_tray_menu_append(menu, "", TD_TRAY_ENTRY_NORMAL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_append(menu, NULL, TD_TRAY_ENTRY_NORMAL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_append(menu, "x", 99), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_append(NULL, "x", TD_TRAY_ENTRY_NORMAL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_count(NULL), 0);
  CHECK(td_tray_menu_label_at(NULL, 0) == NULL);
  CHECK_EQ_INT(td_tray_menu_kind_at(NULL, 0), -1);
  td_tray_menu_destroy(NULL); /* NULL-safe */
  td_tray_menu_destroy(menu);

  /* --- menu toggle (checkbox/radio) metadata --- */
  td_tray_menu *tm = td_tray_menu_create();
  CHECK(tm != NULL);
  CHECK_EQ_INT(td_tray_menu_append_full(tm, "Mute", TD_TRAY_ENTRY_NORMAL, 7, 1,
                                        1),
               TD_OK);
  CHECK_EQ_INT(td_tray_menu_append_full(tm, "Choice", TD_TRAY_ENTRY_NORMAL, 8, 2,
                                        0),
               TD_OK);
  /* A separator ignores the toggle arguments. */
  CHECK_EQ_INT(td_tray_menu_append_full(tm, "sep", TD_TRAY_ENTRY_SEPARATOR, -1, 1,
                                        1),
               TD_OK);
  CHECK_EQ_INT(td_tray_menu_count(tm), 3);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(tm, 0), 1);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(tm, 0), 1);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(tm, 1), 2);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(tm, 1), 0);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(tm, 2), 0);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(tm, 2), -1);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(tm, 9), -1);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(tm, 9), -1);
  /* Out-of-range toggle values are rejected. */
  CHECK_EQ_INT(td_tray_menu_append_full(tm, "bad", TD_TRAY_ENTRY_NORMAL, 1, 3, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_append_full(tm, "bad", TD_TRAY_ENTRY_NORMAL, 1, 0, 2),
               TD_ERR_INVALID);
  td_tray_menu_destroy(tm);

  /* --- tray registry --- */
  td_tray *t = td_tray_create();
  CHECK(t != NULL);
  CHECK_EQ_INT(td_tray_count(t), 0);
  CHECK_EQ_INT(td_tray_index(t, "x"), -1);

  CHECK_EQ_INT(td_tray_register(t, "app1:1.0", "Music", "audio-x", TD_TRAY_ACTIVE),
               TD_OK);
  CHECK_EQ_INT(td_tray_register(t, "app2", NULL, "mail", TD_TRAY_PASSIVE),
               TD_OK);
  CHECK_EQ_INT(td_tray_count(t), 2);
  CHECK(strcmp(td_tray_id_at(t, 0), "app1:1.0") == 0);
  CHECK(strcmp(td_tray_title_at(t, 0), "Music") == 0);
  CHECK(strcmp(td_tray_icon_at(t, 0), "audio-x") == 0);
  CHECK_EQ_INT(td_tray_status_at(t, 0), TD_TRAY_ACTIVE);
  CHECK(strcmp(td_tray_title_at(t, 1), "") == 0); /* NULL title -> "" */
  CHECK_EQ_INT(td_tray_status_at(t, 1), TD_TRAY_PASSIVE);
  CHECK(td_tray_id_at(t, 9) == NULL);
  CHECK_EQ_INT(td_tray_status_at(t, 9), -1);
  CHECK_EQ_INT(td_tray_index(t, "app2"), 1);
  CHECK_EQ_INT(td_tray_index(t, "nope"), -1);

  /* Duplicate id replaces in place. */
  CHECK_EQ_INT(td_tray_register(t, "app1:1.0", "Tunes", "audio-y",
                                TD_TRAY_NEEDS_ATTENTION),
               TD_OK);
  CHECK_EQ_INT(td_tray_count(t), 2);
  CHECK(strcmp(td_tray_title_at(t, 0), "Tunes") == 0);
  CHECK(strcmp(td_tray_icon_at(t, 0), "audio-y") == 0);
  CHECK_EQ_INT(td_tray_status_at(t, 0), TD_TRAY_NEEDS_ATTENTION);

  /* Validation. */
  CHECK_EQ_INT(td_tray_register(t, "", "x", "i", TD_TRAY_ACTIVE),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_register(t, NULL, "x", "i", TD_TRAY_ACTIVE),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_register(t, "x", "y", "", TD_TRAY_ACTIVE),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_register(t, "x", "y", NULL, TD_TRAY_ACTIVE),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_register(t, "x", "y", "i", 99), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_register(NULL, "x", "y", "i", TD_TRAY_ACTIVE),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_count_status(t, TD_TRAY_NEEDS_ATTENTION), 1);
  CHECK_EQ_INT(td_tray_count_status(t, TD_TRAY_PASSIVE), 1);
  CHECK_EQ_INT(td_tray_count_status(t, TD_TRAY_ACTIVE), 0);
  CHECK_EQ_INT(td_tray_count_status(t, 99), 0);

  /* Status change. */
  CHECK_EQ_INT(td_tray_set_status(t, "app1:1.0", TD_TRAY_ACTIVE), TD_OK);
  CHECK_EQ_INT(td_tray_status_at(t, 0), TD_TRAY_ACTIVE);
  CHECK_EQ_INT(td_tray_set_status(t, "nope", TD_TRAY_ACTIVE), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_tray_set_status(t, "app1:1.0", 99), TD_ERR_INVALID);

  /* Left-click activates (returns the id). */
  CHECK(strcmp(td_tray_activate(t, 1), "app2") == 0);
  CHECK(td_tray_activate(t, 9) == NULL);

  /* Own menu + context menu (ends with the TMOS close entry).  Own entries
   * carry the source com.canonical.dbusmenu id; the close entry has none. */
  CHECK(td_tray_item_menu(t, "app1:1.0") == NULL);
  CHECK_EQ_INT(td_tray_menu_add(t, "app1:1.0", "Open", TD_TRAY_ENTRY_NORMAL),
               TD_OK);
  CHECK_EQ_INT(td_tray_menu_add_id(t, "app1:1.0", "sep", TD_TRAY_ENTRY_SEPARATOR,
                                   -1),
               TD_OK);
  CHECK_EQ_INT(td_tray_menu_add_id(t, "app1:1.0", "Quit", TD_TRAY_ENTRY_NORMAL,
                                   42),
               TD_OK);
  CHECK_EQ_INT(td_tray_menu_add_full(t, "app1:1.0", "Mute", TD_TRAY_ENTRY_NORMAL,
                                     43, 1, 1),
               TD_OK);
  td_tray_menu *own = td_tray_item_menu(t, "app1:1.0");
  CHECK(own != NULL);
  CHECK_EQ_INT(td_tray_menu_count(own), 4);
  CHECK_EQ_INT((int)td_tray_menu_id_at(own, 0), -1); /* append() default */
  CHECK_EQ_INT((int)td_tray_menu_id_at(own, 2), 42);
  CHECK_EQ_INT((int)td_tray_menu_id_at(own, 9), -1);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(own, 3), 1);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(own, 3), 1);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(own, 0), 0);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(own, 0), -1);
  /* find_label: case-insensitive, normal entries only. */
  CHECK_EQ_INT(td_tray_menu_find_label(own, "quit"), 2);
  CHECK_EQ_INT(td_tray_menu_find_label(own, "OPEN"), 0);
  CHECK_EQ_INT(td_tray_menu_find_label(own, "nope"), -1);
  CHECK_EQ_INT(td_tray_menu_find_label(own, NULL), -1);
  CHECK_EQ_INT(td_tray_menu_find_label(NULL, "quit"), -1);

  td_tray_menu *ctx = td_tray_menu_create();
  CHECK(ctx != NULL);
  CHECK_EQ_INT(td_tray_context_menu(t, 0, ctx), TD_OK);
  CHECK_EQ_INT(td_tray_menu_count(ctx), 5);
  CHECK(strcmp(td_tray_menu_label_at(ctx, 0), "Open") == 0);
  CHECK_EQ_INT(td_tray_menu_id_at(ctx, 0), -1);
  CHECK_EQ_INT(td_tray_menu_kind_at(ctx, 1), TD_TRAY_ENTRY_SEPARATOR);
  CHECK(strcmp(td_tray_menu_label_at(ctx, 2), "Quit") == 0);
  CHECK_EQ_INT(td_tray_menu_id_at(ctx, 2), 42); /* id copied into the context */
  CHECK(strcmp(td_tray_menu_label_at(ctx, 3), "Mute") == 0);
  CHECK_EQ_INT(td_tray_menu_id_at(ctx, 3), 43);
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(ctx, 3), 1); /* toggle copied */
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(ctx, 3), 1);
  CHECK(strcmp(td_tray_menu_label_at(ctx, 4), TD_TRAY_CLOSE_LABEL) == 0);
  CHECK_EQ_INT(td_tray_menu_kind_at(ctx, 4), TD_TRAY_ENTRY_NORMAL);
  CHECK_EQ_INT(td_tray_menu_id_at(ctx, 4), -1); /* close has no menu id */
  CHECK_EQ_INT(td_tray_menu_toggle_type_at(ctx, 4), 0);
  CHECK_EQ_INT(td_tray_menu_toggle_state_at(ctx, 4), -1);

  /* Rebuilding the context menu clears the previous contents. */
  CHECK_EQ_INT(td_tray_context_menu(t, 1, ctx), TD_OK);
  CHECK_EQ_INT(td_tray_menu_count(ctx), 1); /* no own menu -> just close */
  CHECK(strcmp(td_tray_menu_label_at(ctx, 0), TD_TRAY_CLOSE_LABEL) == 0);

  /* Context-menu validation. */
  CHECK_EQ_INT(td_tray_context_menu(t, 9, ctx), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_tray_context_menu(NULL, 0, ctx), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_context_menu(t, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_menu_add(t, "nope", "x", TD_TRAY_ENTRY_NORMAL),
               TD_ERR_NOTFOUND);
  CHECK(td_tray_item_menu(t, "nope") == NULL);

  /* Remove. */
  CHECK_EQ_INT(td_tray_remove(t, "app1:1.0"), TD_OK);
  CHECK_EQ_INT(td_tray_count(t), 1);
  CHECK(strcmp(td_tray_id_at(t, 0), "app2") == 0);
  CHECK_EQ_INT(td_tray_remove(t, "app1:1.0"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_tray_remove(t, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_tray_remove(NULL, "app2"), TD_ERR_INVALID);

  td_tray_menu_destroy(ctx);
  td_tray_destroy(t);
  td_tray_destroy(NULL); /* NULL-safe */
  CHECK_EQ_INT(td_tray_count(NULL), 0);
  CHECK(td_tray_id_at(NULL, 0) == NULL);
  CHECK_EQ_INT(td_tray_index(NULL, "x"), -1);
  CHECK_EQ_INT(td_tray_count_status(NULL, TD_TRAY_ACTIVE), 0);
  CHECK(td_tray_activate(NULL, 0) == NULL);
  CHECK(td_tray_item_menu(NULL, "x") == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tray: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tray: ok\n");
  return 0;
}
