/* test-audio-media.c — media-key -> audio bridge (phase M7). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-audio.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  td_audio_mixer *m = td_audio_mixer_create();
  CHECK(m != NULL);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "hw:0", TD_AUDIO_PLAYBACK, 2,
                                         48000),
               TD_OK);
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "Master", 0, 100, 50, 0), TD_OK);

  int target = -1;
  int level = -1;

  /* Media-key mapping still drives the bridge. */
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_VOLUMEUP), TD_MEDIA_VOLUME_UP);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_VOLUMEDOWN),
               TD_MEDIA_VOLUME_DOWN);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_MUTE), TD_MEDIA_VOLUME_MUTE);

  /* Volume up: +step percent, type target + level reported. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_UP, 5,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(target, TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(level, 55);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 55);

  /* Step <= 0 is treated as 1. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_UP, 0,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(level, 56);

  /* Volume down clamps at 0. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_DOWN,
                                          1000, &target, &level),
               TD_OK);
  CHECK_EQ_INT(target, TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(level, 0);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 0);

  /* Volume up clamps at 100. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_UP, 1000,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(level, 100);

  /* Mute toggles and reports the (unchanged) level. */
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 0);
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_MUTE, 1,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(target, TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 1);
  CHECK_EQ_INT(level, 100);
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_MUTE, 1,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 0);

  /* Brightness is not an audio action: target reported, no level change. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_BRIGHTNESS_UP,
                                          10, &target, &level),
               TD_OK);
  CHECK_EQ_INT(target, TD_MEDIA_TARGET_BRIGHTNESS);
  CHECK_EQ_INT(level, -1);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 100);

  /* None likewise. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_NONE, 1,
                                          &target, &level),
               TD_OK);
  CHECK_EQ_INT(target, TD_MEDIA_TARGET_NONE);
  CHECK_EQ_INT(level, -1);

  /* Optional outputs may be NULL. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Master", TD_MEDIA_VOLUME_DOWN, 1,
                                          NULL, NULL),
               TD_OK);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 99);

  /* Errors. */
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, "Missing", TD_MEDIA_VOLUME_UP, 1,
                                          &target, &level),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_apply_media(NULL, "Master", TD_MEDIA_VOLUME_UP, 1,
                                          &target, &level),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_apply_media(m, NULL, TD_MEDIA_VOLUME_UP, 1,
                                          &target, &level),
               TD_ERR_INVALID);

  /* --- td_audio_handle_media_key: decode key -> apply -> optional write --- */
  CHECK_EQ_INT(td_audio_mixer_set_volume_pct(m, "Master", 50), TD_OK);
  int htarget = -1;
  int hlevel = -1;
  int hmuted = -1;

  /* Bad keycode / args. */
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", NULL, 0, 1, &htarget,
                                         &hlevel, &hmuted),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_handle_media_key(NULL, "Master", NULL,
                                         TD_MEDIA_KEY_VOLUMEUP, 1, &htarget,
                                         &hlevel, &hmuted),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_handle_media_key(m, NULL, NULL, TD_MEDIA_KEY_VOLUMEUP,
                                         1, &htarget, &hlevel, &hmuted),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Missing", NULL,
                                         TD_MEDIA_KEY_VOLUMEUP, 1, &htarget,
                                         &hlevel, &hmuted),
               TD_ERR_NOTFOUND);

  /* Volume-up key: +5 with no card path (model only). */
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", NULL,
                                         TD_MEDIA_KEY_VOLUMEUP, 5, &htarget,
                                         &hlevel, &hmuted),
               TD_OK);
  CHECK_EQ_INT(htarget, TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(hlevel, 55);
  CHECK_EQ_INT(hmuted, 0);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 55);

  /* Mute key toggles mute on the model. */
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", NULL, TD_MEDIA_KEY_MUTE,
                                         1, &htarget, &hlevel, &hmuted),
               TD_OK);
  CHECK_EQ_INT(htarget, TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(hmuted, 1);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 1);
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", NULL, TD_MEDIA_KEY_MUTE,
                                         1, &htarget, &hlevel, &hmuted),
               TD_OK);
  CHECK_EQ_INT(hmuted, 0);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 0);

  /* A bogus control-card path: the write fails as NOTFOUND.  Brightness never
   * writes, so the same path is ignored for it. */
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", "/dev/snd/controlNope",
                                         TD_MEDIA_KEY_VOLUMEDOWN, 1, &htarget,
                                         &hlevel, &hmuted),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_handle_media_key(m, "Master", "/dev/snd/controlNope",
                                         TD_MEDIA_KEY_BRIGHTNESSUP, 1, &htarget,
                                         &hlevel, &hmuted),
               TD_OK);
  CHECK_EQ_INT(htarget, TD_MEDIA_TARGET_BRIGHTNESS);

  td_audio_mixer_destroy(m);
  td_audio_mixer_destroy(NULL); /* NULL-safe */

  if (g_failures != 0) {
    fprintf(stderr, "test-audio-media: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-audio-media: ok\n");
  return 0;
}
