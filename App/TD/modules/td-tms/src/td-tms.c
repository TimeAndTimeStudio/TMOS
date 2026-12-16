/* td-tms.c — TMS stream/recording command + validation models. */
#include "td-tms.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int push(td_tms_argv *out, const char *arg) {
  if (out->argc >= TD_TMS_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(arg);
  if (n >= TD_TMS_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], arg, n + 1);
  out->argc++;
  return TD_OK;
}

static int push_int(td_tms_argv *out, int value) {
  char buf[32];
  int n = snprintf(buf, sizeof(buf), "%d", value);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    return TD_ERR_NOMEM;
  }
  return push(out, buf);
}

static int push_size(td_tms_argv *out, int width, int height) {
  char buf[64];
  int n = snprintf(buf, sizeof(buf), "%dx%d", width, height);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    return TD_ERR_NOMEM;
  }
  return push(out, buf);
}

static int push_pair(td_tms_argv *out, const char *flag, const char *value) {
  int rc = push(out, flag);
  if (rc == TD_OK) {
    rc = push(out, value);
  }
  return rc;
}

static int push_pair_int(td_tms_argv *out, const char *flag, int value) {
  int rc = push(out, flag);
  if (rc == TD_OK) {
    rc = push_int(out, value);
  }
  return rc;
}

int td_tms_rtmp_normalize(const char *value, char *out, size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  out[0] = '\0';
  if (value == NULL) {
    return TD_OK;
  }
  const char *p = value;
  while (*p != '\0' && isspace((unsigned char)*p)) {
    p++;
  }
  size_t n = strlen(p);
  while (n > 0 && isspace((unsigned char)p[n - 1])) {
    n--;
  }
  if (n == 0) {
    return TD_OK;
  }
  if (n >= cap) {
    return TD_ERR_NOMEM;
  }
  int rtmp = n > 7 && strncmp(p, "rtmp://", 7) == 0;
  int rtmps = n > 8 && strncmp(p, "rtmps://", 8) == 0;
  if (!rtmp && !rtmps) {
    return TD_ERR_INVALID;
  }
  const char *host = p + (rtmp ? 7 : 8);
  const char *end = host;
  while (*end != '\0' && *end != '/' && *end != '?' && *end != '#') {
    end++;
  }
  if (end == host) {
    return TD_ERR_INVALID;
  }
  for (const char *q = host; q < end; q++) {
    if (isspace((unsigned char)*q) || *q == '@') {
      return TD_ERR_INVALID;
    }
  }
  memcpy(out, p, n);
  out[n] = '\0';
  return TD_OK;
}

int td_tms_vaapi_device_valid(const char *device) {
  if (device == NULL || strncmp(device, "/dev/dri/renderD", 16) != 0) {
    return 0;
  }
  const char *p = device + 16;
  if (*p == '\0') {
    return 0;
  }
  for (; *p != '\0'; p++) {
    if (!isdigit((unsigned char)*p)) {
      return 0;
    }
  }
  return 1;
}

int td_tms_stream_config_valid(const char *encoder, int width, int height,
                               int fps, int bitrate_kbps) {
  return encoder != NULL && strcmp(encoder, "h264_vaapi") == 0 && width > 0 &&
         height > 0 && (fps == 30 || fps == 60) &&
         bitrate_kbps == TD_TMS_STREAM_BITRATE_KBPS;
}

