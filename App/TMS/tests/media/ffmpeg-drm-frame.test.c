#define _GNU_SOURCE
#include "../../src/media/ffmpeg-drm-frame.h"
#include "../../src/media/ffmpeg-vaapi-decoder.h"

#include <libavutil/log.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/mem.h>
#include <drm_fourcc.h>

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
  av_log_set_level(AV_LOG_QUIET);
  char decoder_error[256] = {0};
  assert(tms_ffmpeg_vaapi_decoder_open("/dev/tms-no-such-render-node",
                                      decoder_error,
                                      sizeof(decoder_error)) == NULL);
  assert(decoder_error[0]);

  int source_fd = memfd_create("tms-gpu-frame-fixture", MFD_CLOEXEC);
  assert(source_fd >= 0);
  assert(ftruncate(source_fd, 4096) == 0);
  AVBufferRef *frames_ctx = av_buffer_alloc(16);
  assert(frames_ctx);
  struct tms_gpu_frame input = {
    .fd = source_fd,
    .width = 16,
    .height = 16,
    .fourcc = DRM_FORMAT_ABGR8888,
    .pitch = 64,
    .offset = 0,
    .modifier = DRM_FORMAT_MOD_LINEAR,
    .monotonic_ns = 123456789,
  };
  char error[256] = {0};
  struct tms_gpu_frame invalid = input;
  invalid.height = 0;
  assert(tms_ffmpeg_drm_frame_create(&invalid, NULL, 0, error, sizeof(error)) == NULL);
  assert(error[0]);
  error[0] = '\0';
  invalid = input;
  invalid.width = 16384;
  invalid.height = 16384;
  invalid.pitch = UINT32_MAX;
  assert(tms_ffmpeg_drm_frame_create(&invalid, NULL, 0, error, sizeof(error)) == NULL);
  assert(error[0]);
  error[0] = '\0';

  invalid = input; invalid.offset = 4090;
  assert(!tms_ffmpeg_drm_frame_create(&invalid, frames_ctx, 0, error, sizeof(error)));
  assert(strstr(error, "declared image layout"));
  invalid = input; invalid.pitch = 1;
  assert(!tms_ffmpeg_drm_frame_create(&invalid, frames_ctx, 0, error, sizeof(error)));
  assert(fcntl(source_fd, F_GETFD) >= 0);
  error[0] = '\0';
  AVFrame *frame = tms_ffmpeg_drm_frame_create(&input, frames_ctx, 42, error, sizeof(error));
  assert(frame && !error[0]);
  assert(frame->format == AV_PIX_FMT_DRM_PRIME);
  assert(frame->width == 16 && frame->height == 16 && frame->pts == 42);
  AVDRMFrameDescriptor *desc = (AVDRMFrameDescriptor *)frame->data[0];
  assert(desc->nb_objects == 1 && desc->nb_layers == 1);
  assert(desc->objects[0].fd != source_fd);
  assert(desc->objects[0].size == 4096);
  assert(desc->objects[0].format_modifier == DRM_FORMAT_MOD_LINEAR);
  assert(desc->layers[0].format == DRM_FORMAT_ABGR8888);
  assert(desc->layers[0].nb_planes == 1);
  assert(desc->layers[0].planes[0].object_index == 0);
  assert(desc->layers[0].planes[0].pitch == 64);
  struct tms_owned_gpu_layer layer;
  assert(tms_ffmpeg_frame_to_gpu_layer(frame, NULL, 12, 24, 320, 240,
                                        32768, 5, &layer, error,
                                        sizeof(error)) == 0);
  assert(layer.fd_count == 1 && layer.fds[0] != source_fd);
  assert(layer.plane.format == DRM_FORMAT_ABGR8888);
  assert(layer.plane.width == 16 && layer.plane.height == 16);
  assert(layer.plane.src_w == (16u << 16) && layer.plane.src_h == (16u << 16));
  assert(layer.plane.dst_x == 12 && layer.plane.dst_y == 24);
  assert(layer.plane.dst_w == 320 && layer.plane.dst_h == 240);
  assert(layer.plane.alpha == 32768 && layer.plane.alpha_max == UINT16_MAX);
  assert(layer.plane.zpos == 5 && layer.plane.fd_count == 1);
  struct tms_owned_gpu_layer invalid_layer;
  assert(tms_ffmpeg_frame_to_gpu_layer(frame, NULL, 0, 0, 0, 240, 65535, 0,
                                       &invalid_layer, error, sizeof(error)) == -1);
  assert(error[0]);
  int layer_fd = layer.fds[0];
  tms_ffmpeg_gpu_layer_close(&layer);
  assert(fcntl(layer_fd, F_GETFD) == -1 && errno == EBADF);
  int owned_fd = desc->objects[0].fd;
  av_frame_free(&frame);
  assert(fcntl(owned_fd, F_GETFD) == -1 && errno == EBADF);
  assert(fcntl(source_fd, F_GETFD) >= 0);
  av_buffer_unref(&frames_ctx);
  close(source_fd);
  puts("FFmpeg DRM PRIME frame adapter: pass");
  return 0;
}
