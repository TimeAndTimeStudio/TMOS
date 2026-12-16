/* test-image.c — pure PPM loader/scaler fixtures for the desktop wallpaper. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

static char *write_ppm(const char *body, size_t len) {
  char tmpl[] = "/tmp/td-image-XXXXXX";
  int fd = mkstemp(tmpl);
  if (fd < 0) {
    return NULL;
  }
  if (write(fd, body, len) != (ssize_t)len) {
    close(fd);
    unlink(tmpl);
    return NULL;
  }
  close(fd);
  char *path = malloc(strlen(tmpl) + 1);
  if (path != NULL) {
    strcpy(path, tmpl);
  }
  return path;
}

int main(void) {
  /* 2x2 P6 with a comment and a newline before the payload. */
  const char ppm[] =
      "P6\n# TMOS test\n2 2\n255\n"
      "\xff\x00\x00"  /* red   */
      "\x00\xff\x00"  /* green */
      "\x00\x00\xff"  /* blue  */
      "\xff\xff\xff"; /* white */
  char *path = write_ppm(ppm, sizeof(ppm) - 1);
  CHECK(path != NULL);
  if (path != NULL) {
    td_image img;
    CHECK_EQ_INT(td_image_load_ppm(path, &img), TD_OK);
    CHECK_EQ_INT(img.width, 2);
    CHECK_EQ_INT(img.height, 2);
    if (img.pixels != NULL) {
      CHECK_EQ_INT(img.pixels[0], 0xFFFF0000u);
      CHECK_EQ_INT(img.pixels[1], 0xFF00FF00u);
      CHECK_EQ_INT(img.pixels[2], 0xFF0000FFu);
      CHECK_EQ_INT(img.pixels[3], 0xFFFFFFFFu);

      uint32_t dst[4 * 4];
      CHECK_EQ_INT(td_image_scale_into(&img, dst, 4, 4), TD_OK);
      CHECK_EQ_INT(dst[0], 0xFFFF0000u);            /* top-left red */
      CHECK_EQ_INT(dst[3], 0xFF00FF00u);            /* top-right green */
      CHECK_EQ_INT(dst[4 * 3], 0xFF0000FFu);        /* bottom-left blue */
      CHECK_EQ_INT(dst[4 * 3 + 3], 0xFFFFFFFFu);    /* bottom-right white */

      CHECK(td_image_scale_into(&img, NULL, 4, 4) < 0);
      CHECK(td_image_scale_into(&img, dst, 0, 4) < 0);
    }
    td_image_free(&img);
    CHECK(img.pixels == NULL);
    CHECK_EQ_INT(td_image_load_ppm(path, &img), TD_OK);
    td_image_free(&img);
    unlink(path);
    free(path);
  }

  /* Missing and malformed files. */
  td_image img;
  CHECK_EQ_INT(td_image_load_ppm("/nonexistent/td-wallpaper.ppm", &img),
               TD_ERR_NOTFOUND);
  const char bad[] = "P3\n2 2\n255\n0 0 0\n";
  path = write_ppm(bad, sizeof(bad) - 1);
  CHECK(path != NULL);
  if (path != NULL) {
    CHECK(td_image_load_ppm(path, &img) < 0);
    unlink(path);
    free(path);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-image: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-image: ok\n");
  return 0;
}