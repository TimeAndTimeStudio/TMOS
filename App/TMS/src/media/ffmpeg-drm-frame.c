#define _GNU_SOURCE
#include "ffmpeg-drm-frame.h"

#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>

#include <drm_fourcc.h>
#include <drm_mode.h>

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message ? message : "FFmpeg DRM frame error");
}

static void free_drm_descriptor(void *opaque, uint8_t *data) {
  (void)opaque;
  AVDRMFrameDescriptor *descriptor = (AVDRMFrameDescriptor *)data;
  for (int i = 0; i < descriptor->nb_objects; i++) {
    if (descriptor->objects[i].fd >= 0) close(descriptor->objects[i].fd);
  }
  av_free(descriptor);
}

static bool required_dma_buf_size(const struct tms_gpu_frame *frame, size_t *size) {
  if (!frame->width || !frame->height || !frame->pitch) return false;
  if ((size_t)frame->pitch > (SIZE_MAX - (size_t)frame->offset) / frame->height) return false;
  *size = (size_t)frame->offset + (size_t)frame->pitch * frame->height;
  return *size > 0;
}

AVFrame *tms_ffmpeg_drm_frame_create(const struct tms_gpu_frame *gpu_frame,
                                     AVBufferRef *drm_frames_ctx,
                                     int64_t pts,
                                     char *error, size_t error_size) {
  size_t required_size = 0;
  if (!gpu_frame || gpu_frame->fd < 0 || !gpu_frame->fourcc || !drm_frames_ctx ||
      !required_dma_buf_size(gpu_frame, &required_size)) {
    set_error(error, error_size, "Invalid GPU DMA-BUF or DRM frame context");
    return NULL;
  }
  if (gpu_frame->width > 8192 || gpu_frame->height > 8192 || required_size > 512u * 1024u * 1024u) {
    set_error(error, error_size, "GPU DMA-BUF dimensions or size exceed the supported limit");
    return NULL;
  }
  int fd = fcntl(gpu_frame->fd, F_DUPFD_CLOEXEC, 3);
  if (fd < 0) {
    char message[256]; snprintf(message, sizeof(message), "Cannot duplicate GPU DMA-BUF: %s", strerror(errno));
    set_error(error, error_size, message);
    return NULL;
  }
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size <= 0 || (uint64_t)st.st_size < required_size ||
      (uint64_t)st.st_size > 512u * 1024u * 1024u ||
      gpu_frame->pitch < gpu_frame->width * 4u) {
    close(fd);
    set_error(error, error_size, "GPU DMA-BUF object is smaller than its declared image layout or has an invalid RGB stride");
    return NULL;
  }
  size_t object_size = (size_t)st.st_size;

  AVDRMFrameDescriptor *descriptor = av_mallocz(sizeof(*descriptor));
  AVFrame *frame = av_frame_alloc();
  if (!descriptor || !frame) {
    av_free(descriptor); av_frame_free(&frame); close(fd);
    set_error(error, error_size, "Out of memory creating FFmpeg DRM frame");
    return NULL;
  }
  descriptor->nb_objects = 1;
  descriptor->objects[0] = (AVDRMObjectDescriptor){
    .fd = fd,
    .size = object_size,
    .format_modifier = gpu_frame->modifier,
  };
  descriptor->nb_layers = 1;
  descriptor->layers[0].format = gpu_frame->fourcc;
  descriptor->layers[0].nb_planes = 1;
  descriptor->layers[0].planes[0] = (AVDRMPlaneDescriptor){
    .object_index = 0,
    .offset = (ptrdiff_t)gpu_frame->offset,
    .pitch = (ptrdiff_t)gpu_frame->pitch,
  };

  frame->buf[0] = av_buffer_create((uint8_t *)descriptor, sizeof(*descriptor),
      free_drm_descriptor, NULL, 0);
  if (!frame->buf[0]) {
    free_drm_descriptor(NULL, (uint8_t *)descriptor);
    av_frame_free(&frame);
    set_error(error, error_size, "FFmpeg could not own the DRM descriptor");
    return NULL;
  }
  frame->hw_frames_ctx = av_buffer_ref(drm_frames_ctx);
  if (!frame->hw_frames_ctx) {
    av_frame_free(&frame);
    set_error(error, error_size, "FFmpeg could not retain the DRM frame context");
    return NULL;
  }
  frame->data[0] = (uint8_t *)descriptor;
  frame->format = AV_PIX_FMT_DRM_PRIME;
  frame->width = (int)gpu_frame->width;
  frame->height = (int)gpu_frame->height;
  frame->pts = pts;
  return frame;
}

