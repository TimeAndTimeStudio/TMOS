/* td-audio-probe.c — ALSA bring-up evidence for QEMU (M7).
 *
 * `--dump` reports what the guest actually exposes: the PCM node scan under
 * /dev/snd, the mixer loaded from the first usable control card (or the model
 * defaults when the guest has no sound device), a generated tone and the
 * volume model.  Nothing here opens a playback stream, so it is silent.
 */
#include <stdio.h>
#include <string.h>

#include "td-audio.h"
#include "td-core.h"

static int dump(void) {
  td_audio_pcm_info pcm[8];
  size_t count = 0;
  int scan = td_audio_probe_scan("/dev/snd", pcm, 8, &count);
  printf("audio: pcm-scan rc=%d count=%zu\n", scan, count);
  for (size_t i = 0; i < count; i++) {
    printf("audio: pcm[%zu] %s id=%s name=%s stream=%d\n", i, pcm[i].path,
           pcm[i].id, pcm[i].name, pcm[i].stream);
  }

  td_audio_mixer *m = td_audio_mixer_create();
  if (m == NULL) {
    fprintf(stderr, "td-audio-probe: cannot create mixer\n");
    return 1;
  }
  int load = td_audio_mixer_load_default(m, "/dev/snd");
  const char *route = td_audio_mixer_route(m);
  printf("audio: mixer-load rc=%d devices=%u route=%s controls=%u\n", load,
         td_audio_mixer_device_count(m), route != NULL ? route : "-",
         td_audio_mixer_control_count(m));
  for (uint32_t i = 0; i < td_audio_mixer_control_count(m); i++) {
    const char *name = td_audio_mixer_control_name(m, i);
    printf("audio: control %s value=%d pct=%d mute=%d\n",
           name != NULL ? name : "-", td_audio_mixer_control_value(m, i),
           name != NULL ? td_audio_mixer_volume_pct(m, name) : -1,
           td_audio_mixer_control_mute(m, i));
  }

  /* Volume/mute model on a known control (real card or the synth default). */
  const char *ctl = td_audio_mixer_control_count(m) > 0
                        ? td_audio_mixer_control_name(m, 0)
                        : "Master";
  if (ctl == NULL) {
    ctl = "Master";
  }
  (void)td_audio_mixer_set_volume_pct(m, ctl, 42);
  printf("audio: set-volume %s -> %d%%\n", ctl, td_audio_mixer_volume_pct(m, ctl));
  (void)td_audio_mixer_set_mute(m, ctl, 1);
  printf("audio: mute %s -> %d\n", ctl, td_audio_mixer_mute(m, ctl));
  (void)td_audio_mixer_set_mute(m, ctl, 0);

  /* Generated 440 Hz tone: the samples must be non-silent. */
  int16_t tone[480 * 2];
  memset(tone, 0, sizeof(tone));
  int t = td_audio_tone_fill(tone, 480, 2, 48000, 440.0, 16000);
  long long energy = 0;
  for (size_t i = 0; i < sizeof(tone) / sizeof(tone[0]); i++) {
    energy += tone[i] < 0 ? -tone[i] : tone[i];
  }
  printf("audio: tone rc=%d frames=480 energy=%lld\n", t, energy);

  td_audio_mixer_destroy(m);
  return (scan == TD_OK || scan == TD_ERR_NOTFOUND) && t == TD_OK && energy > 0
             ? 0
             : 1;
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "--version") == 0) {
    printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--dump") == 0) {
    return dump();
  }
  printf("usage: %s --dump|--version\n", argv[0]);
  return 2;
}