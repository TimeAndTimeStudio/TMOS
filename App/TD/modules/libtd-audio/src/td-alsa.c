/* td-alsa.c — real ALSA PCM probing on /dev/snd (plan M7: ALSA userspace).
 *
 * This is the first real-device half of libtd-audio: it opens a PCM node, reads
 * SNDRV_PCM_IOCTL_INFO (the kernel UAPI, no libasound) and closes it.  It never
 * configures or starts a stream, so it is silent and safe to run anywhere; the
 * pure mixer model in td-audio.c stays fixture-testable.
 */
#include "td-audio.h"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <errno.h>
#include <sound/asound.h>

#include "td-error.h"

int td_audio_probe_pcm(const char *path, td_audio_pcm_info *out) {
  if (path == NULL || out == NULL || path[0] == '\0') {
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return TD_ERR_NOTFOUND;
  }
  struct snd_pcm_info info;
  memset(&info, 0, sizeof(info));
  if (ioctl(fd, SNDRV_PCM_IOCTL_INFO, &info) < 0) {
    close(fd);
    return TD_ERR_IO;
  }
  close(fd);

  memset(out, 0, sizeof(*out));
  snprintf(out->path, sizeof(out->path), "%s", path);
  snprintf(out->id, sizeof(out->id), "%s", (const char *)info.id);
  snprintf(out->name, sizeof(out->name), "%s", (const char *)info.name);
  out->stream = info.stream == SNDRV_PCM_STREAM_CAPTURE ? TD_AUDIO_CAPTURE
                                                        : TD_AUDIO_PLAYBACK;
  out->device = (int)info.device;
  out->subdevice = (int)info.subdevice;
  out->subdevices_count = info.subdevices_count;
  out->subdevices_avail = info.subdevices_avail;
  return TD_OK;
}

static int cmp_path(const void *a, const void *b) {
  const td_audio_pcm_info *pa = a;
  const td_audio_pcm_info *pb = b;
  return strcmp(pa->path, pb->path);
}

int td_audio_probe_scan(const char *dir, td_audio_pcm_info *out, size_t cap,
                        size_t *count) {
  if (dir == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_ERR_NOTFOUND;
  }

  td_audio_pcm_info *found = NULL;
  size_t n = 0;
  size_t found_cap = 0;
  struct dirent *entry;
  while ((entry = readdir(d)) != NULL) {
    unsigned card = 0;
    unsigned dev = 0;
    char kind = 0;
    if (sscanf(entry->d_name, "pcmC%uD%u%c", &card, &dev, &kind) != 3) {
      continue;
    }
    if (kind != 'p' && kind != 'c') {
      continue;
    }
    char path[TD_AUDIO_PCM_PATH_MAX];
    int len = snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name);
    if (len < 0 || (size_t)len >= sizeof(path)) {
      continue;
    }
    td_audio_pcm_info info;
    if (td_audio_probe_pcm(path, &info) != TD_OK) {
      continue;
    }
    if (n == found_cap) {
      size_t next_cap = found_cap == 0 ? 8 : found_cap * 2;
      td_audio_pcm_info *next = realloc(found, next_cap * sizeof(*next));
      if (next == NULL) {
        free(found);
        closedir(d);
        return TD_ERR_NOMEM;
      }
      found = next;
      found_cap = next_cap;
    }
    found[n++] = info;
  }
  closedir(d);

  qsort(found, n, sizeof(*found), cmp_path);
  size_t written = 0;
  if (out != NULL) {
    for (size_t i = 0; i < n && written < cap; i++) {
      out[written++] = found[i];
    }
  }
  free(found);
  *count = written;
  return TD_OK;
}

/* --- silent playback path --- */

/* ALSA's hw_params ABI treats zeroed intervals as exact-zero constraints, so
 * start from an all-range "any" baseline and then pin the fields we set. */
