#define _GNU_SOURCE
#include "../kms/client.h"
#include "ffmpeg-drm-frame.h"
#include "ffmpeg-vaapi-decoder.h"
#include "kms-gpu-compositor.h"
#include "overlay-frame-socket.h"
#include "preview-frame-socket.h"
#include "scrcpy-protocol.h"
#include "frame-clock.h"

#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/opt.h>
#include <libavutil/time.h>

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define OUTPUT_WIDTH 1920
#define OUTPUT_HEIGHT 1080
#define VIDEO_BITRATE 4500000
#ifndef TMS_FFMPEG_BUILD_TAG
#define TMS_FFMPEG_BUILD_TAG "unverified"
#endif
#ifndef TMS_FFMPEG_BUILD_COMMIT
#define TMS_FFMPEG_BUILD_COMMIT "unverified"
#endif

static volatile sig_atomic_t stopping;
static void stop_signal(int signal_number) { (void)signal_number; stopping = 1; }

static int install_stop_signals(void) {
  struct sigaction action;
  memset(&action, 0, sizeof(action));
  action.sa_handler = stop_signal;
  sigemptyset(&action.sa_mask);
  /* Deliberately omit SA_RESTART so a signal interrupts broker recvmsg(). */
  if (sigaction(SIGINT, &action, NULL) != 0) return -1;
  if (sigaction(SIGTERM, &action, NULL) != 0) return -1;
  return 0;
}

struct media_pipeline {
  AVBufferRef *drm_device, *vaapi_device, *drm_frames;
  AVFilterGraph *filter_graph;
  AVFilterContext *filter_source, *filter_sink;
  AVCodecContext *encoder;
  AVFormatContext *muxer;
  AVStream *stream;
  int status_fd, fps;
  uint32_t source_width, source_height;
  int64_t source_fps_start_pts;
  uint64_t source_fps_frames;
  double source_fps;
  uint64_t sampled, captured, encoded, dropped;
  uint64_t last_report_ns, last_report_sampled, last_report_captured;
  uint64_t last_report_encoded, last_report_preview_presented;
  struct tms_preview_socket preview;
  struct tms_overlay_frame_socket overlay_socket;
  bool overlay_socket_open;
  bool capture_paused;
  uint64_t android_decoded, android_repeated, last_report_decoded;
};

static int send_preview_frame(struct media_pipeline *p, const struct tms_gpu_frame *frame) {
  return tms_preview_socket_send(&p->preview, getenv("TMS_KMS_PREVIEW_SOCKET"),
      frame, (uint64_t)av_gettime_relative() * 1000u);
}

static int open_overlay_frame_socket(struct media_pipeline *p,
                                     char *error, size_t error_size) {
  const char *path = getenv("TMS_KMS_OVERLAY_SOCKET");
  if (!path || !*path) return 0;
  if (tms_overlay_frame_socket_open(&p->overlay_socket, path, getuid(),
                                    error, error_size) != 0)
    return -1;
  p->overlay_socket_open = true;
  return 0;
}

static void set_error(char *error, size_t size, const char *message);

/* TMA publishes its own window rectangle in display pixels at
 * $XDG_RUNTIME_DIR/tms-capture-mask:
 *   x y width height display_width display_height
 * Masking that rectangle keeps the TMS window (and the live preview inside it)
 * out of the composed capture, so a preview of the screen cannot contain
 * itself. The display size guard makes a mask meant for another monitor a
 * no-op instead of a black box in the wrong place. */
static bool read_capture_mask(uint32_t frame_width, uint32_t frame_height,
                              int32_t *x, int32_t *y, uint32_t *width,
                              uint32_t *height) {
  const char *runtime = getenv("XDG_RUNTIME_DIR");
  if (!runtime || runtime[0] != '/') return false;
  char path[512];
  const int written = snprintf(path, sizeof(path), "%s/tms-capture-mask", runtime);
  if (written <= 0 || (size_t)written >= sizeof(path)) return false;
  FILE *file = fopen(path, "re");
  if (!file) return false;
  int mask_x = 0, mask_y = 0, mask_w = 0, mask_h = 0;
  int display_w = 0, display_h = 0;
  const int fields = fscanf(file, "%d %d %d %d %d %d",
                            &mask_x, &mask_y, &mask_w, &mask_h,
                            &display_w, &display_h);
  fclose(file);
  if (fields != 6 || mask_w <= 0 || mask_h <= 0 ||
      display_w <= 0 || display_h <= 0 ||
      (uint32_t)display_w != frame_width ||
      (uint32_t)display_h != frame_height) {
    return false;
  }
  *x = mask_x; *y = mask_y;
  *width = (uint32_t)mask_w; *height = (uint32_t)mask_h;
  return true;
}

