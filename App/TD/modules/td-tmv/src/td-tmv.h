/* td-tmv.h — TMV (video editor) native core models.
 *
 * Pure ports of the shared project rules (public/model.js) and the FFmpeg
 * export command construction (server.js):
 *   - 1920×1080 / 1080×1920 at 60 FPS
 *   - clip end/duration, timing bounds, same-track overlap
 *   - attribute ranges (opacity/volume/rotation/blur/color/scale/text)
 *   - freeze-frame clamps
 *   - VAAPI export argv
 */
#ifndef TD_TMV_H
#define TD_TMV_H

#include <stddef.h>

#include "td-error.h"

#define TD_TMV_OUTPUT_FPS 60
#define TD_TMV_ARGV_MAX 40
#define TD_TMV_ARG_MAX 512

typedef struct {
  char argv[TD_TMV_ARGV_MAX][TD_TMV_ARG_MAX];
  size_t argc;
} td_tmv_argv;

typedef struct {
  double timeline_start;
  double source_in;
  double source_out;
} td_tmv_span;

/* Output geometry: only 1920×1080 or 1080×1920 is accepted. */
int td_tmv_size_valid(int width, int height);

/* clip end = timelineStart + sourceOut - sourceIn. */
double td_tmv_clip_end(double timeline_start, double source_in,
                       double source_out);

/* Timeline duration = max end over all clips (0 when empty). */
double td_tmv_duration(const td_tmv_span *spans, size_t count);

/* Clip timing bounds: sourceIn >= 0, sourceOut > sourceIn,
 * timelineStart >= 0, and sourceOut <= sourceDuration + 0.05 when
 * sourceDuration > 0. */
int td_tmv_clip_timing_valid(double source_in, double source_out,
                             double timeline_start, double source_duration);

/* 1 when no two spans overlap on the same track (epsilon 1e-5). */
int td_tmv_no_overlap(const td_tmv_span *spans, size_t count);

/* Attribute ranges from model.validate. */
int td_tmv_clip_attrs_valid(double opacity, double volume, double rotation,
                            double blur, double brightness, double contrast,
                            double saturation, double scale);

/* Text overlay font size 8..512. */
int td_tmv_text_size_valid(double font_size);

/* Freeze-frame duration: default 3 s, clamp 0.1..600. */
double td_tmv_freeze_seconds(double duration);

/* Freeze-frame source hold: default 60 s, clamp 60..600. */
double td_tmv_freeze_source_time(double source_time);

/* VAAPI export argv:
 * -vaapi_device DEV -filter_complex GRAPH;[outv]format=nv12,hwupload[outv_hw]
 * -map [outv_hw] -map [aout] -c:v h264_vaapi -rc_mode CQP -qp 22
 * -r FPS -c:a aac -b:a 128k -movflags +faststart -t REMAIN
 * -progress pipe:1 -y OUTPUT */
int td_tmv_export_args(td_tmv_argv *out, const char *graph, double remain,
                       int fps, const char *device, const char *output);

/* Loopback JSON API for the native editor UI. Exposes the timeline rules
 * above; it does not encode, because this image has no FFmpeg. Returns the
 * listening fd, or -1; `*bound` receives the ephemeral port. */
int td_tmv_http_open(unsigned port, unsigned *bound);
/* Serve until SIGINT/SIGTERM. */
int td_tmv_http_run(int listen_fd);

#endif /* TD_TMV_H */