int td_tms_capture_args(td_tms_argv *out, int width, int height, int fps,
                        int bitrate_kbps, const char *device,
                        const char *rtmp_url, int audio) {
  if (out == NULL || device == NULL || rtmp_url == NULL ||
      rtmp_url[0] == '\0' || !td_tms_vaapi_device_valid(device) ||
      !td_tms_stream_config_valid("h264_vaapi", width, height, fps,
                                  bitrate_kbps)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc;
  const char *const head[] = {"-hide_banner", "-loglevel", "warning",
                              "-nostdin",     "-nostats"};
  for (size_t i = 0; i < sizeof(head) / sizeof(head[0]); i++) {
    rc = push(out, head[i]);
    if (rc != TD_OK) {
      return rc;
    }
  }
  rc = push_pair(out, "-vaapi_device", device);
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "rawvideo");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-pixel_format", "rgba");
  }
  if (rc == TD_OK) {
    rc = push(out, "-video_size");
  }
  if (rc == TD_OK) {
    rc = push_size(out, width, height);
  }
  if (rc == TD_OK) {
    rc = push_pair_int(out, "-framerate", fps);
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-thread_queue_size", "512");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-f", "s16le");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-thread_queue_size", "512");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:3");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-map", "0:v:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-map", "1:a:0");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-c:v", "h264_vaapi");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-rc_mode", "CBR");
  }
  if (rc == TD_OK) {
    rc = push_pair_int(out, "-r", fps);
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-b:v", "4500k");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-maxrate", "4500k");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-bufsize", "9000k");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-stats_enc_post:v", "pipe:2");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-stats_enc_post_fmt:v", "TMS_VIDEO_BYTES={size}");
  }
  if (rc == TD_OK) {
    rc = push_pair_int(out, "-g", fps * 2);
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-bf", "0");
  }
  if (rc == TD_OK) {
    char vf[128];
    int n = snprintf(vf, sizeof(vf), "scale=%d:%d,format=nv12,hwupload",
                     width, height);
    if (n < 0 || (size_t)n >= sizeof(vf)) {
      return TD_ERR_NOMEM;
    }
    rc = push_pair(out, "-vf", vf);
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-af",
                   "alimiter=limit=0.95:level=false:latency=true");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-c:a", "aac");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-b:a", "128k");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-flvflags", "no_duration_filesize");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "flv");
  }
  if (rc == TD_OK) {
    rc = push(out, rtmp_url);
  }
  return rc;
}

int td_tms_publisher_args(td_tms_argv *out, const char *rtmp_url, int audio) {
  if (out == NULL || rtmp_url == NULL || rtmp_url[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char normalized[TD_TMS_ARG_MAX];
  if (td_tms_rtmp_normalize(rtmp_url, normalized, sizeof(normalized)) !=
      TD_OK) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc;
  const char *const head[] = {"-hide_banner", "-loglevel", "warning",
                              "-nostdin",     "-nostats"};
  for (size_t i = 0; i < sizeof(head) / sizeof(head[0]); i++) {
    rc = push(out, head[i]);
    if (rc != TD_OK) {
      return rc;
    }
  }
  rc = push_pair(out, "-thread_queue_size", "32");
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "matroska");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-f", "s16le");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-thread_queue_size", "512");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:3");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-map", "0:v:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-map", "1:a:0");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-c:v", "copy");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-af",
                   "alimiter=limit=0.95:level=false:latency=true");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-c:a", "aac");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-b:a", "128k");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-flvflags", "no_duration_filesize");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "flv");
  }
  if (rc == TD_OK) {
    rc = push(out, normalized);
  }
  return rc;
}

int td_tms_recorder_args(td_tms_argv *out, const char *output, int audio) {
  if (out == NULL || output == NULL || output[0] == '\0') {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc;
  const char *const head[] = {"-hide_banner", "-loglevel", "warning",
                              "-nostdin",     "-nostats"};
  for (size_t i = 0; i < sizeof(head) / sizeof(head[0]); i++) {
    rc = push(out, head[i]);
    if (rc != TD_OK) {
      return rc;
    }
  }
  rc = push_pair(out, "-thread_queue_size", "32");
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "matroska");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-f", "s16le");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-thread_queue_size", "512");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-i", "pipe:3");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-map", "0:v:0");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-map", "1:a:0");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-c:v", "copy");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-c:a", "aac");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-b:a", "128k");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ar", "48000");
  }
  if (audio && rc == TD_OK) {
    rc = push_pair(out, "-ac", "1");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "matroska");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-y", output);
  }
  return rc;
}

int td_tms_remux_args(td_tms_argv *out, const char *input,
                      const char *output) {
  if (out == NULL || input == NULL || input[0] == '\0' || output == NULL ||
      output[0] == '\0') {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc;
  const char *const seq[][2] = {
      {"-hide_banner", NULL}, {"-loglevel", "warning"}, {"-nostdin", NULL},
      {"-nostats", NULL},     {"-i", input},           {"-map", "0"},
      {"-c", "copy"},         {"-movflags", "+faststart"}, {"-f", "mp4"},
      {"-y", output}};
  for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
    rc = push(out, seq[i][0]);
    if (rc != TD_OK) {
      return rc;
    }
    if (seq[i][1] != NULL) {
      rc = push(out, seq[i][1]);
      if (rc != TD_OK) {
        return rc;
      }
    }
  }
  return TD_OK;
}