static int render_capture_layers(
    struct media_pipeline *p, struct tms_kms_gpu_compositor *compositor,
    const struct tms_kms_capture *capture,
    const struct tms_kms_plane *extra_plane, const int *extra_fds,
    uint32_t extra_fd_count, struct tms_gpu_frame *output, char *error,
    size_t error_size) {
  const bool paused = capture->response.status == TMS_KMS_SESSION_INACTIVE;
  if (p->capture_paused != paused) {
    /* Queued old surfaces must not delay a privacy transition, even if all
     * preview leases are held. The shell clears on disconnect before it
     * accepts the fresh black/resumed stream. */
    tms_preview_socket_close(&p->preview);
    p->preview.retry_after_ns = 0;
  }
  if (paused) {
    p->capture_paused = true;
    /* Never composite desktop, Android, or cached browser layers while the
     * session cannot be proven active/unlocked. */
    return tms_kms_gpu_compositor_render_layers_timestamped(
        compositor, OUTPUT_WIDTH, OUTPUT_HEIGHT, NULL, NULL, 0, NULL, 0,
        capture->response.monotonic_ns, output, error, error_size);
  }
  p->capture_paused = false;
  if (p->overlay_socket_open &&
      tms_overlay_frame_socket_poll(&p->overlay_socket, error, error_size) < 0)
    return -1;
  struct tms_kms_plane planes[TMS_KMS_MAX_PLANES];
  uint64_t plane_timestamps[TMS_KMS_MAX_PLANES] = {0};
  int fds[TMS_KMS_MAX_FDS];
  uint32_t plane_count = capture->response.plane_count;
  uint32_t fd_count = (uint32_t)capture->fd_count;
  if (plane_count > TMS_KMS_MAX_PLANES || fd_count > TMS_KMS_MAX_FDS) {
    set_error(error, error_size, "KMS capture exceeds compositor layer capacity");
    return -1;
  }
  memcpy(planes, capture->planes, plane_count * sizeof(planes[0]));
  memcpy(fds, capture->fds, fd_count * sizeof(fds[0]));
  int64_t top_zpos = 0;
  for (uint32_t i = 0; i < plane_count; i++)
    if (planes[i].zpos >= top_zpos) top_zpos = planes[i].zpos + 1;

  if (extra_plane) {
    if (plane_count >= TMS_KMS_MAX_PLANES ||
        extra_fd_count > TMS_KMS_MAX_FDS - fd_count) {
      set_error(error, error_size, "KMS plus Android exceeds compositor capacity");
      return -1;
    }
    planes[plane_count] = *extra_plane;
    planes[plane_count].zpos = top_zpos++;
    memcpy(fds + fd_count, extra_fds, extra_fd_count * sizeof(fds[0]));
    plane_count++;
    fd_count += extra_fd_count;
  }

  if (p->overlay_socket_open) {
    for (uint32_t i = 0; i < TMS_OVERLAY_MAX_LAYERS; i++) {
      const struct tms_overlay_frame *overlay =
          &p->overlay_socket.frames[i];
      if (!overlay->active) continue;
      if (plane_count >= TMS_KMS_MAX_PLANES ||
          overlay->fd_count > TMS_KMS_MAX_FDS - fd_count) {
        set_error(error, error_size,
                  "KMS and active overlays exceed GPU compositor capacity");
        return -1;
      }
      planes[plane_count] = overlay->plane;
      planes[plane_count].zpos = top_zpos++;
      memcpy(fds + fd_count, overlay->fds,
             overlay->fd_count * sizeof(fds[0]));
      plane_timestamps[plane_count] = overlay->monotonic_ns;
      plane_count++;
      fd_count += overlay->fd_count;
    }
  }
  int32_t mask_x = 0, mask_y = 0;
  uint32_t mask_w = 0, mask_h = 0;
  if (read_capture_mask(capture->response.width, capture->response.height,
                        &mask_x, &mask_y, &mask_w, &mask_h)) {
    tms_kms_gpu_compositor_set_capture_mask(compositor, mask_x, mask_y,
                                            mask_w, mask_h);
  } else {
    tms_kms_gpu_compositor_set_capture_mask(compositor, 0, 0, 0, 0);
  }
  const int rendered = tms_kms_gpu_compositor_render_layers_timestamped(
      compositor, capture->response.width, capture->response.height, planes,
      plane_timestamps, plane_count, fds, fd_count,
      capture->response.monotonic_ns, output, error, error_size);
  if (rendered != 0) return rendered;
  if (p->overlay_socket_open &&
      tms_overlay_frame_socket_acknowledge(&p->overlay_socket, error,
                                            error_size) < 0)
    return -1;
  return 0;
}

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message ? message : "media pipeline error");
}

static int fail_av(char *error, size_t size, const char *operation, int code) {
  char detail[AV_ERROR_MAX_STRING_SIZE] = {0};
  av_strerror(code, detail, sizeof(detail));
  snprintf(error, size, "%s: %s", operation, detail);
  return -1;
}

static bool parse_u32(const char *text, uint32_t *value) {
  if (!text || !*text) return false;
  errno = 0; char *end = NULL; unsigned long parsed = strtoul(text, &end, 10);
  if (errno || !end || *end || parsed == 0 || parsed > UINT32_MAX) return false;
  *value = (uint32_t)parsed; return true;
}

static bool parse_u32_zero_ok(const char *text, uint32_t *value) {
  if (!text || !*text) return false;
  errno = 0; char *end = NULL; unsigned long parsed = strtoul(text, &end, 10);
  if (errno || !end || *end || parsed > UINT32_MAX) return false;
  *value = (uint32_t)parsed; return true;
}

static bool parse_display_id(const char *text, uint64_t *value) {
  if (!text || !*text || strlen(text) > 16) return false;
  errno = 0; char *end = NULL; unsigned long long parsed = strtoull(text, &end, 16);
  if (errno || !end || *end || parsed == 0) return false;
  *value = (uint64_t)parsed; return true;
}

static uint64_t monotonic_ns(void) {
  return (uint64_t)av_gettime_relative() * 1000u;
}

