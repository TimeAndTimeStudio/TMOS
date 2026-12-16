/* test-mpris-dbus.c — org.mpris.MediaPlayer2.Player property codec (phase M7,
 * pure fixture). */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-mpris-dbus.h"

/* Add a variant dictionary entry with a string value. */
static void put_s(td_dbus_writer *w, const char *key, const char *value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "s");
  td_dbus_w_string(w, value);
}

static void put_b(td_dbus_writer *w, const char *key, int value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "b");
  td_dbus_w_bool(w, value);
}

int main(void) {
  /* Defaults: everything unknown / empty. */
  td_mpris_dbus_state st;
  td_mpris_dbus_state_init(&st);
  CHECK_EQ_INT(st.playback_status, -1);
  CHECK_EQ_INT(st.loop_status, -1);
  CHECK_EQ_INT(st.shuffle, -1);
  CHECK_EQ_INT(st.volume_pct, -1);
  CHECK_EQ_INT((int)st.position_us, -1);
  CHECK_EQ_INT((int)st.length_us, -1);
  CHECK_EQ_INT(st.can_play, -1);
  CHECK_EQ_INT(st.can_seek, -1);
  CHECK_EQ_INT((int)st.artist_count, 0);
  CHECK(st.title[0] == '\0');
  td_mpris_dbus_state_init(NULL); /* no-op */

  unsigned char body[2048];
  size_t len = 0;

  /* --- method-call bodies --- */
  td_dbus_reader r;
  char s1[128];
  char s2[128];

  CHECK_EQ_INT(td_mpris_dbus_build_get_all(TD_MPRIS_DBUS_PLAYER_IFACE, body,
                                           sizeof(body), &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  CHECK_EQ_INT(td_dbus_r_string(&r, s1, sizeof(s1)), TD_OK);
  CHECK(strcmp(s1, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);

  CHECK_EQ_INT(td_mpris_dbus_build_get(TD_MPRIS_DBUS_PLAYER_IFACE, "Volume",
                                       body, sizeof(body), &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  CHECK_EQ_INT(td_dbus_r_string(&r, s1, sizeof(s1)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, s2, sizeof(s2)), TD_OK);
  CHECK(strcmp(s1, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);
  CHECK(strcmp(s2, "Volume") == 0);

  CHECK_EQ_INT(td_mpris_dbus_build_set_volume(42, body, sizeof(body), &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  char sig[8];
  double dv = 0;
  CHECK_EQ_INT(td_dbus_r_string(&r, s1, sizeof(s1)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, s2, sizeof(s2)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_double(&r, &dv), TD_OK);
  CHECK(strcmp(s1, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);
  CHECK(strcmp(s2, "Volume") == 0);
  CHECK(strcmp(sig, "d") == 0);
  CHECK(dv > 0.419 && dv < 0.421);
  CHECK_EQ_INT(td_mpris_dbus_build_set_volume(101, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_set_volume(-1, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_set_volume(0, body, 2, &len), TD_ERR_IO);

  /* LoopStatus + Shuffle property writes. */
  CHECK_EQ_INT(td_mpris_dbus_build_set_loop_status("Track", body, sizeof(body),
                                                   &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  char ls[32];
  CHECK_EQ_INT(td_dbus_r_string(&r, s1, sizeof(s1)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, s2, sizeof(s2)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, ls, sizeof(ls)), TD_OK);
  CHECK(strcmp(s1, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);
  CHECK(strcmp(s2, "LoopStatus") == 0);
  CHECK(strcmp(sig, "s") == 0);
  CHECK(strcmp(ls, "Track") == 0);
  CHECK_EQ_INT(td_mpris_dbus_build_set_loop_status("Bogus", body, sizeof(body),
                                                   &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_set_loop_status(NULL, body, sizeof(body),
                                                   &len),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_mpris_dbus_build_set_shuffle(1, body, sizeof(body), &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  int sh = -1;
  CHECK_EQ_INT(td_dbus_r_string(&r, s1, sizeof(s1)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_string(&r, s2, sizeof(s2)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_variant_header(&r, sig, sizeof(sig)), TD_OK);
  CHECK_EQ_INT(td_dbus_r_bool(&r, &sh), TD_OK);
  CHECK(strcmp(s1, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);
  CHECK(strcmp(s2, "Shuffle") == 0);
  CHECK(strcmp(sig, "b") == 0);
  CHECK_EQ_INT(sh, 1);
  CHECK_EQ_INT(td_mpris_dbus_build_set_shuffle(2, body, sizeof(body), &len),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_mpris_dbus_build_empty(body, sizeof(body), &len), TD_OK);
  CHECK_EQ_INT((int)len, 0);
  CHECK_EQ_INT(td_mpris_dbus_build_empty(NULL, 0, NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_mpris_dbus_build_seek(-500000, body, sizeof(body), &len),
               TD_OK);
  td_dbus_reader_init(&r, body, len);
  uint64_t offset = 0;
  CHECK_EQ_INT(td_dbus_r_u64(&r, &offset), TD_OK);
  CHECK_EQ_INT((int64_t)offset, -500000);

  /* --- full property dictionary --- */
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  td_dbus_array_mark mdmark;
  td_dbus_array_mark amark;
  td_dbus_w_array_open(&w, '{', &mark);
  put_s(&w, "PlaybackStatus", "Playing");
  put_s(&w, "LoopStatus", "Playlist");
  put_b(&w, "Shuffle", 1);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Volume");
  td_dbus_w_variant_header(&w, "d");
  td_dbus_w_double(&w, 0.35);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Position");
  td_dbus_w_variant_header(&w, "x");
  td_dbus_w_u64(&w, 1200000);
  put_b(&w, "CanPlay", 1);
  put_b(&w, "CanPause", 0);
  put_b(&w, "CanGoNext", 1);
  put_b(&w, "CanGoPrevious", 0);
  put_b(&w, "CanSeek", 1);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Metadata");
  td_dbus_w_variant_header(&w, "a{sv}");
  td_dbus_w_array_open(&w, '{', &mdmark);
  put_s(&w, "xesam:title", "Song");
  put_s(&w, "xesam:album", "Album");
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "xesam:artist");
  td_dbus_w_variant_header(&w, "as");
  td_dbus_w_array_open(&w, 's', &amark);
  td_dbus_w_string(&w, "Artist One");
  td_dbus_w_string(&w, "Artist Two");
  td_dbus_w_array_close(&w, &amark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "mpris:length");
  td_dbus_w_variant_header(&w, "x");
  td_dbus_w_u64(&w, 3000000);
  /* Unknown metadata keys are skipped by type. */
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "xesam:genre");
  td_dbus_w_variant_header(&w, "as");
  td_dbus_w_array_open(&w, 's', &amark);
  td_dbus_w_string(&w, "Rock");
  td_dbus_w_array_close(&w, &amark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "xesam:trackNumber");
  td_dbus_w_variant_header(&w, "i");
  td_dbus_w_u32(&w, 5);
  td_dbus_w_array_close(&w, &mdmark);
  /* Unknown top-level key is skipped by type too. */
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "SomeUnknown");
  td_dbus_w_variant_header(&w, "u");
  td_dbus_w_u32(&w, 7);
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(w.failed, 0);

  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
  CHECK_EQ_INT(st.playback_status, 2);
  CHECK_EQ_INT(st.loop_status, 2);
  CHECK_EQ_INT(st.shuffle, 1);
  CHECK_EQ_INT(st.volume_pct, 35);
  CHECK_EQ_INT((int)st.position_us, 1200000);
  CHECK_EQ_INT((int)st.length_us, 3000000);
  CHECK_EQ_INT(st.can_play, 1);
  CHECK_EQ_INT(st.can_pause, 0);
  CHECK_EQ_INT(st.can_go_next, 1);
  CHECK_EQ_INT(st.can_go_previous, 0);
  CHECK_EQ_INT(st.can_seek, 1);
  CHECK(strcmp(st.title, "Song") == 0);
  CHECK(strcmp(st.album, "Album") == 0);
  CHECK_EQ_INT((int)st.artist_count, 2);
  CHECK(strcmp(st.artists[0], "Artist One") == 0);
  CHECK(strcmp(st.artists[1], "Artist Two") == 0);

  /* Partial update merges into the existing state (PropertiesChanged). */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_array_open(&w, '{', &mark);
  put_s(&w, "PlaybackStatus", "Paused");
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Volume");
  td_dbus_w_variant_header(&w, "d");
  td_dbus_w_double(&w, 1.5); /* clamped to 100 */
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
  CHECK_EQ_INT(st.playback_status, 1);
  CHECK_EQ_INT(st.volume_pct, 100);
  CHECK(strcmp(st.title, "Song") == 0); /* untouched */

  /* Remaining status spellings. */
  const char *statuses[] = {"Stopped", "Playing", "Paused"};
  const int status_values[] = {0, 2, 1};
  for (int i = 0; i < 3; i++) {
    td_dbus_writer_init(&w, body, sizeof(body));
    td_dbus_w_array_open(&w, '{', &mark);
    put_s(&w, "PlaybackStatus", statuses[i]);
    td_dbus_w_array_close(&w, &mark);
    CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
    CHECK_EQ_INT(st.playback_status, status_values[i]);
  }
  const char *loops[] = {"None", "Track", "Playlist"};
  const int loop_values[] = {0, 1, 2};
  for (int i = 0; i < 3; i++) {
    td_dbus_writer_init(&w, body, sizeof(body));
    td_dbus_w_array_open(&w, '{', &mark);
    put_s(&w, "LoopStatus", loops[i]);
    td_dbus_w_array_close(&w, &mark);
    CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
    CHECK_EQ_INT(st.loop_status, loop_values[i]);
  }

  /* Unknown status/loop strings stay "unknown" (-1). */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_array_open(&w, '{', &mark);
  put_s(&w, "PlaybackStatus", "Buffering");
  put_s(&w, "LoopStatus", "Bogus");
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
  CHECK_EQ_INT(st.playback_status, -1);
  CHECK_EQ_INT(st.loop_status, -1);

  /* Artists are capped at TD_MPRIS_DBUS_MAX_ARTISTS. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Metadata");
  td_dbus_w_variant_header(&w, "a{sv}");
  td_dbus_w_array_open(&w, '{', &mdmark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "xesam:artist");
  td_dbus_w_variant_header(&w, "as");
  td_dbus_w_array_open(&w, 's', &amark);
  for (int i = 0; i < 6; i++) {
    char name[32];
    snprintf(name, sizeof(name), "A%d", i);
    td_dbus_w_string(&w, name);
  }
  td_dbus_w_array_close(&w, &amark);
  td_dbus_w_array_close(&w, &mdmark);
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_OK);
  CHECK_EQ_INT((int)st.artist_count, TD_MPRIS_DBUS_MAX_ARTISTS);
  CHECK(strcmp(st.artists[0], "A0") == 0);
  CHECK(strcmp(st.artists[3], "A3") == 0);

  /* Errors: NULL, truncated, unsupported variant type. */
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(NULL, 0, &st), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, 4, &st), TD_ERR_IO);

  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Odd");
  td_dbus_w_variant_header(&w, "v");
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len, &st), TD_ERR_IO);

  /* Trailing garbage after a valid dictionary is rejected (array length is
   * authoritative, so a truncated final value must fail). */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_array_open(&w, '{', &mark);
  put_s(&w, "PlaybackStatus", "Playing");
  td_dbus_w_array_close(&w, &mark);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties(body, w.len - 1, &st),
               TD_ERR_IO);

  /* --- PropertiesChanged(s interface, a{sv} changed, as invalidated) --- */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, TD_MPRIS_DBUS_PLAYER_IFACE);
  td_dbus_w_array_open(&w, '{', &mark);
  put_s(&w, "PlaybackStatus", "Paused");
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "Volume");
  td_dbus_w_variant_header(&w, "d");
  td_dbus_w_double(&w, 0.5);
  td_dbus_w_array_close(&w, &mark);
  td_dbus_w_array_open(&w, 's', &amark);
  td_dbus_w_string(&w, "Metadata");
  td_dbus_w_array_close(&w, &amark);

  td_mpris_dbus_state_init(&st);
  char changed_iface[128];
  CHECK_EQ_INT(td_mpris_dbus_parse_properties_changed(
                   body, w.len, changed_iface, sizeof(changed_iface), &st),
               TD_OK);
  CHECK(strcmp(changed_iface, TD_MPRIS_DBUS_PLAYER_IFACE) == 0);
  CHECK_EQ_INT(st.playback_status, 1);
  CHECK_EQ_INT(st.volume_pct, 50);

  /* The interface output may be NULL and a NULL state only validates shape. */
  CHECK_EQ_INT(td_mpris_dbus_parse_properties_changed(body, w.len, NULL, 0, &st),
               TD_OK);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties_changed(
                   body, w.len, changed_iface, sizeof(changed_iface), NULL),
               TD_OK);

  /* Errors. */
  CHECK_EQ_INT(td_mpris_dbus_parse_properties_changed(NULL, 0, changed_iface,
                                                      sizeof(changed_iface), &st),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_parse_properties_changed(body, 2, changed_iface,
                                                      sizeof(changed_iface), &st),
               TD_ERR_IO);

  /* Build errors. */
  CHECK_EQ_INT(td_mpris_dbus_build_get_all(NULL, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_get_all("i", NULL, 0, &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_get_all("i", body, sizeof(body), NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_get("i", NULL, body, sizeof(body), &len),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_get_all(TD_MPRIS_DBUS_PLAYER_IFACE, body, 2,
                                           &len),
               TD_ERR_IO);
  CHECK_EQ_INT(td_mpris_dbus_build_seek(0, NULL, 0, &len), TD_ERR_INVALID);
  CHECK_EQ_INT(td_mpris_dbus_build_seek(0, body, sizeof(body), NULL),
               TD_ERR_INVALID);

  if (g_failures != 0) {
    fprintf(stderr, "test-mpris-dbus: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-mpris-dbus: ok\n");
  return 0;
}