int td_tms_transcode_args(td_tms_argv *out, const char *input,
                          const char *output, const char *device) {
  if (out == NULL || input == NULL || input[0] == '\0' || output == NULL ||
      output[0] == '\0' || device == NULL ||
      strncmp(device, "/dev/dri/", 9) != 0) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc;
  const char *const head[] = {"-hide_banner", "-loglevel", "warning",
                              "-nostdin",     "-nostats"};
  for (size_t i = 0; i < sizeof(head) / sizeof(head[0]); i++) {
    rc = push(out, head[i]);
    if (rc != TD_OK) {
      return rc;
    }
  }
  rc = push_pair(out, "-vaapi_device", device);
  if (rc == TD_OK) {
    rc = push_pair(out, "-i", input);
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-map", "0:v:0");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-map", "0:a?");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-vf",
                   "fps=60,scale=1920:1080:force_original_aspect_ratio="
                   "decrease,pad=1920:1080:(ow-iw)/2:(oh-ih)/2,setsar=1,"
                   "format=nv12,hwupload");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-c:v", "h264_vaapi");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-rc_mode", "CQP");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-qp", "22");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-r", "60");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-fps_mode", "cfr");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-c:a", "aac");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-b:a", "128k");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-movflags", "+faststart");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-f", "mp4");
  }
  if (rc == TD_OK) {
    rc = push_pair(out, "-y", output);
  }
  return rc;
}

void td_tms_phone_defaults(td_tms_phone *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->bitrate = TD_TMS_SCRCPY_MAX_BITRATE;
  out->x = 20;
  out->y = 20;
  out->width = 360;
  out->height = 640;
}

int td_tms_phone_normalize(td_tms_phone *phone) {
  if (phone == NULL) {
    return TD_ERR_INVALID;
  }
  if (phone->bitrate > TD_TMS_SCRCPY_MAX_BITRATE) {
    phone->bitrate = TD_TMS_SCRCPY_MAX_BITRATE;
  }
  size_t slen = strlen(phone->serial);
  if (slen > 256) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < slen; i++) {
    unsigned char c = (unsigned char)phone->serial[i];
    if (isspace(c) || c < 0x20) {
      return TD_ERR_INVALID;
    }
  }
  if (phone->bitrate < 1 || phone->bitrate > TD_TMS_SCRCPY_MAX_BITRATE) {
    return TD_ERR_INVALID;
  }
  if (phone->x < 0 || phone->x > 3840 || phone->y < 0 || phone->y > 2160) {
    return TD_ERR_INVALID;
  }
  if (phone->width < 32 || phone->width > 3840 || phone->height < 32 ||
      phone->height > 2160) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_tms_scrcpy_args(td_tms_argv *out, const char *serial,
                       const char *remote, const char *scid, int bitrate,
                       int fps, const char *version) {
  if (out == NULL || serial == NULL || remote == NULL || scid == NULL ||
      version == NULL || (fps != 30 && fps != 60) || bitrate < 1 ||
      bitrate > TD_TMS_SCRCPY_MAX_BITRATE) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = push_pair(out, "-s", serial);
  if (rc == TD_OK) {
    rc = push(out, "shell");
  }
  char buf[TD_TMS_ARG_MAX];
  int n = snprintf(buf, sizeof(buf), "CLASSPATH=%s", remote);
  if (rc == TD_OK && (n < 0 || (size_t)n >= sizeof(buf))) {
    rc = TD_ERR_NOMEM;
  }
  if (rc == TD_OK) {
    rc = push(out, buf);
  }
  const char *const fixed[] = {"app_process", "/", "com.genymobile.scrcpy.Server"};
  for (size_t i = 0; rc == TD_OK && i < sizeof(fixed) / sizeof(fixed[0]); i++) {
    rc = push(out, fixed[i]);
  }
  if (rc == TD_OK) {
    rc = push(out, version);
  }
  n = snprintf(buf, sizeof(buf), "scid=%s", scid);
  if (rc == TD_OK && (n < 0 || (size_t)n >= sizeof(buf))) {
    rc = TD_ERR_NOMEM;
  }
  if (rc == TD_OK) {
    rc = push(out, buf);
  }
  const char *const options[] = {
      "log_level=info", "tunnel_forward=true", "audio=false", "control=false",
      "clipboard_autosync=false", "power_on=false", "cleanup=true",
      "video_codec=h264"};
  for (size_t i = 0; rc == TD_OK && i < sizeof(options) / sizeof(options[0]);
       i++) {
    rc = push(out, options[i]);
  }
  n = snprintf(buf, sizeof(buf), "video_bit_rate=%d", bitrate);
  if (rc == TD_OK && (n < 0 || (size_t)n >= sizeof(buf))) {
    rc = TD_ERR_NOMEM;
  }
  if (rc == TD_OK) {
    rc = push(out, buf);
  }
  n = snprintf(buf, sizeof(buf), "max_fps=%d", fps);
  if (rc == TD_OK && (n < 0 || (size_t)n >= sizeof(buf))) {
    rc = TD_ERR_NOMEM;
  }
  if (rc == TD_OK) {
    rc = push(out, buf);
  }
  if (rc == TD_OK) {
    rc = push(out, "video_codec_options=i-frame-interval=1");
  }
  return rc;
}