static void report_status(struct media_pipeline *p, const char *state,
                          bool force) {
  if (p->status_fd < 0) return;
  tms_preview_socket_poll(&p->preview);
  uint64_t now = monotonic_ns();
  if (!force && p->last_report_ns && now - p->last_report_ns < 1000000000u)
    return;
  double elapsed = p->last_report_ns
                       ? (double)(now - p->last_report_ns) / 1e9
                       : 0.0;
  double sample_fps = elapsed > 0.0
                          ? (double)(p->sampled - p->last_report_sampled) /
                                elapsed
                          : 0.0;
  double composited_fps = elapsed > 0.0
                              ? (double)(p->captured -
                                        p->last_report_captured) /
                                    elapsed
                              : 0.0;
  double enc_fps = elapsed > 0.0
                       ? (double)(p->encoded - p->last_report_encoded) /
                             elapsed
                       : 0.0;
  double preview_fps =
      elapsed > 0.0
          ? (double)(p->preview.presented - p->last_report_preview_presented) /
                elapsed
          : 0.0;
  dprintf(p->status_fd,
      "{\"type\":\"media\",\"monotonicNs\":\"%" PRIu64 "\",\"state\":\"%s\",\"requestedFps\":%d,"
      "\"screenSampleFps\":%.2f,\"compositedFps\":%.2f,"
      "\"encodedFps\":%.2f,\"previewFps\":%.2f,"
      "\"sourceFps\":%.2f,\"capturePaused\":%s,"
      "\"decodedFps\":%.2f,\"androidDecoded\":%" PRIu64 ",\"androidRepeated\":%" PRIu64 ","
      "\"sourceWidth\":%u,\"sourceHeight\":%u,"
      "\"sampled\":%" PRIu64 ",\"previewPresented\":%" PRIu64 ","
      "\"captured\":%" PRIu64 ",\"encoded\":%" PRIu64 ",\"dropped\":%" PRIu64 ","
      "\"previewConnected\":%s,\"previewDropped\":%" PRIu64 "}\n",
      now, state, p->fps, sample_fps, composited_fps, enc_fps, preview_fps,
      p->source_fps, p->capture_paused ? "true" : "false",
      elapsed > 0.0 ? (double)(p->android_decoded - p->last_report_decoded) / elapsed : 0.0,
      p->android_decoded, p->android_repeated,
      p->source_width, p->source_height,
      p->sampled, p->preview.presented, p->captured, p->encoded, p->dropped,
      p->preview.fd >= 0 ? "true" : "false", p->preview.dropped);
  p->last_report_ns = now;
  p->last_report_sampled = p->sampled;
  p->last_report_captured = p->captured;
  p->last_report_encoded = p->encoded;
  p->last_report_preview_presented = p->preview.presented;
  p->last_report_decoded = p->android_decoded;
}

static int init_filter_graph(struct media_pipeline *p, char *error, size_t size) {
  p->filter_graph = avfilter_graph_alloc();
  if (!p->filter_graph) { set_error(error, size, "FFmpeg could not allocate the VA-API filter graph"); return -1; }
  const AVFilter *buffer = avfilter_get_by_name("buffer");
  const AVFilter *hwmap = avfilter_get_by_name("hwmap");
  const AVFilter *scale = avfilter_get_by_name("scale_vaapi");
  const AVFilter *sink = avfilter_get_by_name("buffersink");
  if (!buffer || !hwmap || !scale || !sink) {
    set_error(error, size, "TMOS FFmpeg must provide buffer, hwmap, scale_vaapi and buffersink"); return -1;
  }
  char args[256];
  snprintf(args, sizeof(args), "video_size=%ux%u:pix_fmt=%d:time_base=1/%d:pixel_aspect=1/1:frame_rate=%d/1",
      OUTPUT_WIDTH, OUTPUT_HEIGHT, AV_PIX_FMT_DRM_PRIME, p->fps, p->fps);
  int rc;
  p->filter_source = avfilter_graph_alloc_filter(p->filter_graph, buffer, "kms_dmabuf");
  if (!p->filter_source) { set_error(error, size, "FFmpeg could not allocate the DMA-BUF source"); return -1; }
  AVBufferSrcParameters *params = av_buffersrc_parameters_alloc();
  if (!params) { set_error(error, size, "FFmpeg could not allocate source parameters"); return -1; }
  params->format = AV_PIX_FMT_DRM_PRIME; params->width = OUTPUT_WIDTH; params->height = OUTPUT_HEIGHT;
  params->time_base = (AVRational){1, p->fps}; params->sample_aspect_ratio = (AVRational){1, 1};
  params->hw_frames_ctx = av_buffer_ref(p->drm_frames);
  if (!params->hw_frames_ctx) { av_free(params); set_error(error, size, "Cannot retain the DRM frame context"); return -1; }
  rc = av_buffersrc_parameters_set(p->filter_source, params);
  av_buffer_unref(&params->hw_frames_ctx); av_free(params);
  if (rc < 0) return fail_av(error, size, "Configure DMA-BUF source", rc);
  /* buffer validates DRM_PRIME during initialization and requires its
   * hardware frames context to be present at that point. graph_create_filter
   * initializes immediately, so allocate, configure, then initialize here. */
  rc = avfilter_init_str(p->filter_source, args);
  if (rc < 0) return fail_av(error, size, "Initialize DMA-BUF source", rc);
  AVFilterContext *map = NULL, *convert = NULL;
  rc = avfilter_graph_create_filter(&map, hwmap, "direct_vaapi", "derive_device=vaapi:mode=direct", NULL, p->filter_graph);
  if (rc < 0) return fail_av(error, size, "Create direct VA-API DMA-BUF import", rc);
  snprintf(args, sizeof(args), "w=%u:h=%u:format=nv12:mode=fast", OUTPUT_WIDTH, OUTPUT_HEIGHT);
  rc = avfilter_graph_create_filter(&convert, scale, "gpu_rgba_to_nv12", args, NULL, p->filter_graph);
  if (rc < 0) return fail_av(error, size, "Create GPU RGBA-to-NV12 conversion", rc);
  rc = avfilter_graph_create_filter(&p->filter_sink, sink, "vaapi_nv12",
      "pixel_formats=vaapi", NULL, p->filter_graph);
  if (rc < 0) return fail_av(error, size, "Create VA-API sink", rc);
  if ((rc = avfilter_link(p->filter_source, 0, map, 0)) < 0 ||
      (rc = avfilter_link(map, 0, convert, 0)) < 0 ||
      (rc = avfilter_link(convert, 0, p->filter_sink, 0)) < 0)
    return fail_av(error, size, "Connect GPU filter graph", rc);
  rc = avfilter_graph_config(p->filter_graph, NULL);
  if (rc < 0) return fail_av(error, size, "Configure GPU filter graph", rc);
  AVBufferRef *output_frames = av_buffersink_get_hw_frames_ctx(p->filter_sink);
  if (!output_frames || ((AVHWFramesContext *)output_frames->data)->sw_format != AV_PIX_FMT_NV12) {
    set_error(error, size, "FFmpeg VA-API graph did not produce NV12 GPU surfaces"); return -1;
  }
  return 0;
}

