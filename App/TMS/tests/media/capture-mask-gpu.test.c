/* Real-GPU regression for the TMS capture mask.
 *
 * Composes a solid white 64x64 plane through the same GLES/KMS compositor the
 * media engine uses, then reads the composed framebuffer back. The mask must
 * black out exactly the requested capture rectangle, which is what stops a
 * live preview from containing itself.
 *
 * Skips (exit 77) when the host has no usable DRM render node. */
#include "../../src/media/kms-gpu-compositor.c"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#define SIZE 64

int main(void) {
  char error[256] = {0};
  struct tms_kms_gpu_compositor *c =
      tms_kms_gpu_compositor_create(SIZE, SIZE, error, sizeof(error));
  if (!c) {
    fprintf(stderr, "capture-mask GPU fixture skipped: %s\n", error);
    return 77;
  }
  int card = open("/dev/dri/card1", O_RDWR | O_CLOEXEC);
  if (card < 0) {
    fprintf(stderr, "capture-mask GPU fixture skipped: no /dev/dri/card1\n");
    tms_kms_gpu_compositor_destroy(c);
    return 77;
  }
  struct drm_mode_create_dumb dumb = {.width = SIZE, .height = SIZE, .bpp = 32};
  if (drmIoctl(card, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) != 0) {
    perror("DRM_IOCTL_MODE_CREATE_DUMB");
    return 1;
  }
  struct drm_mode_map_dumb map = {.handle = dumb.handle};
  if (drmIoctl(card, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) {
    perror("DRM_IOCTL_MODE_MAP_DUMB");
    return 1;
  }
  uint32_t *pixels = mmap(NULL, dumb.size, PROT_READ | PROT_WRITE, MAP_SHARED,
                          card, map.offset);
  assert(pixels != MAP_FAILED);
  for (uint32_t i = 0; i < SIZE * SIZE; i++) pixels[i] = 0xFFFFFFFFu;

  int fd = -1;
  assert(drmPrimeHandleToFD(card, dumb.handle, DRM_CLOEXEC | DRM_RDWR, &fd) == 0);
  struct tms_kms_plane plane = {
      .plane_id = 1,
      .plane_type = DRM_PLANE_TYPE_PRIMARY,
      .format = DRM_FORMAT_ARGB8888,
      .width = SIZE,
      .height = SIZE,
      .modifier_hi = 0,
      .modifier_lo = 0,
      .rotation = DRM_MODE_ROTATE_0,
      .fd_count = 1,
      .pitches = {dumb.pitch, 0, 0, 0},
      .offsets = {0, 0, 0, 0},
      .src_x = 0,
      .src_y = 0,
      .src_w = SIZE << 16,
      .src_h = SIZE << 16,
      .dst_x = 0,
      .dst_y = 0,
      .dst_w = SIZE,
      .dst_h = SIZE,
      .alpha = 1,
      .alpha_max = 1,
      .zpos = 0,
  };

  struct tms_gpu_frame frame = {.fd = -1};
  uint8_t rgba[4];

  int rc;

  /* 1. No mask: the whole composed frame is white. */
  tms_kms_gpu_compositor_set_capture_mask(c, 0, 0, 0, 0);
  rc = tms_kms_gpu_compositor_render_layers_timestamped(
      c, SIZE, SIZE, &plane, NULL, 1, &fd, 1, 1, &frame, error, sizeof(error));
  assert(rc == 0);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] > 250 && rgba[1] > 250 && rgba[2] > 250);
  glReadPixels(56, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] > 250 && rgba[1] > 250 && rgba[2] > 250);
  tms_gpu_frame_close(&frame);

  /* 2. Mask the left half: only that rectangle turns black. */
  tms_kms_gpu_compositor_set_capture_mask(c, 0, 0, SIZE / 2, SIZE);
  rc = tms_kms_gpu_compositor_render_layers_timestamped(
      c, SIZE, SIZE, &plane, NULL, 1, &fd, 1, 2, &frame, error, sizeof(error));
  assert(rc == 0);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] < 5 && rgba[1] < 5 && rgba[2] < 5);
  glReadPixels(56, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] > 250 && rgba[1] > 250 && rgba[2] > 250);
  tms_gpu_frame_close(&frame);

  /* 3. Mask the right half: the other side stays visible. */
  tms_kms_gpu_compositor_set_capture_mask(c, SIZE / 2, 0, SIZE / 2, SIZE);
  rc = tms_kms_gpu_compositor_render_layers_timestamped(
      c, SIZE, SIZE, &plane, NULL, 1, &fd, 1, 3, &frame, error, sizeof(error));
  assert(rc == 0);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] > 250 && rgba[1] > 250 && rgba[2] > 250);
  glReadPixels(56, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] < 5 && rgba[1] < 5 && rgba[2] < 5);
  tms_gpu_frame_close(&frame);

  /* 4. Disabling the mask restores the whole frame. */
  tms_kms_gpu_compositor_set_capture_mask(c, 0, 0, 0, 0);
  rc = tms_kms_gpu_compositor_render_layers_timestamped(
      c, SIZE, SIZE, &plane, NULL, 1, &fd, 1, 4, &frame, error, sizeof(error));
  assert(rc == 0);
  glBindFramebuffer(GL_FRAMEBUFFER, c->framebuffer);
  glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  assert(rgba[0] > 250 && rgba[1] > 250 && rgba[2] > 250);
  tms_gpu_frame_close(&frame);

  munmap(pixels, dumb.size);
  close(fd);
  close(card);
  tms_kms_gpu_compositor_destroy(c);
  puts("capture-mask GPU fixture passed (real composited pixels)");
  return 0;
}