void td_tms_overlay_defaults(td_tms_overlay *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->x = 20;
  out->y = 20;
  out->width = 640;
  out->height = 360;
  out->original_width = 640;
  out->original_height = 360;
  out->opacity = 100;
  out->viewport_width = 640;
  out->viewport_height = 360;
}

static int overlay_url_valid(const char *url) {
  size_t n = strlen(url);
  int http = n > 7 && strncmp(url, "http://", 7) == 0;
  int https = n > 8 && strncmp(url, "https://", 8) == 0;
  if (!http && !https) {
    return 0;
  }
  const char *host = url + (http ? 7 : 8);
  const char *end = host;
  while (*end != '\0' && *end != '/' && *end != '?' && *end != '#') {
    end++;
  }
  if (end == host) {
    return 0;
  }
  for (const char *p = url; *p != '\0'; p++) {
    if (isspace((unsigned char)*p) || (unsigned char)*p < 0x20) {
      return 0;
    }
    if (*p == '@' && p >= host && p < end) {
      return 0; /* embedded credentials */
    }
  }
  return 1;
}

int td_tms_overlay_valid(const td_tms_overlay *o) {
  if (o == NULL) {
    return 0;
  }
  if (strlen(o->name) > 100 || strlen(o->url) > 4096) {
    return 0;
  }
  if (o->url[0] != '\0' && !overlay_url_valid(o->url)) {
    return 0;
  }
  if (o->enabled && o->url[0] == '\0') {
    return 0;
  }
  if (o->x < -3840 || o->x > 3840 || o->y < -2160 || o->y > 2160) {
    return 0;
  }
  if (o->width < 16 || o->width > 1920 || o->height < 16 ||
      o->height > 1080) {
    return 0;
  }
  if (o->original_width < 16 || o->original_width > 1920 ||
      o->original_height < 16 || o->original_height > 1080) {
    return 0;
  }
  if (o->opacity < 0 || o->opacity > 100 || o->viewport_width < 16 ||
      o->viewport_width > 1920 || o->viewport_height < 16 ||
      o->viewport_height > 1080) {
    return 0;
  }
  const double crops[4] = {o->crop_left, o->crop_top, o->crop_right,
                           o->crop_bottom};
  for (int i = 0; i < 4; i++) {
    if (!isfinite(crops[i]) || crops[i] < 0 || crops[i] >= 1) {
      return 0;
    }
  }
  if (o->crop_left + o->crop_right >= 1 ||
      o->crop_top + o->crop_bottom >= 1) {
    return 0;
  }
  if (o->x + o->crop_left * o->width < -0.5 ||
      o->y + o->crop_top * o->height < -0.5) {
    return 0;
  }
  return 1;
}

int td_tms_recording_valid(const char *codec, int width, int height,
                           double fps, double duration, int has_video,
                           int has_audio, int audio_required) {
  if (!has_video || codec == NULL || strcmp(codec, "h264") != 0) {
    return 0;
  }
  if (width != 1920 || height != 1080) {
    return 0;
  }
  if (!isfinite(fps) || fabs(fps - 60.0) > 1e-6) {
    return 0;
  }
  if (!(duration > 0.2)) {
    return 0;
  }
  if (audio_required && !has_audio) {
    return 0;
  }
  return 1;
}