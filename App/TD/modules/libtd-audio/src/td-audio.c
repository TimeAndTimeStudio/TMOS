/* td-audio.c — libtd-audio: PCM/mixer model (plan M7).
 *
 * The real backend drives ALSA directly on /dev/snd (no libasound); this file
 * is the pure device/control model it feeds: enumerated PCM devices, an active
 * playback route and mixer controls with percent<->raw volume and mute.  No I/O
 * here so it is fixture-testable.
 */
#include "td-audio.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "td-core.h"
#include "td-error.h"

TD_MODULE_DEFINE(td_audio_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_AUDIO_ABI_VERSION)

int td_audio_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  return 0;
}

struct td_audio_device {
  char *name;
  int dir;
  uint32_t channels;
  uint32_t rate;
};

struct td_audio_control {
  char *name;
  int32_t min;
  int32_t max;
  int32_t value;
  int mute;
};

struct td_audio_mixer {
  struct td_audio_device *devices;
  uint32_t device_count;
  uint32_t device_cap;

  struct td_audio_control *controls;
  uint32_t control_count;
  uint32_t control_cap;

  char *route;
};

td_audio_mixer *td_audio_mixer_create(void) {
  return calloc(1, sizeof(td_audio_mixer));
}

void td_audio_mixer_destroy(td_audio_mixer *m) {
  if (m == NULL) {
    return;
  }
  for (uint32_t i = 0; i < m->device_count; i++) {
    free(m->devices[i].name);
  }
  free(m->devices);
  for (uint32_t i = 0; i < m->control_count; i++) {
    free(m->controls[i].name);
  }
  free(m->controls);
  free(m->route);
  free(m);
}

static char *dup_str(const char *s) {
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, s, n + 1);
  }
  return copy;
}

int td_audio_mixer_add_device(td_audio_mixer *m, const char *name, int dir,
                              uint32_t channels, uint32_t rate) {
  if (m == NULL || name == NULL || name[0] == '\0' ||
      (dir != TD_AUDIO_PLAYBACK && dir != TD_AUDIO_CAPTURE) || channels == 0 ||
      rate == 0) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < m->device_count; i++) {
    if (strcmp(m->devices[i].name, name) == 0) {
      m->devices[i].dir = dir;
      m->devices[i].channels = channels;
      m->devices[i].rate = rate;
      return TD_OK;
    }
  }
  if (m->device_count == m->device_cap) {
    uint32_t ncap = m->device_cap == 0 ? 4 : m->device_cap * 2;
    struct td_audio_device *nd = realloc(m->devices, ncap * sizeof(*nd));
    if (nd == NULL) {
      return TD_ERR_NOMEM;
    }
    m->devices = nd;
    m->device_cap = ncap;
  }
  char *copy = dup_str(name);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  m->devices[m->device_count].name = copy;
  m->devices[m->device_count].dir = dir;
  m->devices[m->device_count].channels = channels;
  m->devices[m->device_count].rate = rate;
  m->device_count++;
  return TD_OK;
}

uint32_t td_audio_mixer_device_count(const td_audio_mixer *m) {
  return m != NULL ? m->device_count : 0;
}

static const struct td_audio_device *device_at(const td_audio_mixer *m,
                                               uint32_t i) {
  if (m == NULL || i >= m->device_count) {
    return NULL;
  }
  return &m->devices[i];
}

const char *td_audio_mixer_device_name(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_device *d = device_at(m, i);
  return d != NULL ? d->name : NULL;
}
int td_audio_mixer_device_dir(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_device *d = device_at(m, i);
  return d != NULL ? d->dir : -1;
}
uint32_t td_audio_mixer_device_channels(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_device *d = device_at(m, i);
  return d != NULL ? d->channels : 0;
}
uint32_t td_audio_mixer_device_rate(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_device *d = device_at(m, i);
  return d != NULL ? d->rate : 0;
}

int td_audio_mixer_set_route(td_audio_mixer *m, const char *name) {
  if (m == NULL || name == NULL) {
    return TD_ERR_INVALID;
  }
  const struct td_audio_device *found = NULL;
  for (uint32_t i = 0; i < m->device_count; i++) {
    if (strcmp(m->devices[i].name, name) == 0) {
      found = &m->devices[i];
      break;
    }
  }
  if (found == NULL || found->dir != TD_AUDIO_PLAYBACK) {
    return TD_ERR_NOTFOUND;
  }
  char *copy = dup_str(name);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  free(m->route);
  m->route = copy;
  return TD_OK;
}

const char *td_audio_mixer_route(const td_audio_mixer *m) {
  return m != NULL ? m->route : NULL;
}

