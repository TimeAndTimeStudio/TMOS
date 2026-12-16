/* td-audio.h — public header for libtd-audio (phase M0 stub). */
#ifndef TD_AUDIO_H
#define TD_AUDIO_H

#include "td-module.h"
#include "td-config.h"

#define TD_AUDIO_ABI_VERSION 1u

TD_MODULE_DECLARE(td_audio_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_audio_selftest(void);

/* --- PCM/mixer model (plan M7: ALSA userspace on /dev/snd) --- */

#define TD_AUDIO_VOLUME_MAX 100
#define TD_AUDIO_DEFAULT_CHANNELS 2
#define TD_AUDIO_DEFAULT_RATE 48000

typedef enum {
  TD_AUDIO_PLAYBACK = 0,
  TD_AUDIO_CAPTURE,
} td_audio_dir;

typedef struct td_audio_mixer td_audio_mixer;

td_audio_mixer *td_audio_mixer_create(void);
void td_audio_mixer_destroy(td_audio_mixer *m);

/* Device registry.  `name` is required; a duplicate name replaces in place.
 * `dir` is TD_AUDIO_PLAYBACK/CAPTURE and channels/rate must be > 0.  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_audio_mixer_add_device(td_audio_mixer *m, const char *name, int dir,
                              uint32_t channels, uint32_t rate);
uint32_t td_audio_mixer_device_count(const td_audio_mixer *m);
const char *td_audio_mixer_device_name(const td_audio_mixer *m, uint32_t i);
int td_audio_mixer_device_dir(const td_audio_mixer *m, uint32_t i); /* -1 bad */
uint32_t td_audio_mixer_device_channels(const td_audio_mixer *m, uint32_t i);
uint32_t td_audio_mixer_device_rate(const td_audio_mixer *m, uint32_t i);

/* The active playback route: `name` must name an existing playback device.
 * td_audio_mixer_route returns NULL when none is set.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND. */
int td_audio_mixer_set_route(td_audio_mixer *m, const char *name);
const char *td_audio_mixer_route(const td_audio_mixer *m);

/* Control registry (e.g. "Master", "PCM").  `name` is required; a duplicate
 * replaces in place.  Requires min < max and min <= value <= max.  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_audio_mixer_add_control(td_audio_mixer *m, const char *name, int32_t min,
                               int32_t max, int32_t value, int mute);
uint32_t td_audio_mixer_control_count(const td_audio_mixer *m);
const char *td_audio_mixer_control_name(const td_audio_mixer *m, uint32_t i);
int32_t td_audio_mixer_control_value(const td_audio_mixer *m, uint32_t i);
int td_audio_mixer_control_mute(const td_audio_mixer *m, uint32_t i); /* -1 bad */

/* Percent <-> raw value against [min, max] (percent clamped to 0..100).  The
 * pct conversion rounds to nearest; an invalid range yields -1. */
int32_t td_audio_volume_to_raw(int32_t min, int32_t max, int pct);
int td_audio_volume_to_pct(int32_t min, int32_t max, int32_t raw);

/* Named-control helpers.  A missing control is TD_ERR_NOTFOUND; the mute
 * getter returns 1/0 or -1. */
int td_audio_mixer_set_volume_pct(td_audio_mixer *m, const char *control,
                                  int pct);
int td_audio_mixer_volume_pct(const td_audio_mixer *m, const char *control);
int td_audio_mixer_step_volume(td_audio_mixer *m, const char *control,
                               int delta);
int td_audio_mixer_set_mute(td_audio_mixer *m, const char *control, int mute);
int td_audio_mixer_mute(const td_audio_mixer *m, const char *control);
int td_audio_mixer_toggle_mute(td_audio_mixer *m, const char *control);

/* Media-key bridge (plan M7: feed M5 media keys into audio + OSD).  Apply a
 * media action (from td_media_from_key) to `control`: volume up/down steps by
 * `step` percent (positive), mute toggles.  Brightness actions are not handled
 * by audio (the caller updates the brightness OSD).  Writes the affected
 * td_media_target to *target (may be NULL) and the new volume level in percent
 * to *level (may be NULL, -1 when audio did not change).  `step` <= 0 is
 * treated as 1.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (missing control). */
int td_audio_mixer_apply_media(td_audio_mixer *m, const char *control,
                               td_media action, int step, int *target,
                               int *level);

/* Decode an evdev media key and apply it to `control`, then (when `ctl_path`
 * is non-NULL) write the new value to the real control card through
 * td_audio_mixer_write_control.  Fills *target (td_media_target), *level
 * (0..100, -1 when audio did not change) and *muted (0/1); any out pointer may
 * be NULL.  `step` <= 0 is treated as 1.  TD_OK / TD_ERR_INVALID (bad keycode
 * or args) / TD_ERR_NOTFOUND (missing control) / the write error. */
int td_audio_handle_media_key(td_audio_mixer *m, const char *control,
                              const char *ctl_path, uint16_t keycode,
                              int step, int *target, int *level, int *muted);

/* --- real ALSA device probe (plan M7: ALSA userspace on /dev/snd) --- *
 *
 * The probe opens a PCM node, reads SNDRV_PCM_IOCTL_INFO and closes it; it
 * never starts a stream, so it produces no sound.  Tests treat it as
 * hardware-only evidence (skipped when /dev/snd is absent). */

#define TD_AUDIO_PCM_PATH_MAX 128
#define TD_AUDIO_PCM_ID_MAX 64
#define TD_AUDIO_PCM_NAME_MAX 80

typedef struct {
  char path[TD_AUDIO_PCM_PATH_MAX];
  char id[TD_AUDIO_PCM_ID_MAX];
  char name[TD_AUDIO_PCM_NAME_MAX];
  int stream; /* TD_AUDIO_PLAYBACK / TD_AUDIO_CAPTURE */
  int device;
  int subdevice;
  uint32_t subdevices_count;
  uint32_t subdevices_avail;
} td_audio_pcm_info;

/* Probe one PCM node (e.g. "/dev/snd/pcmC0D0p").  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND (cannot open) / TD_ERR_IO (not a PCM node). */
int td_audio_probe_pcm(const char *path, td_audio_pcm_info *out);

/* Enumerate pcmC<card>D<dev><p|c> nodes under `dir`, probe each, sort by path
 * and write up to `cap` entries to `out`, setting *count to the number written.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot open the directory) /
 * TD_ERR_NOMEM. */
int td_audio_probe_scan(const char *dir, td_audio_pcm_info *out, size_t cap,
                        size_t *count);

/* Play `frames` frames of silence (S16_LE, interleaved, `channels`) on a
 * playback PCM node via SNDRV_PCM_IOCTL_HW_PARAMS/PREPARE + raw write + DRAIN.
 * It writes digital zeros, so the path is exercised without audible output.
 * The node is opened O_NONBLOCK, so a busy device fails fast instead of being
 * stolen.  `frames_written` (may be NULL) receives the frames queued.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot open) / TD_ERR_IO. */
int td_audio_play_silence(const char *path, uint32_t rate, uint32_t channels,
                          uint32_t frames, uint32_t *frames_written);

/* Fill `buf` with `frames` interleaved S16_LE sine frames (`channels`), so it
 * can be handed to td_audio_play_samples for audible playback.  `freq_hz` must
 * be > 0 and `amplitude` in 1..32767.  Pure (no I/O): TD_OK / TD_ERR_INVALID. */
int td_audio_tone_fill(int16_t *buf, uint32_t frames, uint32_t channels,
                       uint32_t rate, double freq_hz, int amplitude);

/* Play `frames` interleaved S16_LE frames from `data` on a playback PCM node.
 * Same non-blocking open/params/write/drain path as td_audio_play_silence but
 * with caller-provided samples.  `frames_written` (may be NULL) receives the
 * frames queued.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot open) /
 * TD_ERR_IO. */
int td_audio_play_samples(const char *path, uint32_t rate, uint32_t channels,
                          const void *data, uint32_t frames,
                          uint32_t *frames_written);

/* --- real ALSA control (card + simple mixer) read (plan M7: ALSA userspace) --- *
 *
 * Reads a control node's SNDRV_CTL_IOCTL_CARD_INFO and a named simple-mixer
 * element (range + current value).  Read-only: it never writes a mixer value,
 * so it is silent and safe to run anywhere.  Tests treat it as hardware-only
 * evidence (skipped when /dev/snd is absent). */

#define TD_AUDIO_CTL_PATH_MAX 128
#define TD_AUDIO_CTL_ID_MAX 32
#define TD_AUDIO_CTL_NAME_MAX 64

typedef struct {
  char path[TD_AUDIO_CTL_PATH_MAX];
  char id[TD_AUDIO_CTL_ID_MAX];     /* card id, e.g. "PCH" */
  char driver[TD_AUDIO_CTL_ID_MAX]; /* driver name */
  char name[TD_AUDIO_CTL_NAME_MAX]; /* card name, e.g. "HDA Intel PCH" */
  char mixer[TD_AUDIO_CTL_ID_MAX];  /* mixer name, e.g. "Realtek ALC897" */
  int card;
} td_audio_ctl_info;

/* Probe one control node (e.g. "/dev/snd/controlC1") via SNDRV_CTL_IOCTL_CARD_INFO.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot open) / TD_ERR_IO. */
int td_audio_probe_ctl(const char *path, td_audio_ctl_info *out);

/* Enumerate controlC<N> nodes under `dir`, probe each, sort by card number and
 * write up to `cap` entries to `out`, setting *count to the number written.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot open the directory) /
 * TD_ERR_NOMEM. */
int td_audio_ctl_scan(const char *dir, td_audio_ctl_info *out, size_t cap,
                      size_t *count);

typedef enum {
  TD_AUDIO_CTL_INTEGER = 0, /* a volume/level element (min/max/current) */
  TD_AUDIO_CTL_BOOLEAN,     /* an on/off switch (min=0, max=1) */
  TD_AUDIO_CTL_OTHER,       /* enum/bytes/iec958: not a simple level */
} td_audio_ctl_type;

typedef struct {
  char name[TD_AUDIO_CTL_NAME_MAX];
  int type;      /* td_audio_ctl_type */
  int32_t min;
  int32_t max;
  int32_t value; /* first channel value (switch state for BOOLEAN) */
  int channels;
} td_audio_ctl_value;

/* Find the simple-mixer element named `name` on the card at `ctl_path` and read
 * its type + range + first-channel value.  Read-only.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND (no such element) / TD_ERR_IO. */
int td_audio_ctl_read(const char *ctl_path, const char *name,
                      td_audio_ctl_value *out);

/* Write `value` to every channel of a named simple-mixer INTEGER element
 * (clamped to [min, max]).  Refuses BOOLEAN/OTHER elements and read-only
 * controls.  This changes real hardware, so callers use it for a deliberate
 * volume change; tests gate it behind TD_TEST_AUDIO_HW.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND / TD_ERR_IO. */
int td_audio_ctl_write(const char *ctl_path, const char *name, int32_t value);

/* Load a real read into the mixer model: an INTEGER element becomes a control
 * with its own min/max/current value, a BOOLEAN switch becomes a 0/1 control
 * whose mute flag is the switch state.  TD_OK / TD_ERR_INVALID (bad args or an
 * OTHER element). */
int td_audio_mixer_apply_ctl(td_audio_mixer *m, const td_audio_ctl_value *v);

/* Load a real control card into the mixer model: probe the card (its name
 * becomes a playback device with the default channels/rate), read the first
 * available level control from a built-in preference list ("Master Playback
 * Volume", "Master", "PCM Playback Volume", "PCM", "Speaker", "Headphone"),
 * apply it, and set the card's device as the active route.  Read-only on
 * hardware.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (cannot probe the card) /
 * TD_ERR_NOMEM. */
int td_audio_mixer_load_card(td_audio_mixer *m, const char *ctl_path);

/* Scan `dir` for control cards and load a sensible playback default into the
 * mixer model: the first card that exposes a usable level control
 * ("Master Playback Volume"/"Master"/"PCM Playback Volume"/"PCM"), else the
 * first card.  Read-only.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (no cards) /
 * TD_ERR_NOMEM. */
int td_audio_mixer_load_default(td_audio_mixer *m, const char *dir);

/* Write a model control's value to the real control card (read-only model
 * otherwise).  A muted control writes the element minimum (there is no switch
 * toggle yet).  This changes real hardware, so callers use it for a deliberate
 * change and tests gate it behind TD_TEST_AUDIO_HW.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND (no such control in the model, or the card/control is absent)
 * / TD_ERR_IO. */
int td_audio_mixer_write_control(td_audio_mixer *m, const char *ctl_path,
                                 const char *control);

#endif /* TD_AUDIO_H */