static void hw_params_any(struct snd_pcm_hw_params *p) {
  memset(p, 0, sizeof(*p));
  for (size_t i = 0; i < sizeof(p->masks) / sizeof(p->masks[0]); i++) {
    for (size_t j = 0; j < sizeof(p->masks[i].bits) / sizeof(p->masks[i].bits[0]);
         j++) {
      p->masks[i].bits[j] = 0xffffffffu;
    }
  }
  for (size_t i = 0; i < sizeof(p->intervals) / sizeof(p->intervals[0]); i++) {
    p->intervals[i].min = 0;
    p->intervals[i].max = ~0u;
    p->intervals[i].integer = 0;
  }
}

static void hw_mask_only(struct snd_pcm_hw_params *p, int idx,
                         unsigned int val) {
  int i = idx - SNDRV_PCM_HW_PARAM_FIRST_MASK;
  memset(&p->masks[i], 0, sizeof(p->masks[i]));
  p->masks[i].bits[val / 32] |= 1u << (val % 32);
}

static void hw_interval_exact(struct snd_pcm_hw_params *p, int idx,
                              unsigned int val) {
  int i = idx - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL;
  p->intervals[i].min = val;
  p->intervals[i].max = val;
  p->intervals[i].integer = 1;
}

/* Shared PCM playback: open the node non-blocking, set S16_LE/`channels`/
 * `rate` hw params, prepare, write `total` bytes from `data`, then drain. */
static int play_buffer(const char *path, uint32_t rate, uint32_t channels,
                       const void *data, size_t total, size_t frame_bytes,
                       uint32_t *frames_written) {
  if (frames_written != NULL) {
    *frames_written = 0;
  }
  if (path == NULL || path[0] == '\0' || rate == 0 || channels == 0 ||
      data == NULL || total == 0 || frame_bytes == 0) {
    return TD_ERR_INVALID;
  }
  uint32_t frames = (uint32_t)(total / frame_bytes);

  int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return TD_ERR_NOTFOUND;
  }

  struct snd_pcm_hw_params params;
  hw_params_any(&params);
  hw_mask_only(&params, SNDRV_PCM_HW_PARAM_ACCESS,
               SNDRV_PCM_ACCESS_RW_INTERLEAVED);
  hw_mask_only(&params, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
  hw_mask_only(&params, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
  hw_interval_exact(&params, SNDRV_PCM_HW_PARAM_CHANNELS, channels);
  hw_interval_exact(&params, SNDRV_PCM_HW_PARAM_RATE, rate);
  uint32_t period = frames < 2 ? frames : frames / 2;
  hw_interval_exact(&params, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
  hw_interval_exact(&params, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, frames);

  if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &params) < 0 ||
      ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
    close(fd);
    return TD_ERR_IO;
  }

  const unsigned char *bytes = data;
  int rc = TD_OK;
  size_t off = 0;
  while (off < total) {
    ssize_t n = write(fd, bytes + off, total - off);
    if (n > 0) {
      off += (size_t)n;
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      struct pollfd pfd;
      pfd.fd = fd;
      pfd.events = POLLOUT;
      pfd.revents = 0;
      if (poll(&pfd, 1, 2000) <= 0) {
        rc = TD_ERR_IO;
        break;
      }
      continue;
    }
    rc = TD_ERR_IO;
    break;
  }

  if (rc == TD_OK) {
    /* Ask for a drain; a non-blocking EAGAIN just means the data is still
     * queued, which is fine. */
    (void)ioctl(fd, SNDRV_PCM_IOCTL_DRAIN);
  }
  if (frames_written != NULL) {
    *frames_written = (uint32_t)(off / frame_bytes);
  }
  close(fd);
  return rc;
}

int td_audio_play_silence(const char *path, uint32_t rate, uint32_t channels,
                          uint32_t frames, uint32_t *frames_written) {
  if (path == NULL || path[0] == '\0' || rate == 0 || channels == 0 ||
      frames == 0) {
    if (frames_written != NULL) {
      *frames_written = 0;
    }
    return TD_ERR_INVALID;
  }
  size_t frame_bytes = (size_t)channels * 2; /* S16_LE */
  size_t total = (size_t)frames * frame_bytes;
  unsigned char *silence = calloc(1, total);
  if (silence == NULL) {
    return TD_ERR_NOMEM;
  }
  int rc = play_buffer(path, rate, channels, silence, total, frame_bytes,
                       frames_written);
  free(silence);
  return rc;
}

