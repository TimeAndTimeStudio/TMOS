/* test-alsa-probe.c — real ALSA PCM probe (phase M7, hardware-optional). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-audio.h"
#include "td-error.h"

int main(void) {
  td_audio_pcm_info info;

  /* Fixture: argument validation + non-PCM / missing nodes. */
  CHECK_EQ_INT(td_audio_probe_pcm(NULL, &info), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_probe_pcm("/dev/snd/pcmNopeD99p", &info),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_probe_pcm("/dev/null", &info), TD_ERR_IO);
  CHECK_EQ_INT(td_audio_probe_pcm("/dev/snd/pcmC0D0p", NULL), TD_ERR_INVALID);

  size_t count = 999;
  CHECK_EQ_INT(td_audio_probe_scan(NULL, &info, 1, &count), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_probe_scan("/dev/snd", &info, 1, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_probe_scan("/nonexistent-td-snd", &info, 1, &count),
               TD_ERR_NOTFOUND);

  /* Fixture: silent playback argument validation. */
  uint32_t done = 999;
  CHECK_EQ_INT(td_audio_play_silence(NULL, 48000, 2, 1000, &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_silence("", 48000, 2, 1000, &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_silence("/dev/snd/pcmNopeD99p", 48000, 2, 1000,
                                     &done),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_play_silence("/dev/snd/pcmC0D0p", 0, 2, 1000, &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_silence("/dev/snd/pcmC0D0p", 48000, 0, 1000,
                                     &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_silence("/dev/snd/pcmC0D0p", 48000, 2, 0, &done),
               TD_ERR_INVALID);

  /* Fixture: pure tone generator argument validation. */
  int16_t tone[64];
  CHECK_EQ_INT(td_audio_tone_fill(NULL, 8, 2, 48000, 440.0, 1000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 0, 2, 48000, 440.0, 1000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 0, 48000, 440.0, 1000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 2, 0, 440.0, 1000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 2, 48000, 0.0, 1000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 2, 48000, 440.0, 0),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 2, 48000, 440.0, 40000),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_tone_fill(tone, 8, 2, 48000, 440.0, 1000), TD_OK);

  /* Fixture: the tone is a sine — starts at 0, peaks near a quarter period,
   * and is identical across channels. */
  enum { N = 48 };
  int16_t wave[N * 2];
  CHECK_EQ_INT(td_audio_tone_fill(wave, N, 2, 48000, 4000.0, 30000), TD_OK);
  CHECK_EQ_INT(wave[0], 0);
  CHECK_EQ_INT(wave[1], 0);
  for (int f = 0; f < N; f++) {
    CHECK_EQ_INT(wave[f * 2], wave[f * 2 + 1]);
  }
  int16_t peak = 0;
  for (int f = 0; f < N; f++) {
    int16_t v = wave[f * 2];
    if (v < 0) {
      v = (int16_t)-v;
    }
    if (v > peak) {
      peak = v;
    }
  }
  CHECK(peak >= 25000 && peak <= 30000);
  printf("test-alsa-probe: tone peak=%d (amplitude 30000)\n", peak);

  /* Fixture: sample playback argument validation. */
  CHECK_EQ_INT(td_audio_play_samples(NULL, 48000, 2, wave, N, &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_samples("/dev/snd/pcmNopeD99p", 48000, 2, wave, N,
                                     &done),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_play_samples("/dev/snd/pcmC0D0p", 48000, 2, NULL, N,
                                     &done),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_play_samples("/dev/snd/pcmC0D0p", 0, 2, wave, N, &done),
               TD_ERR_INVALID);

  /* Hardware (optional): probe the real /dev/snd when the host exposes one.
   * Opening + SNDRV_PCM_IOCTL_INFO is silent; no stream is started. */
  td_audio_pcm_info list[16];
  size_t n = 0;
  int rc = td_audio_probe_scan("/dev/snd", list, 16, &n);
  if (rc == TD_OK) {
    printf("test-alsa-probe: /dev/snd pcm entries=%zu\n", n);
    for (size_t i = 0; i < n; i++) {
      const char *stream =
          list[i].stream == TD_AUDIO_CAPTURE ? "capture" : "playback";
      printf("test-alsa-probe: pcm %s id=%s name=%s stream=%s subdev=%u/%u\n",
             list[i].path, list[i].id, list[i].name, stream,
             list[i].subdevices_avail, list[i].subdevices_count);
      CHECK(strncmp(list[i].path, "/dev/snd/pcmC", 13) == 0);
      CHECK(list[i].id[0] != '\0');
      CHECK(list[i].stream == TD_AUDIO_PLAYBACK ||
            list[i].stream == TD_AUDIO_CAPTURE);
    }

    /* A one-slot scan yields at most one entry (the first by path). */
    if (n > 1) {
      td_audio_pcm_info one;
      size_t c1 = 0;
      CHECK_EQ_INT(td_audio_probe_scan("/dev/snd", &one, 1, &c1), TD_OK);
      CHECK_EQ_INT((int)c1, 1);
      CHECK(strcmp(one.path, list[0].path) == 0);
    }

    /* Opt-in hardware write path (silence only): TD_TEST_AUDIO_HW=1.  The
     * normal gates do not set this, so they stay deterministic. */
    const char *hw = getenv("TD_TEST_AUDIO_HW");
    if (hw != NULL && strcmp(hw, "1") == 0) {
      for (size_t i = 0; i < n; i++) {
        if (list[i].stream != TD_AUDIO_PLAYBACK) {
          continue;
        }
        uint32_t wrote = 0;
        int prc = td_audio_play_silence(list[i].path, 48000, 2, 4800, &wrote);
        printf("test-alsa-probe: HW silence %s rc=%d frames=%u\n",
               list[i].path, prc, wrote);
        if (prc != TD_OK) {
          continue; /* find a working playback node */
        }
        /* Audible test tone: 440 Hz, ~0.1 s at 48 kHz, then samples write. */
        enum { TF = 4800 };
        int16_t *note = malloc((size_t)TF * 2 * sizeof(int16_t));
        if (note == NULL) {
          break;
        }
        if (td_audio_tone_fill(note, TF, 2, 48000, 440.0, 8000) == TD_OK) {
          uint32_t tone_wrote = 0;
          int trc = td_audio_play_samples(list[i].path, 48000, 2, note, TF,
                                          &tone_wrote);
          printf("test-alsa-probe: HW tone %s rc=%d frames=%u\n",
                 list[i].path, trc, tone_wrote);
        }
        free(note);
        break; /* one working playback node is enough evidence */
      }
    }
  } else {
    printf("test-alsa-probe: SKIP hardware (/dev/snd scan rc=%d)\n", rc);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-alsa-probe: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-alsa-probe: ok\n");
  return 0;
}
