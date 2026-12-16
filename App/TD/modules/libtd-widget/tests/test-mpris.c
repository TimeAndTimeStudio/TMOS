/* test-mpris.c — MPRIS media-player model (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  /* --- status / loop names/parse --- */
  CHECK(strcmp(td_mpris_status_name(TD_MPRIS_STOPPED), "stopped") == 0);
  CHECK(strcmp(td_mpris_status_name(TD_MPRIS_PAUSED), "paused") == 0);
  CHECK(strcmp(td_mpris_status_name(TD_MPRIS_PLAYING), "playing") == 0);
  CHECK(td_mpris_status_name(9) == NULL);
  int v = -1;
  CHECK_EQ_INT(td_mpris_status_parse("Playing", &v), TD_OK);
  CHECK_EQ_INT(v, TD_MPRIS_PLAYING);
  CHECK_EQ_INT(td_mpris_status_parse("paused", &v), TD_OK);
  CHECK_EQ_INT(v, TD_MPRIS_PAUSED);
  CHECK_EQ_INT(td_mpris_status_parse("bogus", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_status_parse(NULL, &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_status_parse("playing", NULL), TD_ERR_INVALID);

  CHECK(strcmp(td_mpris_loop_name(TD_MPRIS_LOOP_NONE), "none") == 0);
  CHECK(strcmp(td_mpris_loop_name(TD_MPRIS_LOOP_TRACK), "track") == 0);
  CHECK(strcmp(td_mpris_loop_name(TD_MPRIS_LOOP_PLAYLIST), "playlist") == 0);
  CHECK(td_mpris_loop_name(9) == NULL);
  CHECK_EQ_INT(td_mpris_loop_parse("playlist", &v), TD_OK);
  CHECK_EQ_INT(v, TD_MPRIS_LOOP_PLAYLIST);
  CHECK_EQ_INT(td_mpris_loop_parse("TRACK", &v), TD_OK);
  CHECK_EQ_INT(v, TD_MPRIS_LOOP_TRACK);
  CHECK_EQ_INT(td_mpris_loop_parse("x", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_loop_parse(NULL, &v), TD_ERR_INVALID);

  /* --- player defaults --- */
  td_mpris_player *p = td_mpris_player_create();
  CHECK(p != NULL);
  CHECK(strcmp(td_mpris_player_name(p), "") == 0); /* unset */
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_STOPPED);
  CHECK_EQ_INT(td_mpris_player_loop(p), TD_MPRIS_LOOP_NONE);
  CHECK_EQ_INT(td_mpris_player_shuffle(p), 0);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 0);
  CHECK_EQ_INT(td_mpris_player_volume(p), 100);
  CHECK(strcmp(td_mpris_player_title(p), "") == 0);
  CHECK(strcmp(td_mpris_player_album(p), "") == 0);
  CHECK_EQ_INT((int)td_mpris_player_artist_count(p), 0);
  CHECK(td_mpris_player_artist(p, 0) == NULL);
  CHECK_EQ_INT(td_mpris_player_cap(p, TD_MPRIS_CAP_CONTROL), 1);
  CHECK_EQ_INT(td_mpris_player_cap(p, TD_MPRIS_CAP_PLAY), 1);

  /* A control before the player is named is refused. */
  CHECK_EQ_INT(td_mpris_player_play(p), TD_ERR_NOTFOUND);

  /* --- identity + metadata --- */
  CHECK_EQ_INT(td_mpris_player_set_name(p, "org.mpris.MediaPlayer2.spotify"),
               TD_OK);
  CHECK(strcmp(td_mpris_player_name(p), "org.mpris.MediaPlayer2.spotify") == 0);
  CHECK_EQ_INT(td_mpris_player_set_name(p, ""), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_name(p, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_name(NULL, "x"), TD_ERR_INVALID);

  CHECK_EQ_INT(td_mpris_player_set_title(p, "Song"), TD_OK);
  CHECK_EQ_INT(td_mpris_player_set_album(p, "Album"), TD_OK);
  CHECK(strcmp(td_mpris_player_title(p), "Song") == 0);
  CHECK(strcmp(td_mpris_player_album(p), "Album") == 0);
  CHECK_EQ_INT(td_mpris_player_set_title(p, NULL), TD_OK); /* -> "" */
  CHECK(strcmp(td_mpris_player_title(p), "") == 0);
  CHECK_EQ_INT(td_mpris_player_set_title(p, "Song"), TD_OK);

  CHECK_EQ_INT(td_mpris_player_add_artist(p, "A"), TD_OK);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, "B"), TD_OK);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, "A"), TD_OK); /* duplicate */
  CHECK_EQ_INT((int)td_mpris_player_artist_count(p), 2);
  CHECK(strcmp(td_mpris_player_artist(p, 0), "A") == 0);
  CHECK(strcmp(td_mpris_player_artist(p, 1), "B") == 0);
  CHECK(td_mpris_player_artist(p, 2) == NULL);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, "C"), TD_OK);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, "D"), TD_OK);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, "E"), TD_ERR_BUSY); /* full (4) */
  CHECK_EQ_INT(td_mpris_player_add_artist(p, ""), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_add_artist(p, NULL), TD_ERR_INVALID);

  /* --- label --- */
  char buf[128];
  CHECK(td_mpris_player_label(p, buf, sizeof(buf)) > 0);
  CHECK(strcmp(buf, "A, B, C, D - Song") == 0);

  /* --- status/loop/shuffle --- */
  CHECK_EQ_INT(td_mpris_player_set_status(p, TD_MPRIS_PLAYING), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_PLAYING);
  CHECK_EQ_INT(td_mpris_player_set_status(p, 9), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_loop(p, TD_MPRIS_LOOP_TRACK), TD_OK);
  CHECK_EQ_INT(td_mpris_player_loop(p), TD_MPRIS_LOOP_TRACK);
  CHECK_EQ_INT(td_mpris_player_set_loop(p, 9), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_shuffle(p, 1), TD_OK);
  CHECK_EQ_INT(td_mpris_player_shuffle(p), 1);

  /* --- position / volume --- */
  CHECK_EQ_INT(td_mpris_player_set_position(p, 5000000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 5000000);
  CHECK_EQ_INT(td_mpris_player_set_position(p, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_volume(p, 250), TD_OK); /* clamped */
  CHECK_EQ_INT(td_mpris_player_volume(p), 100);
  CHECK_EQ_INT(td_mpris_player_set_volume(p, -5), TD_OK); /* clamped */
  CHECK_EQ_INT(td_mpris_player_volume(p), 0);
  CHECK_EQ_INT(td_mpris_player_set_volume(p, 42), TD_OK);
  CHECK_EQ_INT(td_mpris_player_volume(p), 42);

  /* --- capability-gated controls --- */
  CHECK_EQ_INT(td_mpris_player_pause(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_PAUSED);
  CHECK_EQ_INT(td_mpris_player_play(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_PLAYING);
  /* play_pause toggles. */
  CHECK_EQ_INT(td_mpris_player_play_pause(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_PAUSED);
  CHECK_EQ_INT(td_mpris_player_play_pause(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_PLAYING);

  /* seek clamps at zero. */
  CHECK_EQ_INT(td_mpris_player_set_position(p, 1000000), TD_OK);
  CHECK_EQ_INT(td_mpris_player_seek(p, 500000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 1500000);
  CHECK_EQ_INT(td_mpris_player_seek(p, -9000000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 0);

  /* --- track length + position tick --- */
  CHECK_EQ_INT((int)td_mpris_player_length(p), -1); /* unknown by default */
  CHECK_EQ_INT(td_mpris_player_set_length(p, 180000000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_length(p), 180000000);
  CHECK_EQ_INT(td_mpris_player_set_length(p, -2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_set_length(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT((int)td_mpris_player_length(NULL), -1);
  /* playing: a tick advances the position. */
  CHECK_EQ_INT(td_mpris_player_set_position(p, 1000000), TD_OK);
  CHECK_EQ_INT(td_mpris_player_tick(p, 500000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 1500000);
  /* paused: the position does not advance. */
  CHECK_EQ_INT(td_mpris_player_pause(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_tick(p, 500000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 1500000);
  /* playing near the end: clamp to the length and stop. */
  CHECK_EQ_INT(td_mpris_player_play(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_set_position(p, 179500000), TD_OK);
  CHECK_EQ_INT(td_mpris_player_tick(p, 2000000), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 180000000);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_STOPPED);
  /* -1 clears the length back to unknown. */
  CHECK_EQ_INT(td_mpris_player_set_length(p, -1), TD_OK);
  CHECK_EQ_INT((int)td_mpris_player_length(p), -1);
  CHECK_EQ_INT(td_mpris_player_tick(p, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_tick(NULL, 1), TD_ERR_INVALID);

  /* stop rewinds and pauses. */
  CHECK_EQ_INT(td_mpris_player_set_position(p, 42), TD_OK);
  CHECK_EQ_INT(td_mpris_player_stop(p), TD_OK);
  CHECK_EQ_INT(td_mpris_player_status(p), TD_MPRIS_STOPPED);
  CHECK_EQ_INT((int)td_mpris_player_position(p), 0);

  /* Capabilities gate controls. */
  CHECK_EQ_INT(td_mpris_player_set_cap(p, TD_MPRIS_CAP_PLAY, 0), TD_OK);
  CHECK_EQ_INT(td_mpris_player_cap(p, TD_MPRIS_CAP_PLAY), 0);
  CHECK_EQ_INT(td_mpris_player_play(p), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_player_set_cap(p, TD_MPRIS_CAP_PLAY, 1), TD_OK);
  /* Master control off blocks everything, even an individual-on cap. */
  CHECK_EQ_INT(td_mpris_player_set_cap(p, TD_MPRIS_CAP_CONTROL, 0), TD_OK);
  CHECK_EQ_INT(td_mpris_player_play(p), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_player_pause(p), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_player_seek(p, 1), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_player_stop(p), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_mpris_player_set_cap(p, 99, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_cap(p, 99), -1);
  CHECK_EQ_INT(td_mpris_player_set_cap(NULL, TD_MPRIS_CAP_CONTROL, 1),
               TD_ERR_INVALID);

  /* --- NULL safety --- */
  CHECK(td_mpris_player_name(NULL) == NULL);
  CHECK(td_mpris_player_title(NULL) == NULL);
  CHECK_EQ_INT(td_mpris_player_status(NULL), -1);
  CHECK_EQ_INT(td_mpris_player_volume(NULL), -1);
  CHECK_EQ_INT((int)td_mpris_player_position(NULL), -1);
  CHECK_EQ_INT((int)td_mpris_player_artist_count(NULL), 0);
  CHECK_EQ_INT(td_mpris_player_play(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_pause(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_play_pause(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_stop(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_seek(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_player_label(NULL, buf, sizeof(buf)), -1);
  CHECK_EQ_INT(td_mpris_player_label(p, NULL, 0), -1);
  td_mpris_player_destroy(NULL); /* NULL-safe */

  td_mpris_player_destroy(p);

  if (g_failures != 0) {
    fprintf(stderr, "test-mpris: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-mpris: ok\n");
  return 0;
}