static int init_encoder_and_muxer(struct media_pipeline *p, char *error, size_t size) {
  const AVCodec *codec = avcodec_find_encoder_by_name("h264_vaapi");
  if (!codec) { set_error(error, size, "TMOS FFmpeg does not include h264_vaapi"); return -1; }
  p->encoder = avcodec_alloc_context3(codec);
  if (!p->encoder) { set_error(error, size, "FFmpeg could not allocate H.264 encoder"); return -1; }
  p->encoder->width = OUTPUT_WIDTH; p->encoder->height = OUTPUT_HEIGHT;
  p->encoder->time_base = (AVRational){1, p->fps}; p->encoder->framerate = (AVRational){p->fps, 1};
  p->encoder->pix_fmt = AV_PIX_FMT_VAAPI; p->encoder->bit_rate = VIDEO_BITRATE;
  p->encoder->rc_max_rate = VIDEO_BITRATE; p->encoder->rc_buffer_size = VIDEO_BITRATE * 2;
  p->encoder->gop_size = p->fps * 2; p->encoder->max_b_frames = 0;
  /* Matroska stores H.264 codec configuration in CodecPrivate, so request
   * global headers before opening h264_vaapi and copying its parameters. */
  p->encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  p->encoder->color_range = AVCOL_RANGE_MPEG; p->encoder->colorspace = AVCOL_SPC_BT709;
  p->encoder->color_primaries = AVCOL_PRI_BT709; p->encoder->color_trc = AVCOL_TRC_BT709;
  AVBufferRef *frames = av_buffersink_get_hw_frames_ctx(p->filter_sink);
  if (!frames || !(p->encoder->hw_frames_ctx = av_buffer_ref(frames))) {
    set_error(error, size, "FFmpeg did not expose the VA-API NV12 surface pool"); return -1;
  }
  AVDictionary *options = NULL; av_dict_set(&options, "rc_mode", "CBR", 0);
  int rc = avcodec_open2(p->encoder, codec, &options); av_dict_free(&options);
  if (rc < 0) return fail_av(error, size, "Open TMOS h264_vaapi encoder", rc);
  rc = avformat_alloc_output_context2(&p->muxer, NULL, "matroska", "pipe:1");
  if (rc < 0 || !p->muxer) return fail_av(error, size, "Create H.264 packet container", rc < 0 ? rc : AVERROR(ENOMEM));
  p->stream = avformat_new_stream(p->muxer, NULL);
  if (!p->stream) { set_error(error, size, "FFmpeg could not allocate encoded stream"); return -1; }
  p->stream->time_base = p->encoder->time_base;
  rc = avcodec_parameters_from_context(p->stream->codecpar, p->encoder);
  if (rc < 0) return fail_av(error, size, "Set Matroska stream parameters", rc);
  if (!(p->muxer->oformat->flags & AVFMT_NOFILE)) {
    rc = avio_open(&p->muxer->pb, "pipe:1", AVIO_FLAG_WRITE);
    if (rc < 0) return fail_av(error, size, "Open encoded video output", rc);
  }
  rc = avformat_write_header(p->muxer, NULL);
  if (rc < 0) return fail_av(error, size, "Write Matroska header", rc);
  return 0;
}

static int encode_filtered(struct media_pipeline *p, char *error, size_t size) {
  AVFrame *frame = av_frame_alloc(); AVPacket *packet = av_packet_alloc();
  if (!frame || !packet) { av_frame_free(&frame); av_packet_free(&packet); set_error(error, size, "Out of memory encoding KMS frames"); return -1; }
  int rc;
  while ((rc = av_buffersink_get_frame(p->filter_sink, frame)) >= 0) {
    rc = avcodec_send_frame(p->encoder, frame); av_frame_unref(frame);
    if (rc < 0) { fail_av(error, size, "Submit NV12 frame to encoder", rc); goto fail; }
    while ((rc = avcodec_receive_packet(p->encoder, packet)) >= 0) {
      packet->stream_index = p->stream->index;
      av_packet_rescale_ts(packet, p->encoder->time_base, p->stream->time_base);
      rc = av_interleaved_write_frame(p->muxer, packet); av_packet_unref(packet);
      if (rc < 0) { fail_av(error, size, "Write H.264 packet", rc); goto fail; }
      p->encoded++;
    }
    if (rc != AVERROR(EAGAIN) && rc != AVERROR_EOF) { fail_av(error, size, "Receive H.264 packet", rc); goto fail; }
  }
  if (rc != AVERROR(EAGAIN) && rc != AVERROR_EOF) { fail_av(error, size, "Read converted frame", rc); goto fail; }
  av_frame_free(&frame); av_packet_free(&packet); return 0;
fail:
  av_frame_free(&frame); av_packet_free(&packet); return -1;
}

static int flush_encoder(struct media_pipeline *p, char *error, size_t size) {
  int rc = avcodec_send_frame(p->encoder, NULL);
  if (rc < 0 && rc != AVERROR_EOF) return fail_av(error, size, "Flush H.264 encoder", rc);
  AVPacket *packet = av_packet_alloc();
  if (!packet) { set_error(error, size, "Out of memory flushing H.264 encoder"); return -1; }
  while ((rc = avcodec_receive_packet(p->encoder, packet)) >= 0) {
    packet->stream_index = p->stream->index;
    av_packet_rescale_ts(packet, p->encoder->time_base, p->stream->time_base);
    rc = av_interleaved_write_frame(p->muxer, packet);
    av_packet_unref(packet);
    if (rc < 0) { av_packet_free(&packet); return fail_av(error, size, "Write final H.264 packet", rc); }
    p->encoded++;
  }
  av_packet_free(&packet);
  if (rc != AVERROR_EOF && rc != AVERROR(EAGAIN)) return fail_av(error, size, "Finish H.264 encoder", rc);
  return 0;
}