int td_audio_play_samples(const char *path, uint32_t rate, uint32_t channels,
                          const void *data, uint32_t frames,
                          uint32_t *frames_written) {
  if (data == NULL) {
    if (frames_written != NULL) {
      *frames_written = 0;
    }
    return TD_ERR_INVALID;
  }
  size_t frame_bytes = (size_t)channels * 2; /* S16_LE */
  return play_buffer(path, rate, channels, data, (size_t)frames * frame_bytes,
                     frame_bytes, frames_written);
}

/* --- real ALSA control (card + simple mixer) read --- */

/* Copy a fixed-width kernel string field into a NUL-terminated destination. */
static void copy_field(char *dst, size_t dcap, const unsigned char *src,
                       size_t scap) {
  if (dcap == 0) {
    return;
  }
  size_t n = 0;
  while (n < scap && n + 1 < dcap && src[n] != '\0') {
    dst[n] = (char)src[n];
    n++;
  }
  dst[n] = '\0';
}

int td_audio_probe_ctl(const char *path, td_audio_ctl_info *out) {
  if (path == NULL || out == NULL || path[0] == '\0') {
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return TD_ERR_NOTFOUND;
  }
  struct snd_ctl_card_info ci;
  memset(&ci, 0, sizeof(ci));
  if (ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci) < 0) {
    close(fd);
    return TD_ERR_IO;
  }
  close(fd);

  memset(out, 0, sizeof(*out));
  snprintf(out->path, sizeof(out->path), "%s", path);
  copy_field(out->id, sizeof(out->id), ci.id, sizeof(ci.id));
  copy_field(out->driver, sizeof(out->driver), ci.driver, sizeof(ci.driver));
  copy_field(out->name, sizeof(out->name), ci.name, sizeof(ci.name));
  copy_field(out->mixer, sizeof(out->mixer), ci.mixername,
             sizeof(ci.mixername));
  out->card = (int)ci.card;
  return TD_OK;
}

static int cmp_ctl_card(const void *a, const void *b) {
  const td_audio_ctl_info *ca = a;
  const td_audio_ctl_info *cb = b;
  if (ca->card != cb->card) {
    return ca->card < cb->card ? -1 : 1;
  }
  return strcmp(ca->path, cb->path);
}

int td_audio_ctl_scan(const char *dir, td_audio_ctl_info *out, size_t cap,
                      size_t *count) {
  if (dir == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_ERR_NOTFOUND;
  }

  td_audio_ctl_info *found = NULL;
  size_t n = 0;
  size_t found_cap = 0;
  struct dirent *entry;
  while ((entry = readdir(d)) != NULL) {
    unsigned card = 0;
    if (sscanf(entry->d_name, "controlC%u", &card) != 1) {
      continue;
    }
    char path[TD_AUDIO_CTL_PATH_MAX];
    int len = snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name);
    if (len < 0 || (size_t)len >= sizeof(path)) {
      continue;
    }
    td_audio_ctl_info info;
    if (td_audio_probe_ctl(path, &info) != TD_OK) {
      continue;
    }
    if (n == found_cap) {
      size_t next_cap = found_cap == 0 ? 4 : found_cap * 2;
      td_audio_ctl_info *next = realloc(found, next_cap * sizeof(*next));
      if (next == NULL) {
        free(found);
        closedir(d);
        return TD_ERR_NOMEM;
      }
      found = next;
      found_cap = next_cap;
    }
    found[n++] = info;
  }
  closedir(d);

  qsort(found, n, sizeof(*found), cmp_ctl_card);
  size_t written = 0;
  if (out != NULL) {
    for (size_t i = 0; i < n && written < cap; i++) {
      out[written++] = found[i];
    }
  }
  free(found);
  *count = written;
  return TD_OK;
}

