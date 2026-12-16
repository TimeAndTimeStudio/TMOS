/* td-scanout-probe.c — put real frames on a KMS output through the
 * td_scanout_target path (M2 scanout gate).
 *
 *   td-scanout-probe [--card PATH] [--flips N]
 *
 * Opens the card, picks an output+mode (SETCRTC), then page-flips N solid
 * frames (red, green, blue, ...) and waits for each vblank.  Prints the output,
 * mode, and completed flip count.  Exits 0 only when at least one flip
 * completed; with no /dev/dri (or no DRM master) it reports the failure and
 * exits 1 — it never claims a display was driven unless the flip completed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "td-scanout.h"

static int fill_frame(uint8_t *buf, uint32_t w, uint32_t h, uint32_t stride,
                      uint8_t r, uint8_t g, uint8_t b) {
  if (buf == NULL || stride < w * 4u) {
    return -1;
  }
  for (uint32_t y = 0; y < h; y++) {
    uint8_t *row = buf + (size_t)y * stride;
    for (uint32_t x = 0; x < w; x++) {
      uint8_t *p = row + (size_t)x * 4u;
      p[0] = b;
      p[1] = g;
      p[2] = r;
      p[3] = 0xff;
    }
  }
  return 0;
}

int main(int argc, char **argv) {
  const char *card = "/dev/dri/card0";
  int flips = 3;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--card") == 0 && i + 1 < argc) {
      card = argv[++i];
    } else if (strcmp(argv[i], "--flips") == 0 && i + 1 < argc) {
      flips = atoi(argv[++i]);
    } else {
      fprintf(stderr, "usage: %s [--card PATH] [--flips N]\n", argv[0]);
      return 2;
    }
  }
  if (flips <= 0) {
    flips = 1;
  }

  td_scanout_target *t = NULL;
  int rc = td_scanout_target_open(card, &t);
  if (rc != TD_OK) {
    printf("scanout: open %s failed (rc=%d)\n", card, rc);
    return 1;
  }
  uint32_t w = td_scanout_target_width(t);
  uint32_t h = td_scanout_target_height(t);
  uint32_t stride = td_scanout_pitch(w);
  printf("scanout: %s %ux%u output=%s\n", card, w, h,
         td_scanout_target_output(t));
  uint8_t *frame = malloc((size_t)stride * h);
  if (frame == NULL) {
    td_scanout_target_close(t);
    return 1;
  }
  static const uint8_t colours[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
  for (int i = 0; i < flips; i++) {
    const uint8_t *c = colours[i % 3];
    (void)fill_frame(frame, w, h, stride, c[0], c[1], c[2]);
    rc = td_scanout_target_present(t, frame, (int32_t)w, (int32_t)h, stride);
    if (rc != TD_OK) {
      printf("scanout: present %d failed (rc=%d), flips=%llu\n", i, rc,
             (unsigned long long)td_scanout_target_flip_count(t));
      free(frame);
      td_scanout_target_close(t);
      return 1;
    }
  }
  printf("scanout: flips=%llu\n",
         (unsigned long long)td_scanout_target_flip_count(t));
  free(frame);
  td_scanout_target_close(t);
  return 0;
}