static void cleanup(struct media_pipeline *p) {
  if (p->overlay_socket_open) {
    tms_overlay_frame_socket_close(&p->overlay_socket);
    p->overlay_socket_open = false;
  }
  if (p->muxer) {
    if (p->muxer->pb && !(p->muxer->oformat->flags & AVFMT_NOFILE)) avio_closep(&p->muxer->pb);
    avformat_free_context(p->muxer);
  }
  avcodec_free_context(&p->encoder); avfilter_graph_free(&p->filter_graph);
  av_buffer_unref(&p->drm_frames); av_buffer_unref(&p->vaapi_device); av_buffer_unref(&p->drm_device);
}

static int run_media(uint64_t display_id, int fps, bool preview_only) {
  int result = 1, rc; char error[512] = {0};
  struct media_pipeline p = {.fps = fps, .status_fd = 3, .preview = {.fd = -1}};
  const char *status_fd = getenv("TMS_MEDIA_STATUS_FD");
  if (status_fd && *status_fd) { uint32_t v; p.status_fd = parse_u32(status_fd, &v) ? (int)v : -1; }
  struct tms_kms_session session = {.fd = -1};
  struct tms_kms_capture capture; memset(&capture, 0, sizeof(capture));
  for (size_t i = 0; i < TMS_KMS_MAX_FDS; i++) capture.fds[i] = -1;
  struct tms_kms_gpu_compositor *compositor = NULL;
  struct tms_gpu_frame gpu = {.fd = -1}; AVFrame *drm_frame = NULL;
  uint64_t first_pts_ns = 0, next_output_ns = 0, frame_interval = 1000000000u / (uint64_t)fps;
  av_log_set_level(AV_LOG_WARNING); avformat_network_init();
  if (tms_kms_session_open(&session, display_id, error, sizeof(error)) != 0) goto done;
  rc = tms_kms_session_capture(&session, &capture, error, sizeof(error));
  if (rc < 0) goto done;
  if (rc == TMS_KMS_CAPTURE_OK) p.sampled++;
  else capture.response.monotonic_ns = monotonic_ns();
  compositor = tms_kms_gpu_compositor_create_for_display(
      OUTPUT_WIDTH, OUTPUT_HEIGHT, display_id, error, sizeof(error));
  if (!compositor) goto done;
  if (open_overlay_frame_socket(&p, error, sizeof(error)) != 0) goto done;
  if (!preview_only) {
    rc = av_hwdevice_ctx_create(&p.drm_device, AV_HWDEVICE_TYPE_DRM,
        tms_kms_gpu_compositor_render_node(compositor), NULL, 0);
    if (rc < 0) { fail_av(error, sizeof(error), "Open GPU DRM node in TMOS FFmpeg", rc); goto done; }
    rc = av_hwdevice_ctx_create(&p.vaapi_device, AV_HWDEVICE_TYPE_VAAPI,
        tms_kms_gpu_compositor_render_node(compositor), NULL, 0);
    if (rc < 0) { fail_av(error, sizeof(error), "Open matching GPU VA-API device in TMOS FFmpeg", rc); goto done; }
    p.drm_frames = av_hwframe_ctx_alloc(p.drm_device);
    if (!p.drm_frames) { set_error(error, sizeof(error), "FFmpeg could not allocate DRM PRIME frames"); goto done; }
    AVHWFramesContext *drm = (AVHWFramesContext *)p.drm_frames->data;
    drm->format = AV_PIX_FMT_DRM_PRIME; drm->sw_format = AV_PIX_FMT_RGBA;
    drm->width = OUTPUT_WIDTH; drm->height = OUTPUT_HEIGHT;
    rc = av_hwframe_ctx_init(p.drm_frames);
    if (rc < 0) { fail_av(error, sizeof(error), "Initialize DRM PRIME frame context", rc); goto done; }
    if (init_filter_graph(&p, error, sizeof(error)) != 0 || init_encoder_and_muxer(&p, error, sizeof(error)) != 0) goto done;
  }
  if (install_stop_signals() != 0) { snprintf(error, sizeof(error), "Cannot install stop signal handlers: %s", strerror(errno)); goto done; }
  report_status(&p, "running", true);

  while (!stopping) {
    uint64_t capture_ns = capture.response.monotonic_ns;
    if (!next_output_ns || capture_ns >= next_output_ns) {
      if (!first_pts_ns) first_pts_ns = capture_ns;
      if (render_capture_layers(&p, compositor, &capture, NULL, NULL, 0,
                                &gpu, error, sizeof(error)) != 0) goto done;
      (void)send_preview_frame(&p, &gpu);
      if (!preview_only) {
        int64_t pts = av_rescale_q((int64_t)(capture_ns - first_pts_ns), (AVRational){1, 1000000000}, p.encoder->time_base);
        drm_frame = tms_ffmpeg_drm_frame_create(&gpu, p.drm_frames, pts, error, sizeof(error));
      }
      tms_gpu_frame_close(&gpu);
      p.captured++;
      if (!next_output_ns) next_output_ns = capture_ns + frame_interval;
      else do { next_output_ns += frame_interval; } while (next_output_ns <= capture_ns);
      if (!preview_only) {
        if (!drm_frame) goto done;
        rc = av_buffersrc_add_frame_flags(p.filter_source, drm_frame, AV_BUFFERSRC_FLAG_KEEP_REF);
        av_frame_free(&drm_frame);
        if (rc < 0) { fail_av(error, sizeof(error), "Submit GPU DMA-BUF to VA-API", rc); goto done; }
        if (encode_filtered(&p, error, sizeof(error)) != 0) goto done;
      }
      report_status(&p, "running", false);
    } else p.dropped++;
    tms_kms_capture_close(&capture);
    /* Active capture is vblank-paced by the broker. A privacy pause has no
     * vblank wait; pace requests/output locally instead of busy-spinning. */
    if (capture.response.status == TMS_KMS_SESSION_INACTIVE) {
      const uint64_t now = monotonic_ns();
      if (next_output_ns > now) {
        const uint64_t delay = next_output_ns - now;
        struct timespec timeout = { .tv_sec = (time_t)(delay / 1000000000u),
                                    .tv_nsec = (long)(delay % 1000000000u) };
        if (nanosleep(&timeout, NULL) != 0 && stopping) break;
      }
    }
    rc = tms_kms_session_capture(&session, &capture, error, sizeof(error));
    if (rc < 0) {
      if (stopping) { result = 0; break; }
      goto done;
    }
    if (rc == TMS_KMS_CAPTURE_OK) p.sampled++;
    else capture.response.monotonic_ns = monotonic_ns();
  }
  result = 0;
done:
  if (drm_frame) av_frame_free(&drm_frame);
  tms_gpu_frame_close(&gpu); tms_kms_capture_close(&capture);
  if (result == 0 && p.encoder && p.muxer) {
    rc = av_buffersrc_add_frame_flags(p.filter_source, NULL, 0);
    if (rc < 0 && rc != AVERROR_EOF) {
      fail_av(error, sizeof(error), "Flush VA-API filter graph", rc);
      result = 1;
    } else if (encode_filtered(&p, error, sizeof(error)) != 0 ||
               flush_encoder(&p, error, sizeof(error)) != 0) {
      result = 1;
    }
    rc = av_write_trailer(p.muxer);
    if (rc < 0) {
      fail_av(error, sizeof(error), "Write Matroska trailer", rc);
      result = 1;
    }
  }
  if (result) {
    dprintf(STDERR_FILENO, "TMS KMS media: %s\n",
            error[0] ? error : "failed");
    report_status(&p, "failed", true);
  } else {
    report_status(&p, "stopped", true);
  }
  tms_kms_session_close(&session); tms_kms_gpu_compositor_destroy(compositor);
  tms_preview_socket_close(&p.preview);
  cleanup(&p); avformat_network_deinit(); return result;
}

