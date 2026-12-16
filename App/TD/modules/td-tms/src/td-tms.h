/* td-tms.h — TMS (stream studio) native core models.
 *
 * Pure ports of the capture/publish/record/scrcpy/overlay rules and FFmpeg
 * command construction. No processes or sockets are touched here.
 */
#ifndef TD_TMS_H
#define TD_TMS_H

#include <stddef.h>

#include "td-error.h"

#define TD_TMS_ARGV_MAX 96
#define TD_TMS_ARG_MAX 512
#define TD_TMS_STREAM_FPS_MIN 30
#define TD_TMS_STREAM_BITRATE_KBPS 4500
#define TD_TMS_SCRCPY_MAX_BITRATE 50000000

typedef struct {
  char argv[TD_TMS_ARGV_MAX][TD_TMS_ARG_MAX];
  size_t argc;
} td_tms_argv;

/* RTMP URL: trim; empty -> out "" (unset) with TD_OK; only rtmp:// or
 * rtmps:// with a non-empty host is accepted. */
int td_tms_rtmp_normalize(const char *value, char *out, size_t cap);

/* /dev/dri/renderD<digits>. */
int td_tms_vaapi_device_valid(const char *device);

/* encoder == "h264_vaapi", positive width/height, fps 30|60, and the locked
 * 4500 kbps bitrate. */
int td_tms_stream_config_valid(const char *encoder, int width, int height,
                               int fps, int bitrate_kbps);

/* Raw RGBA stdin + s16le fd 3 -> h264_vaapi/AAC -> FLV. */
int td_tms_capture_args(td_tms_argv *out, int width, int height, int fps,
                        int bitrate_kbps, const char *device,
                        const char *rtmp_url, int audio);
/* Encoded Matroska stdin + s16le fd 3 -> copy video/AAC -> FLV. */
int td_tms_publisher_args(td_tms_argv *out, const char *rtmp_url, int audio);
/* Matroska stdin -> Matroska file (copy video, AAC audio). */
int td_tms_recorder_args(td_tms_argv *out, const char *output, int audio);
int td_tms_remux_args(td_tms_argv *out, const char *input, const char *output);
int td_tms_transcode_args(td_tms_argv *out, const char *input,
                          const char *output, const char *device);

/* Android scene settings (scrcpy 5.x framed protocol). */
typedef struct {
  char serial[257];
  int bitrate;
  int x;
  int y;
  int width;
  int height;
} td_tms_phone;

void td_tms_phone_defaults(td_tms_phone *out);
/* Clamp bitrate above the ceiling to 50 Mbps, then validate serial (no
 * whitespace/control, <=256) and integer ranges. */
int td_tms_phone_normalize(td_tms_phone *phone);
int td_tms_scrcpy_args(td_tms_argv *out, const char *serial,
                       const char *remote, const char *scid, int bitrate,
                       int fps, const char *version);

/* Overlay layer defaults/validation (name/url/geometry/crop). */
typedef struct {
  char name[101];
  char url[4097];
  int enabled;
  int x;
  int y;
  int width;
  int height;
  int original_width;
  int original_height;
  int opacity;
  int viewport_width;
  int viewport_height;
  double crop_left;
  double crop_top;
  double crop_right;
  double crop_bottom;
} td_tms_overlay;

void td_tms_overlay_defaults(td_tms_overlay *out);
int td_tms_overlay_valid(const td_tms_overlay *overlay);

/* Probe validation: video stream, h264, 1920×1080, 60 fps, >0.2 s, and audio
 * when required. */
int td_tms_recording_valid(const char *codec, int width, int height,
                           double fps, double duration, int has_video,
                           int has_audio, int audio_required);

/* Loopback JSON API for the native studio UI. It normalises/validates the
 * settings above and returns the ffmpeg/scrcpy argv a job *would* run; it never
 * spawns a process, because this image ships neither binary. Returns the
 * listening fd, or -1; `*bound` receives the ephemeral port. */
int td_tms_http_open(unsigned port, unsigned *bound);
/* Serve until SIGINT/SIGTERM. */
int td_tms_http_run(int listen_fd);

#endif /* TD_TMS_H */