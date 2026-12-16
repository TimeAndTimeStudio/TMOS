/* test-evdev.c — pure evdev decode, enumeration, and US keymap fixtures. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-evdev.h"

struct raw_event {
  long tv_sec;
  long tv_usec;
  uint16_t type;
  uint16_t code;
  int32_t value;
};

static void touch(const char *dir, const char *name) {
  char p[256];
  snprintf(p, sizeof(p), "%s/%s", dir, name);
  int fd = open(p, O_CREAT | O_WRONLY, 0644);
  if (fd >= 0) {
    close(fd);
  }
}

int main(void) {
  /* --- decode a buffer of raw events --- */
  {
    struct raw_event raw[3] = {
        {10, 500, TD_INPUT_SYN, 0, 0},
        {10, 600, TD_INPUT_KEY, 30, 1}, /* KEY_A press */
        {10, 700, TD_INPUT_REL, 0, 5},  /* REL_X +5 */
    };
    td_input_event out[8];
    int n = td_evdev_parse(raw, sizeof(raw), out, 8);
    CHECK_EQ_INT(n, 3);
    CHECK_EQ_INT(out[0].type, TD_INPUT_SYN);
    CHECK(out[0].time_us == 10u * 1000000u + 500u);
    CHECK_EQ_INT(out[1].type, TD_INPUT_KEY);
    CHECK_EQ_INT(out[1].code, 30);
    CHECK_EQ_INT(out[1].value, 1);
    CHECK_EQ_INT(out[2].type, TD_INPUT_REL);
    CHECK_EQ_INT(out[2].value, 5);

    /* cap smaller than the buffer truncates */
    td_input_event one[1];
    CHECK_EQ_INT(td_evdev_parse(raw, sizeof(raw), one, 1), 1);

    /* trailing partial record is ignored (length not a multiple) */
    CHECK_EQ_INT(td_evdev_parse(raw, sizeof(raw) - 3, out, 8), 2);

    /* invalid args */
    CHECK(td_evdev_parse(NULL, sizeof(raw), out, 8) < 0);
    CHECK(td_evdev_parse(raw, sizeof(raw), NULL, 8) < 0);
  }

  /* --- classify --- */
  CHECK_EQ_INT(td_evdev_classify(TD_INPUT_KEY), TD_INPUT_KEY);
  CHECK_EQ_INT(td_evdev_classify(TD_INPUT_REL), TD_INPUT_REL);
  CHECK_EQ_INT(td_evdev_classify(99), TD_INPUT_UNKNOWN);

  /* --- scan only eventN nodes, sorted --- */
  {
    char dir[] = "/tmp/td-evdev-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    touch(dir, "event0");
    touch(dir, "event2");
    touch(dir, "event10");
    touch(dir, "mouse0");
    touch(dir, "eventX");
    char paths[8][TD_EVDEV_PATH_MAX];
    size_t n = td_evdev_scan(dir, paths, 8);
    CHECK_EQ_INT(n, 3);
    CHECK(strstr(paths[0], "event0") != NULL);
    CHECK(strstr(paths[1], "event10") != NULL);
    CHECK(strstr(paths[2], "event2") != NULL);

    /* cap limits results */
    char small[1][TD_EVDEV_PATH_MAX];
    CHECK_EQ_INT(td_evdev_scan(dir, small, 1), 1);

    /* best-effort cleanup (separate buffer: dir has no room for a suffix) */
    char victim[sizeof(dir) + 16];
    snprintf(victim, sizeof(victim), "%s/event0", dir);
    unlink(victim);
    snprintf(victim, sizeof(victim), "%s/event2", dir);
    unlink(victim);
    snprintf(victim, sizeof(victim), "%s/event10", dir);
    unlink(victim);
    snprintf(victim, sizeof(victim), "%s/mouse0", dir);
    unlink(victim);
    snprintf(victim, sizeof(victim), "%s/eventX", dir);
    unlink(victim);
    rmdir(dir);
  }

  /* --- US keymap --- */
  CHECK_EQ_INT(td_keymap_us_char(30, 0), 'a');
  CHECK_EQ_INT(td_keymap_us_char(30, 1), 'A');
  CHECK_EQ_INT(td_keymap_us_char(2, 0), '1');
  CHECK_EQ_INT(td_keymap_us_char(2, 1), '!');
  CHECK_EQ_INT(td_keymap_us_char(57, 0), ' ');
  CHECK_EQ_INT(td_keymap_us_char(28, 0), '\n');
  CHECK_EQ_INT(td_keymap_us_char(200, 0), 0);
  CHECK(strcmp(td_keymap_us_name(57), "space") == 0);
  CHECK(strcmp(td_keymap_us_name(30), "a") == 0);
  CHECK(td_keymap_us_name(200) == NULL);

  /* --- absolute axis scaling (virtio-tablet -> screen pixel) --- */
  CHECK_EQ_INT(td_evdev_axis_to_screen(0, 1280), 0);
  CHECK_EQ_INT(td_evdev_axis_to_screen(32767, 1280), 1279);
  CHECK_EQ_INT(td_evdev_axis_to_screen(16384, 1280), 639);
  CHECK_EQ_INT(td_evdev_axis_to_screen(32767, 800), 799);
  CHECK_EQ_INT(td_evdev_axis_to_screen(-5, 800), 0);
  CHECK_EQ_INT(td_evdev_axis_to_screen(40000, 800), 799);
  CHECK_EQ_INT(td_evdev_axis_to_screen(100, 0), 0);
  CHECK_EQ_INT(td_evdev_axis_to_screen(100, -3), 0);

  /* --- modifier mask + button classification (seat routing) --- */
  CHECK_EQ_INT(td_evdev_modifier_bit(42), 1);
  CHECK_EQ_INT(td_evdev_modifier_bit(54), 1);
  CHECK_EQ_INT(td_evdev_modifier_bit(29), 4);
  CHECK_EQ_INT(td_evdev_modifier_bit(97), 4);
  CHECK_EQ_INT(td_evdev_modifier_bit(56), 8);
  CHECK_EQ_INT(td_evdev_modifier_bit(125), 64);
  CHECK_EQ_INT(td_evdev_modifier_bit(30), 0);
  CHECK(td_evdev_is_button(0x110)); /* BTN_LEFT */
  CHECK(td_evdev_is_button(0x111)); /* BTN_RIGHT */
  CHECK(!td_evdev_is_button(30));
  CHECK(!td_evdev_is_button(0x100)); /* BTN_0 is not a pointer button */

  if (g_failures != 0) {
    fprintf(stderr, "test-evdev: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-evdev: ok\n");
  return 0;
}