int td_audio_ctl_read(const char *ctl_path, const char *name,
                      td_audio_ctl_value *out) {
  if (ctl_path == NULL || name == NULL || name[0] == '\0' || out == NULL ||
      strlen(name) >= TD_AUDIO_CTL_NAME_MAX) {
    return TD_ERR_INVALID;
  }
  int fd = open(ctl_path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return TD_ERR_NOTFOUND;
  }

  /* numid == 0 makes the kernel resolve the element by name (index 0). */
  struct snd_ctl_elem_info info;
  memset(&info, 0, sizeof(info));
  info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
  snprintf((char *)info.id.name, sizeof(info.id.name), "%s", name);
  if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) {
    close(fd);
    return TD_ERR_NOTFOUND;
  }

  struct snd_ctl_elem_value val;
  memset(&val, 0, sizeof(val));
  val.id = info.id; /* resolved : iface/name/device/index/numid */
  if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &val) < 0) {
    close(fd);
    return TD_ERR_IO;
  }
  close(fd);

  memset(out, 0, sizeof(*out));
  copy_field(out->name, sizeof(out->name), info.id.name, sizeof(info.id.name));
  if (out->name[0] == '\0') {
    snprintf(out->name, sizeof(out->name), "%s", name);
  }
  out->channels = (int)info.count;
  if (info.type == SNDRV_CTL_ELEM_TYPE_BOOLEAN) {
    out->type = TD_AUDIO_CTL_BOOLEAN;
    out->min = 0;
    out->max = 1;
    out->value = val.value.integer.value[0] != 0 ? 1 : 0;
  } else if (info.type == SNDRV_CTL_ELEM_TYPE_INTEGER) {
    out->type = TD_AUDIO_CTL_INTEGER;
    out->min = (int32_t)info.value.integer.min;
    out->max = (int32_t)info.value.integer.max;
    out->value = (int32_t)val.value.integer.value[0];
  } else {
    out->type = TD_AUDIO_CTL_OTHER;
  }
  return TD_OK;
}

int td_audio_mixer_apply_ctl(td_audio_mixer *m, const td_audio_ctl_value *v) {
  if (m == NULL || v == NULL || v->name[0] == '\0') {
    return TD_ERR_INVALID;
  }
  if (v->type == TD_AUDIO_CTL_BOOLEAN) {
    return td_audio_mixer_add_control(m, v->name, 0, 1, v->value != 0 ? 1 : 0,
                                      v->value != 0 ? 1 : 0);
  }
  if (v->type != TD_AUDIO_CTL_INTEGER || v->min >= v->max ||
      v->value < v->min || v->value > v->max) {
    return TD_ERR_INVALID;
  }
  return td_audio_mixer_add_control(m, v->name, v->min, v->max, v->value, 0);
}

int td_audio_ctl_write(const char *ctl_path, const char *name, int32_t value) {
  if (ctl_path == NULL || name == NULL || name[0] == '\0' ||
      strlen(name) >= TD_AUDIO_CTL_NAME_MAX) {
    return TD_ERR_INVALID;
  }
  int fd = open(ctl_path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return TD_ERR_NOTFOUND;
  }

  struct snd_ctl_elem_info info;
  memset(&info, 0, sizeof(info));
  info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
  snprintf((char *)info.id.name, sizeof(info.id.name), "%s", name);
  if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) {
    close(fd);
    return TD_ERR_NOTFOUND;
  }
  if (info.type != SNDRV_CTL_ELEM_TYPE_INTEGER ||
      (info.access & SNDRV_CTL_ELEM_ACCESS_WRITE) == 0 ||
      info.value.integer.min >= info.value.integer.max) {
    close(fd);
    return TD_ERR_INVALID;
  }

  long lo = info.value.integer.min;
  long hi = info.value.integer.max;
  long v = value;
  if (v < lo) {
    v = lo;
  }
  if (v > hi) {
    v = hi;
  }

  /* Set every channel to the same level (a volume slider is scalar), so no
   * channel is left at zero. */
  struct snd_ctl_elem_value val;
  memset(&val, 0, sizeof(val));
  val.id = info.id;
  unsigned int count = info.count < 128 ? info.count : 128;
  for (unsigned int i = 0; i < count; i++) {
    val.value.integer.value[i] = v;
  }
  if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0) {
    close(fd);
    return TD_ERR_IO;
  }
  close(fd);
  return TD_OK;
}

