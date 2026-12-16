/* td-input-probe.c — evdev bring-up probe (M1).
 *
 *   td-input-probe --list               list /dev/input/event* and open status
 *   td-input-probe --read <dev> [ms]    decode events for `ms` milliseconds
 *   td-input-probe --keymap [us|thai]   print the pure keymap (default us)
 *
 * Hardware diagnostic: with no readable input devices it still exits 0 and
 * reports what it found (never claims a key was delivered to a session).
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-evdev.h"

static int cmd_list(void) {
  char paths[TD_EVDEV_MAX_DEVICES][TD_EVDEV_PATH_MAX];
  size_t n = td_evdev_scan("/dev/input", paths, TD_EVDEV_MAX_DEVICES);
  printf("input devices: %zu\n", n);
  for (size_t i = 0; i < n; i++) {
    int fd = td_evdev_open(paths[i]);
    if (fd >= 0) {
      printf("  OK    %s\n", paths[i]);
      close(fd);
    } else {
      printf("  --    %s (open failed)\n", paths[i]);
    }
  }
  return 0;
}

static void decode_and_print(const td_input_event *ev) {
  const char *kind = "?";
  switch (td_evdev_classify(ev->type)) {
    case TD_INPUT_KEY:
      kind = "KEY";
      break;
    case TD_INPUT_REL:
      kind = "REL";
      break;
    case TD_INPUT_ABS:
      kind = "ABS";
      break;
    case TD_INPUT_SYN:
      kind = "SYN";
      break;
    case TD_INPUT_MSC:
      kind = "MSC";
      break;
    default:
      kind = "?";
      break;
  }
  printf("  %-3s code=%-4u value=%d\n", kind, ev->code, ev->value);
}

static int cmd_read(const char *dev, int ms) {
  int fd = td_evdev_open(dev);
  if (fd < 0) {
    printf("%s: cannot open\n", dev);
    return 0;
  }
  printf("reading %s for %d ms ...\n", dev, ms);
  int elapsed = 0;
  while (elapsed < ms) {
    struct pollfd p;
    p.fd = fd;
    p.events = POLLIN;
    p.revents = 0;
    int pr = poll(&p, 1, 50);
    if (pr < 0) {
      break;
    }
    elapsed += 50;
    if (pr == 0) {
      continue;
    }
    unsigned char buf[64 * 24];
    ssize_t r = read(fd, buf, sizeof(buf));
    if (r <= 0) {
      continue;
    }
    td_input_event evs[64];
    int n = td_evdev_parse(buf, (size_t)r, evs, 64);
    for (int i = 0; i < n; i++) {
      decode_and_print(&evs[i]);
    }
  }
  close(fd);
  return 0;
}

static int cmd_keymap(const char *name) {
  td_keymap_layout layout = TD_KEYMAP_US;
  if (name != NULL && td_keymap_layout_parse(name, &layout) != 0) {
    printf("unknown layout '%s' (use us|thai)\n", name);
    return 0;
  }
  printf("keymap: %s\n", td_keymap_layout_name(layout));
  for (uint16_t code = 1; code < 128; code++) {
    const char *nm = td_keymap_us_name(code);
    if (nm == NULL) {
      continue;
    }
    char lo[8], up[8];
    uint32_t cl = td_keymap_char(code, 0, layout);
    uint32_t cu = td_keymap_char(code, 1, layout);
    int nl = cl ? td_utf8_encode(cl, lo, sizeof(lo)) : 0;
    int nu = cu ? td_utf8_encode(cu, up, sizeof(up)) : 0;
    printf("  %-9s code=%-3u  %-4s %-4s\n", nm, code, nl ? lo : "-",
           nu ? up : "-");
  }
  return 0;
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "--list") == 0) {
    return cmd_list();
  }
  if (argc > 1 && strcmp(argv[1], "--keymap") == 0) {
    return cmd_keymap(argc > 2 ? argv[2] : "us");
  }
  if (argc > 2 && strcmp(argv[1], "--read") == 0) {
    int ms = (argc > 3) ? atoi(argv[3]) : 2000;
    return cmd_read(argv[2], ms);
  }
  return cmd_list();
}
