/* td-image.c — minimal still-image loader (binary PPM/P6) + scaler.
 *
 * The desktop background needs real pixels but TD must not link an image
 * library (and the ABI guard forbids GTK/cairo/freetype).  P6 PPM is the
 * smallest lossless format we can rasterise from a build-time SVG render:
 * rsvg-convert/ffmpeg produce it, the parser below is ~100 lines and pure.
 *
 * Pixels are stored in the shell's 0xAARRGGBB layout so a buffer can be blitted
 * straight into a wl_shm surface.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "td-widget.h"

static int ppm_token(FILE *f, char *out, size_t cap) {
  int c;
  size_t n = 0;
  /* Skip whitespace and comments. */
  for (;;) {
    c = fgetc(f);
    if (c == '#') {
      while (c != '\n' && c != EOF) {
        c = fgetc(f);
      }
      continue;
    }
    if (c == EOF) {
      return TD_ERR_INVALID;
    }
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      break;
    }
  }
  while (c != EOF && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
    if (n + 1 < cap) {
      out[n++] = (char)c;
    }
    c = fgetc(f);
  }
  out[n] = '\0';
  return (n == 0) ? TD_ERR_INVALID : TD_OK;
}

int td_image_load_ppm(const char *path, td_image *out) {
  if (path == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return TD_ERR_NOTFOUND;
  }
  char tok[32];
  if (ppm_token(f, tok, sizeof(tok)) != TD_OK || strcmp(tok, "P6") != 0) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  int w = 0, h = 0, maxv = 0;
  if (ppm_token(f, tok, sizeof(tok)) != TD_OK) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  w = atoi(tok);
  if (ppm_token(f, tok, sizeof(tok)) != TD_OK) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  h = atoi(tok);
  if (ppm_token(f, tok, sizeof(tok)) != TD_OK) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  maxv = atoi(tok);
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || maxv != 255) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  uint32_t *px = malloc((size_t)w * (size_t)h * sizeof(*px));
  if (px == NULL) {
    fclose(f);
    return TD_ERR_NOMEM;
  }
  size_t need = (size_t)w * (size_t)h * 3u;
  uint8_t *rgb = malloc(need);
  if (rgb == NULL) {
    free(px);
    fclose(f);
    return TD_ERR_NOMEM;
  }
  if (fread(rgb, 1, need, f) != need) {
    free(rgb);
    free(px);
    fclose(f);
    return TD_ERR_INVALID;
  }
  fclose(f);
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    px[i] = 0xFF000000u | ((uint32_t)rgb[i * 3] << 16) |
            ((uint32_t)rgb[i * 3 + 1] << 8) | (uint32_t)rgb[i * 3 + 2];
  }
  free(rgb);
  out->width = w;
  out->height = h;
  out->pixels = px;
  return TD_OK;
}

void td_image_free(td_image *img) {
  if (img == NULL) {
    return;
  }
  free(img->pixels);
  img->pixels = NULL;
  img->width = 0;
  img->height = 0;
}

int td_image_scale_into(const td_image *src, uint32_t *dst, int32_t dw,
                        int32_t dh) {
  if (src == NULL || src->pixels == NULL || dst == NULL || dw <= 0 || dh <= 0 ||
      src->width <= 0 || src->height <= 0) {
    return TD_ERR_INVALID;
  }
  for (int32_t y = 0; y < dh; y++) {
    int32_t sy = (int32_t)((int64_t)y * src->height / dh);
    if (sy >= src->height) {
      sy = src->height - 1;
    }
    const uint32_t *row = src->pixels + (size_t)sy * (size_t)src->width;
    uint32_t *out = dst + (size_t)y * (size_t)dw;
    for (int32_t x = 0; x < dw; x++) {
      int32_t sx = (int32_t)((int64_t)x * src->width / dw);
      if (sx >= src->width) {
        sx = src->width - 1;
      }
      out[x] = row[sx];
    }
  }
  return TD_OK;
}