/* test-media.c — media keys (phase M5). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"

int main(void) {
  /* Keycode -> action. */
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_VOLUMEUP), TD_MEDIA_VOLUME_UP);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_VOLUMEDOWN),
               TD_MEDIA_VOLUME_DOWN);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_MUTE), TD_MEDIA_VOLUME_MUTE);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_BRIGHTNESSUP),
               TD_MEDIA_BRIGHTNESS_UP);
  CHECK_EQ_INT(td_media_from_key(TD_MEDIA_KEY_BRIGHTNESSDOWN),
               TD_MEDIA_BRIGHTNESS_DOWN);
  CHECK_EQ_INT(td_media_from_key(30 /* 'a' */), TD_MEDIA_NONE);
  CHECK_EQ_INT(td_media_from_key(0), TD_MEDIA_NONE);

  /* Evdev code values. */
  CHECK_EQ_INT(TD_MEDIA_KEY_MUTE, 113);
  CHECK_EQ_INT(TD_MEDIA_KEY_VOLUMEDOWN, 114);
  CHECK_EQ_INT(TD_MEDIA_KEY_VOLUMEUP, 115);
  CHECK_EQ_INT(TD_MEDIA_KEY_BRIGHTNESSDOWN, 224);
  CHECK_EQ_INT(TD_MEDIA_KEY_BRIGHTNESSUP, 225);

  /* Names. */
  CHECK(strcmp(td_media_name(TD_MEDIA_NONE), "none") == 0);
  CHECK(strcmp(td_media_name(TD_MEDIA_VOLUME_UP), "volume-up") == 0);
  CHECK(strcmp(td_media_name(TD_MEDIA_VOLUME_DOWN), "volume-down") == 0);
  CHECK(strcmp(td_media_name(TD_MEDIA_VOLUME_MUTE), "volume-mute") == 0);
  CHECK(strcmp(td_media_name(TD_MEDIA_BRIGHTNESS_UP), "brightness-up") == 0);
  CHECK(strcmp(td_media_name(TD_MEDIA_BRIGHTNESS_DOWN), "brightness-down") == 0);
  CHECK(td_media_name((td_media)99) == NULL);

  /* Targets. */
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_VOLUME_UP), TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_VOLUME_DOWN),
               TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_VOLUME_MUTE),
               TD_MEDIA_TARGET_VOLUME);
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_BRIGHTNESS_UP),
               TD_MEDIA_TARGET_BRIGHTNESS);
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_BRIGHTNESS_DOWN),
               TD_MEDIA_TARGET_BRIGHTNESS);
  CHECK_EQ_INT(td_media_target_of(TD_MEDIA_NONE), TD_MEDIA_TARGET_NONE);
  CHECK_EQ_INT(td_media_target_of((td_media)99), TD_MEDIA_TARGET_NONE);

  /* Deltas. */
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_VOLUME_UP), 1);
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_VOLUME_DOWN), -1);
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_VOLUME_MUTE), 0);
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_BRIGHTNESS_UP), 1);
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_BRIGHTNESS_DOWN), -1);
  CHECK_EQ_INT(td_media_delta(TD_MEDIA_NONE), 0);

  /* Mute flag. */
  CHECK_EQ_INT(td_media_is_mute(TD_MEDIA_VOLUME_MUTE), 1);
  CHECK_EQ_INT(td_media_is_mute(TD_MEDIA_VOLUME_UP), 0);
  CHECK_EQ_INT(td_media_is_mute(TD_MEDIA_BRIGHTNESS_UP), 0);
  CHECK_EQ_INT(td_media_is_mute(TD_MEDIA_NONE), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-media: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
