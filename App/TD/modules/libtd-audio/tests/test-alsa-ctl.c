/* test-alsa-ctl.c — real ALSA control-card + simple-mixer read (M7,
 * hardware-optional). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-audio.h"
#include "td-error.h"

int main(void) {
  td_audio_ctl_info info;

  /* Fixture: argument validation + non-control / missing nodes. */
  CHECK_EQ_INT(td_audio_probe_ctl(NULL, &info), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_probe_ctl("", &info), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_probe_ctl("/dev/snd/controlNope", &info),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_probe_ctl("/dev/null", &info), TD_ERR_IO);
  CHECK_EQ_INT(td_audio_probe_ctl("/dev/snd/controlC0", NULL), TD_ERR_INVALID);

  size_t count = 999;
  CHECK_EQ_INT(td_audio_ctl_scan(NULL, &info, 1, &count), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_scan("/dev/snd", &info, 1, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_scan("/nonexistent-td-snd", &info, 1, &count),
               TD_ERR_NOTFOUND);

  td_audio_ctl_value v;
  CHECK_EQ_INT(td_audio_ctl_read(NULL, "Master", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_read("/dev/snd/controlC0", NULL, &v),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_read("/dev/snd/controlC0", "", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_read("/dev/snd/controlNope", "Master", &v),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_ctl_read("/dev/snd/controlC0", "Master", NULL),
               TD_ERR_INVALID);

  td_audio_mixer *m = td_audio_mixer_create();
  CHECK(m != NULL);
  CHECK_EQ_INT(td_audio_mixer_apply_ctl(NULL, &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_apply_ctl(m, NULL), TD_ERR_INVALID);
  td_audio_ctl_value other;
  memset(&other, 0, sizeof(other));
  other.type = TD_AUDIO_CTL_OTHER;
  strcpy(other.name, "X");
  CHECK_EQ_INT(td_audio_mixer_apply_ctl(m, &other), TD_ERR_INVALID);

  /* Fixture: load_card argument validation + non-card nodes. */
  CHECK_EQ_INT(td_audio_mixer_load_card(NULL, "/dev/snd/controlC0"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_card(m, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_card(m, ""), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_card(m, "/dev/snd/controlNope"),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_load_card(m, "/dev/null"), TD_ERR_IO);

  /* Fixture: control write argument validation. */
  CHECK_EQ_INT(td_audio_ctl_write(NULL, "Master", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_write("/dev/snd/controlC0", NULL, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_write("/dev/snd/controlC0", "", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_ctl_write("/dev/snd/controlNope", "Master", 1),
               TD_ERR_NOTFOUND);

  /* Fixture: load_default argument validation. */
  CHECK_EQ_INT(td_audio_mixer_load_default(NULL, "/dev/snd"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_default(m, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_default(m, ""), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_load_default(m, "/nonexistent-td-snd"),
               TD_ERR_NOTFOUND);

  /* Fixture: model -> hardware write (argument/model checks; the bad card path
   * makes it NOTFOUND, so nothing is written). */
  td_audio_mixer *wm = td_audio_mixer_create();
  CHECK(wm != NULL);
  CHECK_EQ_INT(td_audio_mixer_add_control(wm, "Master", 0, 87, 56, 0), TD_OK);
  CHECK_EQ_INT(td_audio_mixer_write_control(NULL, "/dev/snd/controlC0", "Master"),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, NULL, "Master"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, "", "Master"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, "/dev/snd/controlC0", NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, "/dev/snd/controlC0", ""),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, "/dev/snd/controlC0", "Nope"),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_audio_mixer_write_control(wm, "/dev/snd/controlNope",
                                            "Master"),
               TD_ERR_NOTFOUND);
  td_audio_mixer_destroy(wm);

  /* Hardware (optional): read the real control cards under /dev/snd.  Opening
   * a control node + ELEM_INFO/ELEM_READ never writes a mixer value. */
  td_audio_ctl_info cards[16];
  size_t n = 0;
  int rc = td_audio_ctl_scan("/dev/snd", cards, 16, &n);
  if (rc == TD_OK) {
    printf("test-alsa-ctl: /dev/snd control entries=%zu\n", n);
    const char *hw = getenv("TD_TEST_AUDIO_HW");
    int hw_write = hw != NULL && strcmp(hw, "1") == 0;
    for (size_t i = 0; i < n; i++) {
      printf("test-alsa-ctl: control %s card=%d id=%s driver=%s name=%s mixer=%s\n",
             cards[i].path, cards[i].card, cards[i].id, cards[i].driver,
             cards[i].name, cards[i].mixer);
      CHECK(strncmp(cards[i].path, "/dev/snd/controlC", 17) == 0);
      CHECK(cards[i].id[0] != '\0');
      CHECK(cards[i].card >= 0);

      static const char *names[] = {"Master",         "PCM",
                                    "Headphone",      "Speaker",
                                    "Capture",        "Master Playback Volume"};
      for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
        td_audio_ctl_value cv;
        int rrc = td_audio_ctl_read(cards[i].path, names[k], &cv);
        if (rrc != TD_OK) {
          continue;
        }
        printf("test-alsa-ctl: element %s/%s type=%d min=%d max=%d value=%d channels=%d\n",
               cards[i].path, cv.name, cv.type, cv.min, cv.max, cv.value,
               cv.channels);
        if (cv.type == TD_AUDIO_CTL_INTEGER) {
          CHECK(cv.min < cv.max);
          CHECK(cv.value >= cv.min && cv.value <= cv.max);
          /* Load the real range/value into the model and read percent back. */
          CHECK_EQ_INT(td_audio_mixer_apply_ctl(m, &cv), TD_OK);
          int pct = td_audio_mixer_volume_pct(m, cv.name);
          CHECK(pct >= 0 && pct <= TD_AUDIO_VOLUME_MAX);
        } else if (cv.type == TD_AUDIO_CTL_BOOLEAN) {
          CHECK(cv.value == 0 || cv.value == 1);
          CHECK_EQ_INT(td_audio_mixer_apply_ctl(m, &cv), TD_OK);
        }
      }

      /* A name that no card exposes must report NOTFOUND, not IO. */
      td_audio_ctl_value missing;
      CHECK_EQ_INT(td_audio_ctl_read(cards[i].path, "NoSuchTDControlXyz",
                                     &missing),
                   TD_ERR_NOTFOUND);

      /* Bridge the whole card into a model in one call and check the route. */
      td_audio_mixer *card = td_audio_mixer_create();
      CHECK(card != NULL);
      CHECK_EQ_INT(td_audio_mixer_load_card(card, cards[i].path), TD_OK);
      CHECK_EQ_INT((int)td_audio_mixer_device_count(card), 1);
      const char *route = td_audio_mixer_route(card);
      CHECK(route != NULL);
      CHECK(strcmp(route, td_audio_mixer_device_name(card, 0)) == 0);
      printf("test-alsa-ctl: load %s -> device=%s route=%s controls=%u\n",
             cards[i].path, td_audio_mixer_device_name(card, 0),
             route != NULL ? route : "(none)",
             td_audio_mixer_control_count(card));

      /* Opt-in: write the model's loaded value back through the new
       * model->hardware path (idempotent, no audible change) and read the card
       * to confirm it is unchanged. */
      if (hw_write && td_audio_mixer_control_count(card) > 0) {
        const char *cn = td_audio_mixer_control_name(card, 0);
        int32_t mv = td_audio_mixer_control_value(card, 0);
        int wrc = td_audio_mixer_write_control(card, cards[i].path, cn);
        printf("test-alsa-ctl: HW write-control %s/%s value=%d rc=%d\n",
               cards[i].path, cn != NULL ? cn : "(none)", (int)mv, wrc);
        CHECK_EQ_INT(wrc, TD_OK);
        td_audio_ctl_value again;
        CHECK_EQ_INT(td_audio_ctl_read(cards[i].path, cn, &again), TD_OK);
        CHECK_EQ_INT(again.value, mv);
      }
      td_audio_mixer_destroy(card);

      /* Opt-in hardware write: write the current single-channel value back
       * (idempotent, no audible change) and confirm it reads the same.  Gated
       * by TD_TEST_AUDIO_HW=1 so normal gates stay read-only. */
      if (hw_write) {
        td_audio_ctl_value cv;
        if (td_audio_ctl_read(cards[i].path, "Master Playback Volume", &cv) ==
                TD_OK &&
            cv.type == TD_AUDIO_CTL_INTEGER && cv.channels == 1) {
          int wrc = td_audio_ctl_write(cards[i].path, cv.name, cv.value);
          printf("test-alsa-ctl: HW write (same value) %s/%s value=%d rc=%d\n",
                 cards[i].path, cv.name, cv.value, wrc);
          CHECK_EQ_INT(wrc, TD_OK);
          td_audio_ctl_value again;
          CHECK_EQ_INT(td_audio_ctl_read(cards[i].path, cv.name, &again),
                       TD_OK);
          CHECK_EQ_INT(again.value, cv.value); /* unchanged */
        }
      }
    }

    /* The default selector should skip the HDMI card (no level control) and
     * land on the analog card. */
    td_audio_mixer *def = td_audio_mixer_create();
    CHECK(def != NULL);
    CHECK_EQ_INT(td_audio_mixer_load_default(def, "/dev/snd"), TD_OK);
    CHECK_EQ_INT((int)td_audio_mixer_device_count(def), 1);
    const char *droute = td_audio_mixer_route(def);
    CHECK(droute != NULL);
    printf("test-alsa-ctl: default card -> device=%s route=%s controls=%u\n",
           td_audio_mixer_device_name(def, 0),
           droute != NULL ? droute : "(none)",
           td_audio_mixer_control_count(def));
    td_audio_mixer_destroy(def);
  } else {
    printf("test-alsa-ctl: SKIP hardware (/dev/snd control scan rc=%d)\n", rc);
  }

  td_audio_mixer_destroy(m);

  if (g_failures != 0) {
    fprintf(stderr, "test-alsa-ctl: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-alsa-ctl: ok\n");
  return 0;
}