void tms_ffmpeg_gpu_layer_close(struct tms_owned_gpu_layer *layer) {
  if (!layer) return;
  for (uint32_t i = 0; i < layer->fd_count && i < TMS_GPU_LAYER_MAX_FDS; i++) {
    if (layer->fds[i] >= 0) close(layer->fds[i]);
  }
  memset(layer, 0, sizeof(*layer));
  for (uint32_t i = 0; i < TMS_GPU_LAYER_MAX_FDS; i++) layer->fds[i] = -1;
}

static int map_to_drm_prime(const AVFrame *source, AVBufferRef *drm_frames_ctx,
                            AVFrame **mapped_out, char *error,
                            size_t error_size) {
  AVFrame *mapped = av_frame_alloc();
  if (!mapped) {
    set_error(error, error_size, "FFmpeg could not allocate a mapped DRM frame");
    return -1;
  }
  int result = 0;
  bool custom_error = false;
  if (source->format == AV_PIX_FMT_DRM_PRIME) {
    result = av_frame_ref(mapped, (AVFrame *)source);
  } else if (source->format == AV_PIX_FMT_VAAPI && drm_frames_ctx) {
    mapped->hw_frames_ctx = av_buffer_ref(drm_frames_ctx);
    if (!mapped->hw_frames_ctx) {
      set_error(error, error_size, "FFmpeg could not retain the DRM frame context");
      result = AVERROR(ENOMEM);
      custom_error = true;
    } else {
      result = av_hwframe_map(mapped, (AVFrame *)source, AV_HWFRAME_MAP_READ);
    }
  } else {
    set_error(error, error_size, "GPU composition requires a VA-API or DRM PRIME frame");
    result = AVERROR(EINVAL);
    custom_error = true;
  }
  if (result < 0) {
    if (!custom_error && error && error_size) {
      char detail[AV_ERROR_MAX_STRING_SIZE] = {0};
      av_strerror(result, detail, sizeof(detail));
      snprintf(error, error_size, "FFmpeg could not map a VA-API frame to DRM PRIME: %s", detail);
    }
    av_frame_free(&mapped);
    return -1;
  }
  if (mapped->format != AV_PIX_FMT_DRM_PRIME || !mapped->data[0]) {
    set_error(error, error_size, "FFmpeg mapping did not produce a DRM PRIME frame");
    av_frame_free(&mapped);
    return -1;
  }
  *mapped_out = mapped;
  return 0;
}

