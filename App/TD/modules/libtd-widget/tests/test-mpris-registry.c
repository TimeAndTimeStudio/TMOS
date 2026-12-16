/* test-mpris-registry.c — MPRIS player registry + active selection (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  td_mpris_registry *r = td_mpris_registry_create();
  CHECK(r != NULL);
  CHECK_EQ_INT((int)td_mpris_registry_count(r), 0);
  CHECK(td_mpris_registry_active(r) == NULL); /* empty */
  CHECK(td_mpris_registry_player(r, 0) == NULL);
  CHECK(td_mpris_registry_find(r, "x") == NULL);

  /* Add two players. */
  td_mpris_player *a = td_mpris_registry_add(r, "org.mpris.MediaPlayer2.a");
  td_mpris_player *b = td_mpris_registry_add(r, "org.mpris.MediaPlayer2.b");
  CHECK(a != NULL);
  CHECK(b != NULL);
  CHECK(a != b);
  CHECK_EQ_INT((int)td_mpris_registry_count(r), 2);
  CHECK(strcmp(td_mpris_player_name(a), "org.mpris.MediaPlayer2.a") == 0);
  CHECK(td_mpris_registry_player(r, 0) == a);
  CHECK(td_mpris_registry_player(r, 1) == b);
  CHECK(td_mpris_registry_player(r, 9) == NULL);
  CHECK(td_mpris_registry_find(r, "org.mpris.MediaPlayer2.b") == b);
  CHECK(td_mpris_registry_find(r, "nope") == NULL);

  /* Adding an existing name returns the same player (refresh path). */
  td_mpris_player *again = td_mpris_registry_add(r, "org.mpris.MediaPlayer2.a");
  CHECK(again == a);
  CHECK_EQ_INT((int)td_mpris_registry_count(r), 2);

  /* Active falls back to the first player when unset. */
  CHECK(td_mpris_registry_active(r) == a);

  /* Choose b explicitly. */
  CHECK_EQ_INT(td_mpris_registry_set_active(r, "org.mpris.MediaPlayer2.b"),
               TD_OK);
  CHECK(td_mpris_registry_active(r) == b);
  /* An absent name is refused and leaves the choice alone. */
  CHECK_EQ_INT(td_mpris_registry_set_active(r, "nope"), TD_ERR_NOTFOUND);
  CHECK(td_mpris_registry_active(r) == b);
  CHECK_EQ_INT(td_mpris_registry_set_active(r, ""), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_registry_set_active(r, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_registry_set_active(NULL, "x"), TD_ERR_INVALID);

  /* Removing the active player clears the choice -> fall back to first. */
  CHECK_EQ_INT(td_mpris_registry_remove(r, "org.mpris.MediaPlayer2.b"), TD_OK);
  CHECK_EQ_INT((int)td_mpris_registry_count(r), 1);
  CHECK(td_mpris_registry_active(r) == a);
  CHECK(td_mpris_registry_find(r, "org.mpris.MediaPlayer2.b") == NULL);

  /* Remove validation. */
  CHECK_EQ_INT(td_mpris_registry_remove(r, "org.mpris.MediaPlayer2.b"),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_registry_remove(r, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_registry_remove(NULL, "x"), TD_ERR_INVALID);

  /* Add validation. */
  CHECK(td_mpris_registry_add(r, "") == NULL);
  CHECK(td_mpris_registry_add(r, NULL) == NULL);
  CHECK(td_mpris_registry_add(NULL, "x") == NULL);

  /* The active player is a normal player (metadata round-trips). */
  CHECK_EQ_INT(td_mpris_player_set_title(td_mpris_registry_active(r), "Song"),
               TD_OK);
  CHECK(strcmp(td_mpris_player_title(td_mpris_registry_active(r)), "Song") == 0);

  td_mpris_registry_destroy(r);

  /* NULL safety. */
  CHECK_EQ_INT((int)td_mpris_registry_count(NULL), 0);
  CHECK(td_mpris_registry_active(NULL) == NULL);
  CHECK(td_mpris_registry_player(NULL, 0) == NULL);
  CHECK(td_mpris_registry_find(NULL, "x") == NULL);
  td_mpris_registry_destroy(NULL); /* NULL-safe */

  if (g_failures != 0) {
    fprintf(stderr, "test-mpris-registry: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-mpris-registry: ok\n");
  return 0;
}