struct android_media_context {
  struct media_pipeline pipeline;
  struct tms_kms_session kms_session;
  struct tms_kms_gpu_compositor *compositor;
  struct tms_ffmpeg_vaapi_decoder *decoder;
  uint32_t x, y, width, height;
  bool preview_only;
  AVFrame *latest_android;
  uint64_t first_output_ns;
  uint64_t composed_android_generation;
  char error[512];
};

static int compose_android_frame(void *opaque, const AVFrame *decoded) {
  struct android_media_context *context = opaque;
  struct media_pipeline *p = &context->pipeline;
  struct tms_kms_capture capture;
  struct tms_owned_gpu_layer layer;
  struct tms_gpu_frame gpu = {.fd = -1};
  AVFrame *drm_frame = NULL;
  memset(&capture, 0, sizeof(capture));
  for (size_t i = 0; i < TMS_KMS_MAX_FDS; i++) capture.fds[i] = -1;
  const int capture_result = tms_kms_session_capture(&context->kms_session, &capture,
          context->error, sizeof(context->error));
  if (capture_result < 0) return -1;
  if (capture_result == TMS_KMS_CAPTURE_OK) p->sampled++;
  else capture.response.monotonic_ns = monotonic_ns();
  const bool include_android = decoded && capture_result == TMS_KMS_CAPTURE_OK;
  if (include_android) {
    if (context->composed_android_generation == p->android_decoded) p->android_repeated++;
    context->composed_android_generation = p->android_decoded;
  }
  if (include_android && tms_ffmpeg_frame_to_gpu_layer(decoded, p->drm_frames,
          (int32_t)context->x, (int32_t)context->y,
          context->width, context->height, UINT16_MAX, 0, &layer,
          context->error, sizeof(context->error)) != 0) {
    tms_kms_capture_close(&capture);
    return -1;
  }
  const int rendered = render_capture_layers(
      p, context->compositor, &capture, include_android ? &layer.plane : NULL,
      include_android ? layer.fds : NULL, include_android ? layer.fd_count : 0,
      &gpu, context->error, sizeof(context->error));
  if (include_android) tms_ffmpeg_gpu_layer_close(&layer);
  tms_kms_capture_close(&capture);
  if (rendered != 0) return -1;
  (void)send_preview_frame(p, &gpu);
  p->captured++;
  if (!context->preview_only) {
    const uint64_t output_ns = monotonic_ns();
    if (!context->first_output_ns) context->first_output_ns = output_ns;
    const int64_t pts = av_rescale_q((int64_t)(output_ns - context->first_output_ns), (AVRational){1, 1000000000},
                                     p->encoder->time_base);
    drm_frame = tms_ffmpeg_drm_frame_create(&gpu, p->drm_frames, pts,
        context->error, sizeof(context->error));
    if (!drm_frame) {
      tms_gpu_frame_close(&gpu);
      return -1;
    }
    const int rc = av_buffersrc_add_frame_flags(p->filter_source, drm_frame,
                                                AV_BUFFERSRC_FLAG_KEEP_REF);
    av_frame_free(&drm_frame);
    if (rc < 0) {
      fail_av(context->error, sizeof(context->error),
              "Submit Android GPU frame to VA-API", rc);
      tms_gpu_frame_close(&gpu);
      return -1;
    }
    if (encode_filtered(p, context->error, sizeof(context->error)) != 0) {
      tms_gpu_frame_close(&gpu);
      return -1;
    }
  }
  tms_gpu_frame_close(&gpu);
  report_status(p, "running", false);
  return 0;
}