int td_audio_mixer_add_control(td_audio_mixer *m, const char *name, int32_t min,
                               int32_t max, int32_t value, int mute) {
  if (m == NULL || name == NULL || name[0] == '\0' || min >= max ||
      value < min || value > max) {
    return TD_ERR_INVALID;
  }
  int mval = mute != 0 ? 1 : 0;
  for (uint32_t i = 0; i < m->control_count; i++) {
    if (strcmp(m->controls[i].name, name) == 0) {
      m->controls[i].min = min;
      m->controls[i].max = max;
      m->controls[i].value = value;
      m->controls[i].mute = mval;
      return TD_OK;
    }
  }
  if (m->control_count == m->control_cap) {
    uint32_t ncap = m->control_cap == 0 ? 4 : m->control_cap * 2;
    struct td_audio_control *nc = realloc(m->controls, ncap * sizeof(*nc));
    if (nc == NULL) {
      return TD_ERR_NOMEM;
    }
    m->controls = nc;
    m->control_cap = ncap;
  }
  char *copy = dup_str(name);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  m->controls[m->control_count].name = copy;
  m->controls[m->control_count].min = min;
  m->controls[m->control_count].max = max;
  m->controls[m->control_count].value = value;
  m->controls[m->control_count].mute = mval;
  m->control_count++;
  return TD_OK;
}

uint32_t td_audio_mixer_control_count(const td_audio_mixer *m) {
  return m != NULL ? m->control_count : 0;
}

static const struct td_audio_control *control_at(const td_audio_mixer *m,
                                                 uint32_t i) {
  if (m == NULL || i >= m->control_count) {
    return NULL;
  }
  return &m->controls[i];
}

const char *td_audio_mixer_control_name(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_control *c = control_at(m, i);
  return c != NULL ? c->name : NULL;
}
int32_t td_audio_mixer_control_value(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_control *c = control_at(m, i);
  return c != NULL ? c->value : -1;
}
int td_audio_mixer_control_mute(const td_audio_mixer *m, uint32_t i) {
  const struct td_audio_control *c = control_at(m, i);
  return c != NULL ? c->mute : -1;
}

static struct td_audio_control *find_control(td_audio_mixer *m,
                                             const char *name) {
  if (m == NULL || name == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < m->control_count; i++) {
    if (strcmp(m->controls[i].name, name) == 0) {
      return &m->controls[i];
    }
  }
  return NULL;
}

static const struct td_audio_control *find_control_c(const td_audio_mixer *m,
                                                     const char *name) {
  if (m == NULL || name == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < m->control_count; i++) {
    if (strcmp(m->controls[i].name, name) == 0) {
      return &m->controls[i];
    }
  }
  return NULL;
}

int32_t td_audio_volume_to_raw(int32_t min, int32_t max, int pct) {
  if (min >= max) {
    return -1;
  }
  if (pct < 0) {
    pct = 0;
  }
  if (pct > TD_AUDIO_VOLUME_MAX) {
    pct = TD_AUDIO_VOLUME_MAX;
  }
  return min + (int32_t)(((int64_t)(max - min) * pct) / TD_AUDIO_VOLUME_MAX);
}

int td_audio_volume_to_pct(int32_t min, int32_t max, int32_t raw) {
  if (min >= max) {
    return -1;
  }
  if (raw < min) {
    raw = min;
  }
  if (raw > max) {
    raw = max;
  }
  int32_t span = max - min;
  int64_t num = (int64_t)(raw - min) * TD_AUDIO_VOLUME_MAX + span / 2;
  return (int)(num / span);
}