int tms_ffmpeg_frame_to_gpu_layer(const AVFrame *frame,
                                  AVBufferRef *drm_frames_ctx,
                                  int32_t dst_x, int32_t dst_y,
                                  uint32_t dst_width, uint32_t dst_height,
                                  uint16_t opacity, int64_t zpos,
                                  struct tms_owned_gpu_layer *layer,
                                  char *error, size_t error_size) {
  if (!frame || !layer || !dst_width || !dst_height || dst_width > 16384 ||
      dst_height > 16384 || frame->width <= 0 || frame->height <= 0 ||
      frame->width > 16384 || frame->height > 16384) {
    set_error(error, error_size, "Invalid decoded frame or GPU layer geometry");
    return -1;
  }
  memset(layer, 0, sizeof(*layer));
  for (uint32_t i = 0; i < TMS_GPU_LAYER_MAX_FDS; i++) layer->fds[i] = -1;

  AVFrame *mapped = NULL;
  if (map_to_drm_prime(frame, drm_frames_ctx, &mapped, error, error_size) != 0)
    return -1;
  const AVDRMFrameDescriptor *descriptor =
      (const AVDRMFrameDescriptor *)mapped->data[0];
  if (!descriptor || descriptor->nb_objects < 1 ||
      descriptor->nb_objects > (int)TMS_GPU_LAYER_MAX_FDS ||
      descriptor->nb_layers != 1 || descriptor->layers[0].nb_planes < 1 ||
      descriptor->layers[0].nb_planes > (int)TMS_GPU_LAYER_MAX_FDS ||
      !descriptor->layers[0].format) {
    set_error(error, error_size, "Decoded DRM frame layout is not supported by the GPU compositor");
    av_frame_free(&mapped);
    return -1;
  }

  const AVDRMLayerDescriptor *source_layer = &descriptor->layers[0];
  struct tms_kms_plane *plane = &layer->plane;
  plane->format = source_layer->format;
  plane->width = (uint32_t)mapped->width;
  plane->height = (uint32_t)mapped->height;
  plane->rotation = 1u; /* DRM_MODE_ROTATE_0 */
  plane->fd_count = (uint32_t)source_layer->nb_planes;
  plane->src_w = plane->width << 16;
  plane->src_h = plane->height << 16;
  plane->dst_x = dst_x;
  plane->dst_y = dst_y;
  plane->dst_w = dst_width;
  plane->dst_h = dst_height;
  plane->alpha = opacity;
  plane->alpha_max = UINT16_MAX;
  plane->zpos = zpos;
  switch (mapped->colorspace) {
    case AVCOL_SPC_BT709: plane->color_encoding = 1; break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL: plane->color_encoding = 2; break;
    default: plane->color_encoding = 0; break;
  }
  plane->color_range = mapped->color_range == AVCOL_RANGE_JPEG ? 1u : 0u;

  const uint64_t modifier = descriptor->objects[0].format_modifier;
  for (int i = 0; i < source_layer->nb_planes; i++) {
    const AVDRMPlaneDescriptor *source_plane = &source_layer->planes[i];
    if (source_plane->object_index < 0 ||
        source_plane->object_index >= descriptor->nb_objects ||
        source_plane->pitch <= 0 || source_plane->pitch > UINT32_MAX ||
        source_plane->offset < 0 || source_plane->offset > UINT32_MAX ||
        descriptor->objects[source_plane->object_index].fd < 0 ||
        descriptor->objects[source_plane->object_index].format_modifier != modifier) {
      set_error(error, error_size, "Decoded DRM frame has inconsistent DMA-BUF planes");
      av_frame_free(&mapped);
      tms_ffmpeg_gpu_layer_close(layer);
      return -1;
    }
    const int source_fd = descriptor->objects[source_plane->object_index].fd;
    layer->fds[i] = fcntl(source_fd, F_DUPFD_CLOEXEC, 3);
    if (layer->fds[i] < 0) {
      char message[256];
      snprintf(message, sizeof(message), "Cannot duplicate decoded DMA-BUF: %s", strerror(errno));
      set_error(error, error_size, message);
      av_frame_free(&mapped);
      tms_ffmpeg_gpu_layer_close(layer);
      return -1;
    }
    plane->pitches[i] = (uint32_t)source_plane->pitch;
    plane->offsets[i] = (uint32_t)source_plane->offset;
    layer->fd_count++;
  }
  plane->modifier_hi = (uint32_t)(modifier >> 32);
  plane->modifier_lo = (uint32_t)modifier;
  av_frame_free(&mapped);
  return 0;
}