static int remember_android_frame(void *opaque, const AVFrame *decoded) {
  struct android_media_context *context = opaque;
  AVFrame *latest = av_frame_clone(decoded);
  if (!latest) {
    set_error(context->error, sizeof(context->error), "Retain latest Android GPU frame");
    return -1;
  }
  if (context->latest_android &&
      context->pipeline.android_decoded > context->composed_android_generation)
    context->pipeline.dropped++;
  av_frame_free(&context->latest_android);
  context->latest_android = latest;
  context->pipeline.android_decoded++;
  return 0;
}

static int on_scrcpy_event(void *opaque,
                           const struct tms_scrcpy_event *event) {
  struct android_media_context *context = opaque;
  if (event->type == TMS_SCRCPY_SESSION) {
    context->pipeline.source_width = event->width;
    context->pipeline.source_height = event->height;
    return 0;
  }
  if (event->type != TMS_SCRCPY_PACKET) return 0;
  if (event->codec_id != 0x68323634u) {
    set_error(context->error, sizeof(context->error),
              "Android source must use H.264 in the pinned scrcpy protocol");
    return -1;
  }
  if (event->pts_valid && !event->config) {
    const int64_t pts = (int64_t)event->pts_us;
    if (!context->pipeline.source_fps_frames ||
        pts < context->pipeline.source_fps_start_pts) {
      context->pipeline.source_fps_start_pts = pts;
      context->pipeline.source_fps_frames = 1;
    } else {
      context->pipeline.source_fps_frames++;
      const int64_t span = pts - context->pipeline.source_fps_start_pts;
      if (span >= 1000000) {
        context->pipeline.source_fps =
            (double)(context->pipeline.source_fps_frames - 1) * 1000000.0 /
            (double)span;
        context->pipeline.source_fps_start_pts = pts;
        context->pipeline.source_fps_frames = 1;
      }
    }
  }
  const int64_t pts = event->pts_valid ? (int64_t)event->pts_us : AV_NOPTS_VALUE;
  if (tms_ffmpeg_vaapi_decoder_packet(context->decoder, event->data,
          event->size, pts, remember_android_frame, context,
          context->error, sizeof(context->error)) != 0)
    return -1;
  return 0;
}

