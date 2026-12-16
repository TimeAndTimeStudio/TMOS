#ifndef TMS_FFMPEG_DRM_FRAME_H
#define TMS_FFMPEG_DRM_FRAME_H

#include "kms-gpu-compositor.h"

#include <libavutil/buffer.h>
#include <libavutil/frame.h>

#include <stddef.h>
#include <stdint.h>

#define TMS_GPU_LAYER_MAX_FDS 4u

struct tms_owned_gpu_layer {
  struct tms_kms_plane plane;
  int fds[TMS_GPU_LAYER_MAX_FDS];
  uint32_t fd_count;
};

/* Wraps an exported GPU DMA-BUF in FFmpeg's DRM_PRIME frame format. The
 * adapter duplicates the FD; the returned frame owns that duplicate and can
 * be mapped by FFmpeg's VA-API hardware context without a CPU pixel copy. */
AVFrame *tms_ffmpeg_drm_frame_create(const struct tms_gpu_frame *gpu_frame,
                                     AVBufferRef *drm_frames_ctx,
                                     int64_t pts,
                                     char *error, size_t error_size);

/* Maps a VA-API frame to DRM PRIME when needed and duplicates its DMA-BUFs
 * into an owned layer description suitable for the shared GPU compositor.
 * No pixel data is mapped into CPU memory. The caller supplies destination
 * geometry, opacity (0..65535) and z-order, then releases the layer after GPU
 * composition with tms_ffmpeg_gpu_layer_close(). */
int tms_ffmpeg_frame_to_gpu_layer(const AVFrame *frame,
                                  AVBufferRef *drm_frames_ctx,
                                  int32_t dst_x, int32_t dst_y,
                                  uint32_t dst_width, uint32_t dst_height,
                                  uint16_t opacity, int64_t zpos,
                                  struct tms_owned_gpu_layer *layer,
                                  char *error, size_t error_size);
void tms_ffmpeg_gpu_layer_close(struct tms_owned_gpu_layer *layer);

#endif
