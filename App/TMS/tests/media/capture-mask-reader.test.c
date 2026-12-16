/* Runtime test for the TMS mask-file reader: only a rectangle measured on the
 * display being captured may mask the composed frame. */
#define main tms_kms_media_main
#include "../../src/media/tms-kms-media.c"
#undef main

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_mask(const char *dir, const char *text) {
  char path[512];
  snprintf(path, sizeof(path), "%s/tms-capture-mask", dir);
  FILE *file = fopen(path, "we");
  assert(file != NULL);
  fputs(text, file);
  fclose(file);
}

int main(void) {
  char dir[] = "/tmp/tms-mask-XXXXXX";
  assert(mkdtemp(dir) != NULL);
  assert(setenv("XDG_RUNTIME_DIR", dir, 1) == 0);
  int32_t x = -1, y = -1;
  uint32_t width = 0, height = 0;

  /* No file yet: capture has no mask. */
  assert(!read_capture_mask(640, 480, &x, &y, &width, &height));

  /* A rectangle measured on the captured display is accepted. */
  write_mask(dir, "10 20 300 200 640 480\n");
  assert(read_capture_mask(640, 480, &x, &y, &width, &height));
  assert(x == 10 && y == 20 && width == 300 && height == 200);

  /* A rectangle measured on another display must not blank this capture. */
  x = y = -1;
  width = height = 0;
  assert(!read_capture_mask(1280, 720, &x, &y, &width, &height));

  /* Zero-size, truncated and garbage records are rejected. */
  write_mask(dir, "0 0 0 0 640 480\n");
  assert(!read_capture_mask(640, 480, &x, &y, &width, &height));
  write_mask(dir, "10 20 300 200 640\n");
  assert(!read_capture_mask(640, 480, &x, &y, &width, &height));
  write_mask(dir, "not a mask\n");
  assert(!read_capture_mask(640, 480, &x, &y, &width, &height));
  write_mask(dir, "-40 -20 300 200 640 480\n");
  assert(read_capture_mask(640, 480, &x, &y, &width, &height));
  assert(x == -40 && y == -20 && width == 300 && height == 200);

  char path[512];
  snprintf(path, sizeof(path), "%s/tms-capture-mask", dir);
  unlink(path);
  rmdir(dir);
  puts("capture-mask reader fixture passed");
  return 0;
}