int td_audio_mixer_load_card(td_audio_mixer *m, const char *ctl_path) {
  if (m == NULL || ctl_path == NULL || ctl_path[0] == '\0') {
    return TD_ERR_INVALID;
  }
  td_audio_ctl_info ci;
  int rc = td_audio_probe_ctl(ctl_path, &ci);
  if (rc != TD_OK) {
    return rc;
  }
  const char *dev = ci.name[0] != '\0' ? ci.name
                     : (ci.id[0] != '\0' ? ci.id : "default");
  rc = td_audio_mixer_add_device(m, dev, TD_AUDIO_PLAYBACK,
                                 TD_AUDIO_DEFAULT_CHANNELS,
                                 TD_AUDIO_DEFAULT_RATE);
  if (rc != TD_OK) {
    return rc;
  }

  /* Prefer the usual master level element; fall back down the list.  ALSA names
   * the element with a "Playback Volume" suffix, so try both spellings. */
  static const char *pref[] = {
      "Master Playback Volume", "Master", "PCM Playback Volume",
      "PCM",                    "Speaker", "Headphone"};
  for (size_t i = 0; i < sizeof(pref) / sizeof(pref[0]); i++) {
    td_audio_ctl_value v;
    if (td_audio_ctl_read(ctl_path, pref[i], &v) == TD_OK &&
        v.type == TD_AUDIO_CTL_INTEGER &&
        td_audio_mixer_apply_ctl(m, &v) == TD_OK) {
      break;
    }
  }

  (void)td_audio_mixer_set_route(m, dev);
  return TD_OK;
}

int td_audio_mixer_load_default(td_audio_mixer *m, const char *dir) {
  if (m == NULL || dir == NULL || dir[0] == '\0') {
    return TD_ERR_INVALID;
  }
  td_audio_ctl_info cards[16];
  size_t n = 0;
  int rc = td_audio_ctl_scan(dir, cards, 16, &n);
  if (rc != TD_OK) {
    return rc;
  }
  if (n == 0) {
    return TD_ERR_NOTFOUND;
  }
  static const char *level_names[] = {"Master Playback Volume", "Master",
                                      "PCM Playback Volume", "PCM"};
  for (size_t i = 0; i < n; i++) {
    for (size_t k = 0; k < sizeof(level_names) / sizeof(level_names[0]); k++) {
      td_audio_ctl_value v;
      if (td_audio_ctl_read(cards[i].path, level_names[k], &v) == TD_OK &&
          v.type == TD_AUDIO_CTL_INTEGER) {
        return td_audio_mixer_load_card(m, cards[i].path);
      }
    }
  }
  /* No card with a level control: load the first one anyway. */
  return td_audio_mixer_load_card(m, cards[0].path);
}

int td_audio_mixer_write_control(td_audio_mixer *m, const char *ctl_path,
                                 const char *control) {
  if (m == NULL || ctl_path == NULL || ctl_path[0] == '\0' || control == NULL ||
      control[0] == '\0') {
    return TD_ERR_INVALID;
  }
  uint32_t n = td_audio_mixer_control_count(m);
  for (uint32_t i = 0; i < n; i++) {
    const char *name = td_audio_mixer_control_name(m, i);
    if (name == NULL || strcmp(name, control) != 0) {
      continue;
    }
    int32_t value = td_audio_mixer_control_value(m, i);
    if (td_audio_mixer_control_mute(m, i) == 1) {
      /* Mute: write the element minimum (there is no switch toggle yet). */
      td_audio_ctl_value info;
      memset(&info, 0, sizeof(info));
      if (td_audio_ctl_read(ctl_path, control, &info) == TD_OK &&
          info.type == TD_AUDIO_CTL_INTEGER) {
        value = info.min;
      } else {
        value = 0;
      }
    }
    return td_audio_ctl_write(ctl_path, control, value);
  }
  return TD_ERR_NOTFOUND;
}
