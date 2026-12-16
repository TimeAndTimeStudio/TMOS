/* td-media.c — media keys (phase M5, plan §7; OSD + audio).
 *
 * Maps the volume/brightness media keys to an action, and describes what the
 * action does (target + step).  The shell/settings daemon turns that into an OSD
 * update (M4) and, later, a real audio/brightness change (M7).  Pure and
 * testable.
 */
#include "td-config.h"

td_media td_media_from_key(uint16_t keycode) {
  switch (keycode) {
  case TD_MEDIA_KEY_VOLUMEUP:
    return TD_MEDIA_VOLUME_UP;
  case TD_MEDIA_KEY_VOLUMEDOWN:
    return TD_MEDIA_VOLUME_DOWN;
  case TD_MEDIA_KEY_MUTE:
    return TD_MEDIA_VOLUME_MUTE;
  case TD_MEDIA_KEY_BRIGHTNESSUP:
    return TD_MEDIA_BRIGHTNESS_UP;
  case TD_MEDIA_KEY_BRIGHTNESSDOWN:
    return TD_MEDIA_BRIGHTNESS_DOWN;
  default:
    return TD_MEDIA_NONE;
  }
}

const char *td_media_name(td_media m) {
  switch (m) {
  case TD_MEDIA_NONE:
    return "none";
  case TD_MEDIA_VOLUME_UP:
    return "volume-up";
  case TD_MEDIA_VOLUME_DOWN:
    return "volume-down";
  case TD_MEDIA_VOLUME_MUTE:
    return "volume-mute";
  case TD_MEDIA_BRIGHTNESS_UP:
    return "brightness-up";
  case TD_MEDIA_BRIGHTNESS_DOWN:
    return "brightness-down";
  }
  return NULL;
}

td_media_target td_media_target_of(td_media m) {
  switch (m) {
  case TD_MEDIA_VOLUME_UP:
  case TD_MEDIA_VOLUME_DOWN:
  case TD_MEDIA_VOLUME_MUTE:
    return TD_MEDIA_TARGET_VOLUME;
  case TD_MEDIA_BRIGHTNESS_UP:
  case TD_MEDIA_BRIGHTNESS_DOWN:
    return TD_MEDIA_TARGET_BRIGHTNESS;
  default:
    return TD_MEDIA_TARGET_NONE;
  }
}

int td_media_delta(td_media m) {
  switch (m) {
  case TD_MEDIA_VOLUME_UP:
  case TD_MEDIA_BRIGHTNESS_UP:
    return 1;
  case TD_MEDIA_VOLUME_DOWN:
  case TD_MEDIA_BRIGHTNESS_DOWN:
    return -1;
  default:
    return 0; /* mute / none */
  }
}

int td_media_is_mute(td_media m) { return m == TD_MEDIA_VOLUME_MUTE; }
