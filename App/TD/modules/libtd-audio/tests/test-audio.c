/* test-audio.c — ABI/link smoke test for libtd-audio (phase M0 stub). */
#include <string.h>

#include "test.h"
#include "td-audio.h"
#include "td-core.h"

int main(void) {
  const td_module_info *info = td_audio_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_AUDIO_ABI_VERSION), 0);
  /* reject a bumped ABI */
  {
    td_module_info bad = *info;
    bad.abi_version = TD_AUDIO_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_AUDIO_ABI_VERSION) != 0);
  }
  /* dep on libtd-core links and its ABI guard passes */
  CHECK_EQ_INT(td_audio_selftest(), 0);

  /* --- PCM device registry --- */
  td_audio_mixer *m = td_audio_mixer_create();
  CHECK(m != NULL);
  CHECK_EQ_INT((int)td_audio_mixer_device_count(m), 0);
  CHECK(td_audio_mixer_route(m) == NULL);

  CHECK_EQ_INT(td_audio_mixer_add_device(m, "default", TD_AUDIO_PLAYBACK,
                                         TD_AUDIO_DEFAULT_CHANNELS,
                                         TD_AUDIO_DEFAULT_RATE),
               TD_OK);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "mic", TD_AUDIO_CAPTURE, 1, 44100),
               TD_OK);
  CHECK_EQ_INT((int)td_audio_mixer_device_count(m), 2);
  CHECK(strcmp(td_audio_mixer_device_name(m, 0), "default") == 0);
  CHECK_EQ_INT(td_audio_mixer_device_dir(m, 0), TD_AUDIO_PLAYBACK);
  CHECK_EQ_INT((int)td_audio_mixer_device_channels(m, 0), 2);
  CHECK_EQ_INT((int)td_audio_mixer_device_rate(m, 0), 48000);
  CHECK_EQ_INT(td_audio_mixer_device_dir(m, 1), TD_AUDIO_CAPTURE);
  CHECK(td_audio_mixer_device_name(m, 9) == NULL);
  CHECK_EQ_INT(td_audio_mixer_device_dir(m, 9), -1);
  /* Duplicate name replaces in place. */
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "default", TD_AUDIO_PLAYBACK, 6,
                                         96000),
               TD_OK);
  CHECK_EQ_INT((int)td_audio_mixer_device_count(m), 2);
  CHECK_EQ_INT((int)td_audio_mixer_device_channels(m, 0), 6);
  /* Validation. */
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "", TD_AUDIO_PLAYBACK, 2, 48000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, NULL, TD_AUDIO_PLAYBACK, 2, 48000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "x", 9, 2, 48000), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "x", TD_AUDIO_PLAYBACK, 0, 48000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_device(m, "x", TD_AUDIO_PLAYBACK, 2, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_device(NULL, "x", TD_AUDIO_PLAYBACK, 2, 48000),
               TD_ERR_INVALID);

  /* Route must be an existing playback device. */
  CHECK_EQ_INT(td_audio_mixer_set_route(m, "default"), TD_OK);
  CHECK(strcmp(td_audio_mixer_route(m), "default") == 0);
  CHECK_EQ_INT(td_audio_mixer_set_route(m, "mic"), TD_ERR_NOTFOUND); /* capture */
  CHECK_EQ_INT(td_audio_mixer_set_route(m, "nope"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_set_route(m, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_set_route(NULL, "default"), TD_ERR_INVALID);

  /* --- controls --- */
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "Master", 0, 100, 50, 0), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "PCM", 0, 255, 200, 1), TD_OK);
  CHECK_EQ_INT((int)td_audio_mixer_control_count(m), 2);
  CHECK(strcmp(td_audio_mixer_control_name(m, 0), "Master") == 0);
  CHECK_EQ_INT(td_audio_mixer_control_value(m, 0), 50);
  CHECK_EQ_INT(td_audio_mixer_control_mute(m, 0), 0);
  CHECK_EQ_INT(td_audio_mixer_control_value(m, 1), 200);
  CHECK_EQ_INT(td_audio_mixer_control_mute(m, 1), 1);
  CHECK(td_audio_mixer_control_name(m, 9) == NULL);
  CHECK_EQ_INT(td_audio_mixer_control_value(m, 9), -1);
  CHECK_EQ_INT(td_audio_mixer_control_mute(m, 9), -1);
  /* Duplicate replaces. */
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "Master", 0, 100, 10, 1), TD_OK);
  CHECK_EQ_INT((int)td_audio_mixer_control_count(m), 2);
  CHECK_EQ_INT(td_audio_mixer_control_value(m, 0), 10);
  /* Validation. */
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "bad", 10, 0, 5, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "bad", 0, 100, 200, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_control(m, "", 0, 100, 50, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_add_control(NULL, "x", 0, 100, 50, 0),
               TD_ERR_INVALID);

  /* --- percent <-> raw --- */
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 100, 0), 0);
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 100, 50), 50);
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 100, 100), 100);
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 100, 150), 100); /* clamped */
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 100, -5), 0);    /* clamped */
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 255, 50), 127);
  CHECK_EQ_INT(td_audio_volume_to_raw(0, 255, 100), 255);
  CHECK_EQ_INT(td_audio_volume_to_raw(-50, 50, 0), -50);
  CHECK_EQ_INT(td_audio_volume_to_raw(-50, 50, 50), 0);
  CHECK_EQ_INT(td_audio_volume_to_raw(-50, 50, 100), 50);
  CHECK_EQ_INT(td_audio_volume_to_raw(100, 0, 50), -1); /* bad range */

  CHECK_EQ_INT(td_audio_volume_to_pct(0, 100, 0), 0);
  CHECK_EQ_INT(td_audio_volume_to_pct(0, 100, 50), 50);
  CHECK_EQ_INT(td_audio_volume_to_pct(0, 100, 100), 100);
  CHECK_EQ_INT(td_audio_volume_to_pct(0, 100, 150), 100); /* clamped */
  CHECK_EQ_INT(td_audio_volume_to_pct(0, 255, 127), 50);  /* rounded */
  CHECK_EQ_INT(td_audio_volume_to_pct(0, 255, 255), 100);
  CHECK_EQ_INT(td_audio_volume_to_pct(-50, 50, 0), 50);
  CHECK_EQ_INT(td_audio_volume_to_pct(100, 0, 50), -1);

  /* --- named-control helpers --- */
  CHECK_EQ_INT(td_audio_mixer_set_volume_pct(m, "Master", 75), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 75);
  CHECK_EQ_INT(td_audio_mixer_step_volume(m, "Master", 30), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 100); /* clamped */
  CHECK_EQ_INT(td_audio_mixer_step_volume(m, "Master", -5), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Master"), 95);
  CHECK_EQ_INT(td_audio_mixer_set_mute(m, "Master", 1), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 1);
  CHECK_EQ_INT(td_audio_mixer_toggle_mute(m, "Master"), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Master"), 0);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(m, "Nope"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_set_volume_pct(m, "Nope", 50), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_step_volume(m, "Nope", 1), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_set_mute(m, "Nope", 1), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_toggle_mute(m, "Nope"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_mute(m, "Nope"), -1);
  CHECK_EQ_INT(td_audio_mixer_volume_pct(NULL, "Master"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_set_volume_pct(m, NULL, 50), TD_ERR_NOTFOUND);

  td_audio_mixer_destroy(m);
  td_audio_mixer_destroy(NULL); /* NULL-safe */
  CHECK_EQ_INT((int)td_audio_mixer_device_count(NULL), 0);
  CHECK_EQ_INT((int)td_audio_mixer_control_count(NULL), 0);
  CHECK(td_audio_mixer_device_name(NULL, 0) == NULL);
  CHECK(td_audio_mixer_control_name(NULL, 0) == NULL);
  CHECK(td_audio_mixer_route(NULL) == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-audio: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-audio: ok\n");
  return 0;
}
