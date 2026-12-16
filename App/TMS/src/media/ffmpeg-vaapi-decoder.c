#include "ffmpeg-vaapi-decoder.h"

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>

#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct tms_ffmpeg_vaapi_decoder {
  AVBufferRef *device;
  AVCodecContext *codec;
};

static void set_error(char *error, size_t size, const char *message) {
  if (error && size)
    snprintf(error, size, "%.*s", (int)(size - 1),
             message ? message : "VA-API decoder error");
}

static int fail_av(char *error, size_t size, const char *operation, int code) {
  char detail[AV_ERROR_MAX_STRING_SIZE] = {0};
  av_strerror(code, detail, sizeof(detail));
  if (error && size)
    snprintf(error, size, "%s: %s", operation, detail);
  return -1;
}

static enum AVPixelFormat choose_vaapi_format(AVCodecContext *codec,
                                               const enum AVPixelFormat *formats) {
  (void)codec;
  for (const enum AVPixelFormat *format = formats;
       *format != AV_PIX_FMT_NONE; ++format) {
    if (*format == AV_PIX_FMT_VAAPI)
      return *format;
  }
  return AV_PIX_FMT_NONE;
}

struct tms_ffmpeg_vaapi_decoder *tms_ffmpeg_vaapi_decoder_open(
    const char *render_node, char *error, size_t error_size) {
  if (!render_node || render_node[0] != '/') {
    set_error(error, error_size, "An absolute AMD/Intel render-node path is required");
    return NULL;
  }
  /* Do not accept libopenh264 as a substitute. The native VA-API hwaccel is
   * attached to FFmpeg's built-in `h264` decoder; a same-codec software
   * implementation does not expose DMA-BUF-backed VAAPI frames. */
  const AVCodec *codec = avcodec_find_decoder_by_name("h264");
  if (!codec) {
    set_error(error, error_size,
              "TMOS FFmpeg does not include the H.264 decoder");
    return NULL;
  }
  bool has_vaapi_h264 = false;
  for (int index = 0;; ++index) {
    const AVCodecHWConfig *config = avcodec_get_hw_config(codec, index);
    if (!config)
      break;
    if (config->device_type == AV_HWDEVICE_TYPE_VAAPI &&
        config->pix_fmt == AV_PIX_FMT_VAAPI &&
        (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
      has_vaapi_h264 = true;
      break;
    }
  }
  if (!has_vaapi_h264) {
    set_error(error, error_size,
              "TMOS FFmpeg H.264 decoder has no VA-API hardware-device path");
    return NULL;
  }
  struct tms_ffmpeg_vaapi_decoder *decoder = calloc(1, sizeof(*decoder));
  if (!decoder) {
    set_error(error, error_size, "Out of memory allocating VA-API decoder");
    return NULL;
  }
  int result = av_hwdevice_ctx_create(&decoder->device, AV_HWDEVICE_TYPE_VAAPI,
                                     render_node, NULL, 0);
  if (result < 0) {
    fail_av(error, error_size, "Open VA-API render node", result);
    tms_ffmpeg_vaapi_decoder_close(decoder);
    return NULL;
  }
  decoder->codec = avcodec_alloc_context3(codec);
  if (!decoder->codec) {
    set_error(error, error_size, "FFmpeg could not allocate H.264 decoder context");
    tms_ffmpeg_vaapi_decoder_close(decoder);
    return NULL;
  }
  decoder->codec->hw_device_ctx = av_buffer_ref(decoder->device);
  if (!decoder->codec->hw_device_ctx) {
    set_error(error, error_size, "FFmpeg could not retain the VA-API device");
    tms_ffmpeg_vaapi_decoder_close(decoder);
    return NULL;
  }
  decoder->codec->get_format = choose_vaapi_format;
  decoder->codec->pkt_timebase = (AVRational){1, 1000000};
  decoder->codec->thread_count = 1;
  decoder->codec->flags |= AV_CODEC_FLAG_LOW_DELAY;
  result = avcodec_open2(decoder->codec, codec, NULL);
  if (result < 0) {
    fail_av(error, error_size, "Open TMOS FFmpeg H.264 VA-API decoder", result);
    tms_ffmpeg_vaapi_decoder_close(decoder);
    return NULL;
  }
  return decoder;
}

AVBufferRef *tms_ffmpeg_vaapi_decoder_device(
    const struct tms_ffmpeg_vaapi_decoder *decoder) {
  return decoder ? decoder->device : NULL;
}

static int drain_frames(struct tms_ffmpeg_vaapi_decoder *decoder,
                        tms_ffmpeg_decoded_frame_fn callback, void *context,
                        char *error, size_t error_size) {
  AVFrame *frame = av_frame_alloc();
  if (!frame) {
    set_error(error, error_size, "FFmpeg could not allocate decoded frame");
    return -1;
  }
  int result;
  while ((result = avcodec_receive_frame(decoder->codec, frame)) >= 0) {
    if (frame->format != AV_PIX_FMT_VAAPI || !frame->hw_frames_ctx) {
      av_frame_unref(frame);
      set_error(error, error_size,
                "TMOS H.264 decoder returned a frame outside VA-API memory");
      av_frame_free(&frame);
      return -1;
    }
    const int callback_result = callback(context, frame);
    av_frame_unref(frame);
    if (callback_result != 0) {
      set_error(error, error_size, "Decoded-frame callback rejected a frame");
      av_frame_free(&frame);
      return -1;
    }
  }
  av_frame_free(&frame);
  if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
    return 0;
  return fail_av(error, error_size, "Read decoded VA-API frame", result);
}

int tms_ffmpeg_vaapi_decoder_packet(
    struct tms_ffmpeg_vaapi_decoder *decoder, const uint8_t *data,
    size_t size, int64_t pts, tms_ffmpeg_decoded_frame_fn callback,
    void *context, char *error, size_t error_size) {
  if (!decoder || !decoder->codec || !data || !size ||
      size > 64u * 1024u * 1024u || !callback) {
    set_error(error, error_size, "Invalid H.264 packet or decoder callback");
    return -1;
  }
  if (size > INT_MAX) {
    set_error(error, error_size, "H.264 packet exceeds FFmpeg packet limits");
    return -1;
  }
  AVPacket *packet = av_packet_alloc();
  if (!packet) {
    set_error(error, error_size, "FFmpeg could not allocate H.264 packet");
    return -1;
  }
  int result = av_new_packet(packet, (int)size);
  if (result < 0) {
    av_packet_free(&packet);
    return fail_av(error, error_size, "Allocate H.264 packet payload", result);
  }
  memcpy(packet->data, data, size);
  packet->pts = pts;
  packet->dts = pts;
  result = avcodec_send_packet(decoder->codec, packet);
  av_packet_free(&packet);
  if (result < 0)
    return fail_av(error, error_size, "Submit H.264 packet to VA-API decoder", result);
  return drain_frames(decoder, callback, context, error, error_size);
}

int tms_ffmpeg_vaapi_decoder_flush(
    struct tms_ffmpeg_vaapi_decoder *decoder,
    tms_ffmpeg_decoded_frame_fn callback, void *context, char *error,
    size_t error_size) {
  if (!decoder || !decoder->codec || !callback) {
    set_error(error, error_size, "Invalid VA-API decoder flush request");
    return -1;
  }
  int result = avcodec_send_packet(decoder->codec, NULL);
  if (result < 0 && result != AVERROR_EOF)
    return fail_av(error, error_size, "Flush H.264 VA-API decoder", result);
  return drain_frames(decoder, callback, context, error, error_size);
}

void tms_ffmpeg_vaapi_decoder_close(
    struct tms_ffmpeg_vaapi_decoder *decoder) {
  if (!decoder)
    return;
  avcodec_free_context(&decoder->codec);
  av_buffer_unref(&decoder->device);
  free(decoder);
}