int td_audio_mixer_set_volume_pct(td_audio_mixer *m, const char *control,
                                  int pct) {
  struct td_audio_control *c = find_control(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  c->value = td_audio_volume_to_raw(c->min, c->max, pct);
  return TD_OK;
}

int td_audio_mixer_volume_pct(const td_audio_mixer *m, const char *control) {
  const struct td_audio_control *c = find_control_c(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  return td_audio_volume_to_pct(c->min, c->max, c->value);
}

int td_audio_mixer_step_volume(td_audio_mixer *m, const char *control,
                               int delta) {
  struct td_audio_control *c = find_control(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  int pct = td_audio_volume_to_pct(c->min, c->max, c->value) + delta;
  if (pct < 0) {
    pct = 0;
  }
  if (pct > TD_AUDIO_VOLUME_MAX) {
    pct = TD_AUDIO_VOLUME_MAX;
  }
  c->value = td_audio_volume_to_raw(c->min, c->max, pct);
  return TD_OK;
}

int td_audio_mixer_set_mute(td_audio_mixer *m, const char *control, int mute) {
  struct td_audio_control *c = find_control(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  c->mute = mute != 0 ? 1 : 0;
  return TD_OK;
}

int td_audio_mixer_mute(const td_audio_mixer *m, const char *control) {
  const struct td_audio_control *c = find_control_c(m, control);
  if (c == NULL) {
    return -1;
  }
  return c->mute;
}

int td_audio_mixer_toggle_mute(td_audio_mixer *m, const char *control) {
  struct td_audio_control *c = find_control(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  c->mute = !c->mute;
  return TD_OK;
}

int td_audio_mixer_apply_media(td_audio_mixer *m, const char *control,
                               td_media action, int step, int *target,
                               int *level) {
  if (target != NULL) {
    *target = TD_MEDIA_TARGET_NONE;
  }
  if (level != NULL) {
    *level = -1;
  }
  if (m == NULL || control == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_audio_control *c = find_control(m, control);
  if (c == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (step <= 0) {
    step = 1;
  }

  td_media_target t = td_media_target_of(action);
  if (target != NULL) {
    *target = t;
  }
  if (t == TD_MEDIA_TARGET_BRIGHTNESS || t == TD_MEDIA_TARGET_NONE) {
    /* Not audio: the caller drives the brightness/none path. */
    return TD_OK;
  }

  if (td_media_is_mute(action)) {
    c->mute = !c->mute;
  } else {
    int delta = td_media_delta(action);
    if (delta != 0) {
      int pct = td_audio_volume_to_pct(c->min, c->max, c->value) + delta * step;
      if (pct < 0) {
        pct = 0;
      }
      if (pct > TD_AUDIO_VOLUME_MAX) {
        pct = TD_AUDIO_VOLUME_MAX;
      }
      c->value = td_audio_volume_to_raw(c->min, c->max, pct);
    }
  }
  if (level != NULL) {
    *level = td_audio_volume_to_pct(c->min, c->max, c->value);
  }
  return TD_OK;
}

int td_audio_handle_media_key(td_audio_mixer *m, const char *control,
                              const char *ctl_path, uint16_t keycode,
                              int step, int *target, int *level, int *muted) {
  if (target != NULL) {
    *target = TD_MEDIA_TARGET_NONE;
  }
  if (level != NULL) {
    *level = -1;
  }
  if (muted != NULL) {
    *muted = -1;
  }
  if (m == NULL || control == NULL) {
    return TD_ERR_INVALID;
  }
  td_media action = td_media_from_key(keycode);
  if (action == TD_MEDIA_NONE) {
    return TD_ERR_INVALID;
  }

  int tgt = TD_MEDIA_TARGET_NONE;
  int lv = -1;
  int rc = td_audio_mixer_apply_media(m, control, action, step, &tgt, &lv);
  if (rc != TD_OK) {
    return rc;
  }

  int mute = td_audio_mixer_mute(m, control);
  if (ctl_path != NULL && ctl_path[0] != '\0' &&
      tgt == TD_MEDIA_TARGET_VOLUME) {
    rc = td_audio_mixer_write_control(m, ctl_path, control);
    if (rc != TD_OK) {
      return rc;
    }
  }

  if (target != NULL) {
    *target = tgt;
  }
  if (level != NULL) {
    *level = lv;
  }
  if (muted != NULL) {
    *muted = mute;
  }
  return TD_OK;
}

/* Bhaskara I sine approximation — no libm dependency (the build links no
 * math library).  Max error ~1.6e-3 on [0, pi], fine for a test tone. */
static double sine_approx(double phase) {
  const double pi = 3.14159265358979323846;
  double sign = 1.0;
  if (phase > pi) {
    phase -= pi;
    sign = -1.0;
  }
  double x = phase * (pi - phase);
  return sign * (16.0 * x) / (5.0 * pi * pi - 4.0 * x);
}

int td_audio_tone_fill(int16_t *buf, uint32_t frames, uint32_t channels,
                       uint32_t rate, double freq_hz, int amplitude) {
  if (buf == NULL || frames == 0 || channels == 0 || rate == 0 ||
      freq_hz <= 0.0 || amplitude <= 0 || amplitude > 32767) {
    return TD_ERR_INVALID;
  }
  const double pi = 3.14159265358979323846;
  const double two_pi = 2.0 * pi;
  double step = two_pi * freq_hz / (double)rate;
  double phase = 0.0;
  for (uint32_t f = 0; f < frames; f++) {
    int16_t s = (int16_t)(sine_approx(phase) * (double)amplitude);
    for (uint32_t c = 0; c < channels; c++) {
      buf[(size_t)f * channels + c] = s;
    }
    phase += step;
    while (phase >= two_pi) {
      phase -= two_pi;
    }
  }
  return TD_OK;
}