static int run_android_media(uint64_t display_id, int fps, uint32_t x,
                             uint32_t y, uint32_t width, uint32_t height,
                             bool preview_only) {
  int result = 1, rc;
  struct android_media_context context = {
    .pipeline = {.fps = fps, .status_fd = 3, .preview = {.fd = -1}},
    .kms_session = {.fd = -1},
    .x = x, .y = y, .width = width, .height = height,
    .preview_only = preview_only,
  };
  struct media_pipeline *p = &context.pipeline;
  const char *status_fd = getenv("TMS_MEDIA_STATUS_FD");
  if (status_fd && *status_fd) {
    uint32_t value;
    p->status_fd = parse_u32(status_fd, &value) ? (int)value : -1;
  }
  struct tms_scrcpy_parser *parser = NULL;
  av_log_set_level(AV_LOG_WARNING);
  avformat_network_init();
  if (tms_kms_session_open(&context.kms_session, display_id, context.error,
          sizeof(context.error)) != 0)
    goto done;
  context.compositor = tms_kms_gpu_compositor_create_for_display(
      OUTPUT_WIDTH, OUTPUT_HEIGHT, display_id, context.error,
      sizeof(context.error));
  if (!context.compositor) goto done;
  if (open_overlay_frame_socket(p, context.error, sizeof(context.error)) != 0)
    goto done;
  const char *render_node =
      tms_kms_gpu_compositor_render_node(context.compositor);
  if (!render_node || !*render_node) {
    set_error(context.error, sizeof(context.error),
              "GPU compositor did not identify its AMD/Intel render node");
    goto done;
  }
  rc = av_hwdevice_ctx_create(&p->drm_device, AV_HWDEVICE_TYPE_DRM,
                              render_node, NULL, 0);
  if (rc < 0) {
    fail_av(context.error, sizeof(context.error),
            "Open GPU DRM node for Android composition", rc);
    goto done;
  }
  rc = av_hwdevice_ctx_create(&p->vaapi_device, AV_HWDEVICE_TYPE_VAAPI,
                              render_node, NULL, 0);
  if (rc < 0) {
    fail_av(context.error, sizeof(context.error),
            "Open matching GPU VA-API device for Android composition", rc);
    goto done;
  }
  p->drm_frames = av_hwframe_ctx_alloc(p->drm_device);
  if (!p->drm_frames) {
    set_error(context.error, sizeof(context.error),
              "FFmpeg could not allocate Android DRM PRIME frames");
    goto done;
  }
  AVHWFramesContext *drm = (AVHWFramesContext *)p->drm_frames->data;
  drm->format = AV_PIX_FMT_DRM_PRIME;
  drm->sw_format = AV_PIX_FMT_RGBA;
  drm->width = OUTPUT_WIDTH;
  drm->height = OUTPUT_HEIGHT;
  rc = av_hwframe_ctx_init(p->drm_frames);
  if (rc < 0) {
    fail_av(context.error, sizeof(context.error),
            "Initialize Android DRM PRIME frame context", rc);
    goto done;
  }
  context.decoder = tms_ffmpeg_vaapi_decoder_open(
      render_node, context.error, sizeof(context.error));
  if (!context.decoder) goto done;
  if (!preview_only &&
      (init_filter_graph(p, context.error, sizeof(context.error)) != 0 ||
       init_encoder_and_muxer(p, context.error, sizeof(context.error)) != 0))
    goto done;
  parser = tms_scrcpy_parser_create(on_scrcpy_event, &context,
                                     context.error, sizeof(context.error));
  if (!parser) goto done;
  if (install_stop_signals() != 0) {
    snprintf(context.error, sizeof(context.error),
             "Cannot install stop signal handlers: %s", strerror(errno));
    goto done;
  }
  report_status(p, "running", true);
  uint8_t input[65536];
  struct tms_frame_clock output_clock;
  if (tms_frame_clock_init(&output_clock, (unsigned)fps, monotonic_ns()) != 0) {
    set_error(context.error, sizeof(context.error), "Invalid Android output frame clock");
    goto done;
  }
  while (!stopping) {
    uint64_t now = monotonic_ns();
    if (now >= output_clock.next_ns) {
      if (compose_android_frame(&context, context.latest_android) != 0) goto done;
      /* Bounded latest-frame pacing, never catch up in a burst. It continues
       * checking session privacy even when scrcpy sends no new packets. */
      tms_frame_clock_advance(&output_clock, monotonic_ns());
    }
    now = monotonic_ns();
    const int timeout_ms = tms_frame_clock_wait_ms(&output_clock, now);
    struct pollfd input_poll = { .fd = STDIN_FILENO, .events = POLLIN };
    const int ready = poll(&input_poll, 1, timeout_ms);
    if (ready < 0) {
      if (errno == EINTR) continue;
      snprintf(context.error, sizeof(context.error), "Poll scrcpy input: %s", strerror(errno));
      goto done;
    }
    if (!ready) continue;
    const ssize_t amount = read(STDIN_FILENO, input, sizeof(input));
    if (amount > 0) {
      if (tms_scrcpy_parser_feed(parser, input, (size_t)amount,
              context.error, sizeof(context.error)) != 0)
        goto done;
      continue;
    }
    if (amount == 0) {
      result = 0;
      break;
    }
    if (errno == EINTR && stopping) {
      result = 0;
      break;
    }
    if (errno == EINTR) continue;
    snprintf(context.error, sizeof(context.error),
             "Read scrcpy video input: %s", strerror(errno));
    goto done;
  }
  if (!preview_only && tms_ffmpeg_vaapi_decoder_flush(context.decoder,
          remember_android_frame, &context, context.error,
          sizeof(context.error)) != 0)
    result = 1;
done:
  if (parser) tms_scrcpy_parser_destroy(parser);
  if (result == 0 && p->encoder && p->muxer) {
    rc = av_buffersrc_add_frame_flags(p->filter_source, NULL, 0);
    if ((rc < 0 && rc != AVERROR_EOF) ||
        encode_filtered(p, context.error, sizeof(context.error)) != 0 ||
        flush_encoder(p, context.error, sizeof(context.error)) != 0 ||
        av_write_trailer(p->muxer) < 0) {
      if (!context.error[0])
        set_error(context.error, sizeof(context.error),
                  "Finish Android H.264 stream");
      result = 1;
    }
  }
  if (result != 0) {
    dprintf(STDERR_FILENO, "TMS Android media: %s\n",
            context.error[0] ? context.error : "failed");
    report_status(p, "failed", true);
  } else {
    report_status(p, "stopped", true);
  }
  tms_ffmpeg_vaapi_decoder_close(context.decoder);
  av_frame_free(&context.latest_android);
  tms_kms_session_close(&context.kms_session);
  tms_kms_gpu_compositor_destroy(context.compositor);
  tms_preview_socket_close(&p->preview);
  cleanup(p);
  avformat_network_deinit();
  return result;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--version") == 0) {
    printf("TMS_KMS_MEDIA_PROTOCOL=4 preview=2 ffmpeg_tag=%s ffmpeg_commit=%s libavcodec=%u libavfilter=%u libavformat=%u gpu_abi=%u\n",
        TMS_FFMPEG_BUILD_TAG, TMS_FFMPEG_BUILD_COMMIT,
        avcodec_version() >> 16, avfilter_version() >> 16, avformat_version() >> 16,
        tms_kms_gpu_compositor_abi_version());
    return 0;
  }
  if (argc == 3 && strcmp(argv[1], "--probe-h264-vaapi") == 0) {
    char error[512] = {0};
    struct tms_ffmpeg_vaapi_decoder *decoder =
        tms_ffmpeg_vaapi_decoder_open(argv[2], error, sizeof(error));
    if (!decoder) {
      fprintf(stderr, "TMS FFmpeg VA-API H.264 decoder: %s\n",
              error[0] ? error : "probe failed");
      return 1;
    }
    tms_ffmpeg_vaapi_decoder_close(decoder);
    puts("TMS_FFMPEG_VAAPI_H264_DECODER=ready");
    return 0;
  }
  const bool android_preview = argc == 8 &&
      strcmp(argv[1], "--android-preview") == 0;
  const bool android_run = argc == 8 && strcmp(argv[1], "--android-run") == 0;
  if (android_preview || android_run) {
    uint64_t display_id = 0;
    uint32_t fps = 0, x = 0, y = 0, width = 0, height = 0;
    if (!parse_display_id(argv[2], &display_id) ||
        !parse_u32(argv[3], &fps) || (fps != 30 && fps != 60) ||
        !parse_u32_zero_ok(argv[4], &x) ||
        !parse_u32_zero_ok(argv[5], &y) ||
        !parse_u32(argv[6], &width) || !parse_u32(argv[7], &height) ||
        width > 3840 || height > 2160 || x > 3840 || y > 2160) {
      fprintf(stderr, "invalid Android display, FPS or scene bounds\n");
      return 2;
    }
    return run_android_media(display_id, (int)fps, x, y, width, height,
                             android_preview);
  }
  bool preview_only = argc == 4 && strcmp(argv[1], "--preview") == 0;
  bool run = argc == 4 && strcmp(argv[1], "--run") == 0;
  if (!preview_only && !run) {
    fprintf(stderr, "usage: tms-kms-media (--preview|--run) DISPLAY_ID 30|60\n"
                    "       tms-kms-media (--android-preview|--android-run) DISPLAY_ID 30|60 X Y WIDTH HEIGHT\n"); return 2;
  }
  uint64_t id = 0; uint32_t fps = 0;
  if (!parse_display_id(argv[2], &id) || !parse_u32(argv[3], &fps) || (fps != 30 && fps != 60)) {
    fprintf(stderr, "display ID must be hexadecimal and FPS must be 30 or 60\n"); return 2;
  }
  return run_media(id, (int)fps, preview_only);
}
