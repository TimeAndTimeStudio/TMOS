/* test-vkcomp.c — headless Vulkan compositor (transfer path).
 *
 * Covers the pure clipping/format helpers, then (when an ICD with the needed
 * extensions is available) composites shm, solid and real udmabuf layers and
 * verifies the composed pixels:
 *   - red shm layer at (0,0)
 *   - blue shm layer at (8,8), on top (overlap must be blue)
 *   - green solid layer at (20,0)
 *   - green dma-buf layer at (0,20) via /dev/udmabuf
 *
 * Uses Mesa lavapipe on machines without a Vulkan GPU; it is a software
 * rasteriser, so this proves the Vulkan path, not hardware performance.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/udmabuf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "test.h"
#include "td-error.h"
#include "td-vkcomp.h"

#define RED 0xFFFF0000u   /* ARGB8888 */
#define BLUE 0xFF0000FFu
#define GREEN 0xFF00FF00u

static void fill_argb(void *p, int w, int h, int stride, uint32_t argb) {
  for (int y = 0; y < h; y++) {
    uint32_t *row = (uint32_t *)((uint8_t *)p + (size_t)y * (size_t)stride);
    for (int x = 0; x < w; x++) {
      row[x] = argb;
    }
  }
}

static int make_udmabuf(size_t size, uint32_t argb) {
  int memfd = memfd_create("td-vkcomp", MFD_ALLOW_SEALING | MFD_CLOEXEC);
  if (memfd < 0) {
    return -1;
  }
  if (ftruncate(memfd, (off_t)size) != 0) {
    close(memfd);
    return -1;
  }
  void *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
  if (map == MAP_FAILED) {
    close(memfd);
    return -1;
  }
  fill_argb(map, 32, 32, 256, argb);
  munmap(map, size);
  (void)fcntl(memfd, F_ADD_SEALS, F_SEAL_SHRINK);

  int dev = open("/dev/udmabuf", O_RDWR);
  if (dev < 0) {
    close(memfd);
    return -1;
  }
  struct udmabuf_create create = {
      .memfd = (__u32)memfd,
      .flags = UDMABUF_FLAGS_CLOEXEC,
      .offset = 0,
      .size = size,
  };
  int dma = ioctl(dev, UDMABUF_CREATE, &create);
  close(dev);
  close(memfd);
  return dma;
}

int main(void) {
  /* --- pure helpers --- */
  {
    td_vkcomp_rect in = {.x = -4, .y = -6, .width = 20, .height = 20};
    td_vkcomp_rect out;
    CHECK_EQ_INT(td_vkcomp_clip_rect(&in, 10, 10, &out), TD_OK);
    CHECK_EQ_INT(out.x, 0);
    CHECK_EQ_INT(out.y, 0);
    CHECK_EQ_INT(out.width, 10);
    CHECK_EQ_INT(out.height, 10);

    td_vkcomp_rect off = {.x = 10, .y = 10, .width = 4, .height = 4};
    CHECK_EQ_INT(td_vkcomp_clip_rect(&off, 10, 10, &out), TD_ERR_NOTFOUND);
    CHECK_EQ_INT(td_vkcomp_clip_rect(NULL, 10, 10, &out), TD_ERR_INVALID);
    CHECK_EQ_INT(td_vkcomp_clip_rect(&in, 0, 10, &out), TD_ERR_INVALID);

    CHECK_EQ_INT(td_vkcomp_shm_vk_format(0), 44u); /* BGRA */
    CHECK_EQ_INT(td_vkcomp_shm_vk_format(1), 44u);
    CHECK_EQ_INT(td_vkcomp_shm_vk_format(2), 0);
    CHECK_EQ_INT(td_vkcomp_drm_vk_format(0x34325241u), 44u); /* AR24 */
    CHECK_EQ_INT(td_vkcomp_drm_vk_format(0x34324241u), 37u); /* AB24 */
    CHECK_EQ_INT(td_vkcomp_drm_vk_format(999u), 0);
  }

  td_vkcomp *c = NULL;
  int rc = td_vkcomp_create(&c);
  if (rc != TD_OK || c == NULL) {
    printf("test-vkcomp: SKIP (no Vulkan compositor ICD: %d)\n", rc);
    return 0;
  }
  printf("test-vkcomp: device '%s' software=%d\n", td_vkcomp_device_name(c),
         td_vkcomp_is_software(c));

  uint8_t *red = malloc(64 * 16);
  uint8_t *blue = malloc(64 * 16);
  CHECK(red != NULL && blue != NULL);
  if (red != NULL) {
    fill_argb(red, 16, 16, 64, RED);
  }
  if (blue != NULL) {
    fill_argb(blue, 16, 16, 64, BLUE);
  }

  td_vkcomp_layer layers[4];
  memset(layers, 0, sizeof(layers));
  layers[0].kind = TD_VKCOMP_LAYER_SHM;
  layers[0].dst.x = 0;
  layers[0].dst.y = 0;
  layers[0].dst.width = 16;
  layers[0].dst.height = 16;
  layers[0].src_width = 16;
  layers[0].src_height = 16;
  layers[0].pixels = red;
  layers[0].stride = 64;
  layers[0].shm_format = 0; /* ARGB8888 */

  layers[1].kind = TD_VKCOMP_LAYER_SHM;
  layers[1].dst.x = 8;
  layers[1].dst.y = 8;
  layers[1].dst.width = 16;
  layers[1].dst.height = 16;
  layers[1].src_width = 16;
  layers[1].src_height = 16;
  layers[1].pixels = blue;
  layers[1].stride = 64;
  layers[1].shm_format = 0;

  layers[2].kind = TD_VKCOMP_LAYER_SOLID;
  layers[2].dst.x = 20;
  layers[2].dst.y = 0;
  layers[2].dst.width = 8;
  layers[2].dst.height = 8;
  layers[2].src_width = 1;
  layers[2].src_height = 1;
  layers[2].rgba[0] = 0;
  layers[2].rgba[1] = 255;
  layers[2].rgba[2] = 0;
  layers[2].rgba[3] = 255;

  /* dma-buf layer */
  int dma = make_udmabuf(256 * 32, GREEN);
  int dma_count = 0;
  if (dma >= 0) {
    td_vkcomp_layer *l = &layers[3];
    l->kind = TD_VKCOMP_LAYER_DMABUF;
    l->dst.x = 0;
    l->dst.y = 20;
    l->dst.width = 32;
    l->dst.height = 32;
    l->src_width = 32;
    l->src_height = 32;
    l->dmabuf_fd = dma;
    l->drm_format = 0x34325241u; /* AR24 */
    l->modifier = 0;             /* LINEAR */
    l->dmabuf_stride = 256;
    dma_count = 1;
  } else {
    printf("test-vkcomp: no /dev/udmabuf (errno=%d), dma-buf layer skipped\n", errno);
  }

  td_vkcomp_frame *frame = NULL;
  CHECK_EQ_INT(td_vkcomp_render(c, 64, 64, layers, 3 + (uint32_t)dma_count,
                                &frame),
               TD_OK);
  if (frame != NULL) {
    int32_t fw = 0, fh = 0;
    CHECK_EQ_INT(td_vkcomp_frame_size(frame, &fw, &fh), TD_OK);
    CHECK_EQ_INT(fw, 64);
    CHECK_EQ_INT(fh, 64);
    CHECK(td_vkcomp_frame_pixels(frame) != NULL);

    /* red layer (outside the blue overlap) */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 2, 2), 0xFF0000FFu);
    /* overlap: blue was drawn after red */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 10, 10), 0x0000FFFFu);
    /* blue-only region (above the dma-buf layer, which starts at y=20) */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 20, 10), 0x0000FFFFu);
    /* solid green */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 24, 4), 0x00FF00FFu);
    /* background (black, opaque) */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 63, 63), 0x000000FFu);
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, -1, 0), 0);
    if (dma_count) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 4, 24), 0x00FF00FFu);
      CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 15, 35), 0x00FF00FFu);
    }
    td_vkcomp_frame_free(frame);
  }

  if (dma >= 0) {
    close(dma);
  }
  free(red);
  free(blue);

  /* Scaled SHM layer (panel: 32x24 stretched across a 1280-wide output) must
   * keep rendering on every repeat (this used to upload with the destination
   * extent and produced nothing / corrupted the driver under lavapipe). */
  {
    const int SW = 32, SH = 24;
    unsigned char *panel = malloc((size_t)SW * SH * 4);
    CHECK(panel != NULL);
    if (panel != NULL) {
      for (int i = 0; i < SW * SH; i++) {
        panel[i * 4 + 0] = 0x10; /* B */
        panel[i * 4 + 1] = 0x20; /* G */
        panel[i * 4 + 2] = 0x30; /* R */
        panel[i * 4 + 3] = 0xFF; /* A */
      }
      td_vkcomp_layer pl;
      memset(&pl, 0, sizeof(pl));
      pl.kind = TD_VKCOMP_LAYER_SHM;
      pl.pixels = panel;
      pl.stride = SW * 4;
      pl.shm_format = 0;
      pl.src_width = SW;
      pl.src_height = SH;
      pl.dst.width = 1280;
      pl.dst.height = SH;
      int ok = 1;
      for (int i = 0; i < 12; i++) {
        td_vkcomp_frame *f2 = NULL;
        if (td_vkcomp_render(c, 1280, 800, &pl, 1, &f2) != TD_OK ||
            f2 == NULL || td_vkcomp_frame_pixel(f2, 5, 5) != 0x302010FFu ||
            td_vkcomp_frame_pixel(f2, 5, 100) != 0x000000FFu) {
          ok = 0;
        }
        td_vkcomp_frame_free(f2);
        if (!ok) {
          break;
        }
      }
      CHECK(ok && "scaled SHM layer did not render on repeated composites");
      free(panel);
    }
  }

  td_vkcomp_destroy(c);

  if (g_failures != 0) {
    fprintf(stderr, "test-vkcomp: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-vkcomp: ok\n");
  return 0;
}