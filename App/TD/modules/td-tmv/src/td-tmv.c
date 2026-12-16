/* td-tmv.c — TMV timeline/export models. */
#include "td-tmv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int td_tmv_size_valid(int width, int height) {
  return (width == 1920 && height == 1080) ||
         (width == 1080 && height == 1920);
}

double td_tmv_clip_end(double timeline_start, double source_in,
                       double source_out) {
  return timeline_start + source_out - source_in;
}

double td_tmv_duration(const td_tmv_span *spans, size_t count) {
  double max = 0;
  if (spans == NULL) {
    return 0;
  }
  for (size_t i = 0; i < count; i++) {
    double end = td_tmv_clip_end(spans[i].timeline_start, spans[i].source_in,
                                 spans[i].source_out);
    if (end > max) {
      max = end;
    }
  }
  return max;
}

int td_tmv_clip_timing_valid(double source_in, double source_out,
                             double timeline_start, double source_duration) {
  if (!isfinite(source_in) || !isfinite(source_out) ||
      !isfinite(timeline_start)) {
    return 0;
  }
  if (source_in < 0 || source_out <= source_in || timeline_start < 0) {
    return 0;
  }
  if (source_duration > 0 && source_out > source_duration + 0.05) {
    return 0;
  }
  return 1;
}

static int cmp_span(const void *a, const void *b) {
  const td_tmv_span *aa = a;
  const td_tmv_span *bb = b;
  if (aa->timeline_start < bb->timeline_start) {
    return -1;
  }
  if (aa->timeline_start > bb->timeline_start) {
    return 1;
  }
  return 0;
}

int td_tmv_no_overlap(const td_tmv_span *spans, size_t count) {
  if (count < 2) {
    return 1;
  }
  if (spans == NULL) {
    return 1;
  }
  td_tmv_span *sorted = malloc(count * sizeof(*sorted));
  if (sorted == NULL) {
    return 0;
  }
  memcpy(sorted, spans, count * sizeof(*sorted));
  qsort(sorted, count, sizeof(*sorted), cmp_span);
  int ok = 1;
  for (size_t i = 1; i < count; i++) {
    double prev_end =
        td_tmv_clip_end(sorted[i - 1].timeline_start, sorted[i - 1].source_in,
                        sorted[i - 1].source_out);
    if (sorted[i].timeline_start < prev_end - 0.00001) {
      ok = 0;
      break;
    }
  }
  free(sorted);
  return ok;
}

int td_tmv_clip_attrs_valid(double opacity, double volume, double rotation,
                            double blur, double brightness, double contrast,
                            double saturation, double scale) {
  if (!isfinite(opacity) || opacity < 0 || opacity > 1) {
    return 0;
  }
  if (!isfinite(volume) || volume < 0 || volume > 1.5) {
    return 0;
  }
  if (!isfinite(rotation) || rotation < -36000 || rotation > 36000) {
    return 0;
  }
  if (!isfinite(blur) || blur < 0 || blur > 100) {
    return 0;
  }
  if (!isfinite(brightness) || brightness < -1 || brightness > 1) {
    return 0;
  }
  if (!isfinite(contrast) || contrast < 0 || contrast > 4) {
    return 0;
  }
  if (!isfinite(saturation) || saturation < 0 || saturation > 3) {
    return 0;
  }
  if (!isfinite(scale) || scale < 0.01 || scale > 8) {
    return 0;
  }
  return 1;
}

int td_tmv_text_size_valid(double font_size) {
  return isfinite(font_size) && font_size >= 8 && font_size <= 512;
}

double td_tmv_freeze_seconds(double duration) {
  if (!isfinite(duration) || duration <= 0) {
    duration = 3;
  }
  if (duration < 0.1) {
    duration = 0.1;
  }
  if (duration > 600) {
    duration = 600;
  }
  return duration;
}

double td_tmv_freeze_source_time(double source_time) {
  if (!isfinite(source_time) || source_time <= 0) {
    source_time = 60;
  }
  if (source_time < 60) {
    source_time = 60;
  }
  if (source_time > 600) {
    source_time = 600;
  }
  return source_time;
}

static int push(td_tmv_argv *out, const char *arg) {
  if (out->argc >= TD_TMV_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(arg);
  if (n >= TD_TMV_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], arg, n + 1);
  out->argc++;
  return TD_OK;
}

static int push_num(td_tmv_argv *out, double value) {
  char buf[64];
  int n = snprintf(buf, sizeof(buf), "%g", value);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    return TD_ERR_NOMEM;
  }
  return push(out, buf);
}

int td_tmv_export_args(td_tmv_argv *out, const char *graph, double remain,
                       int fps, const char *device, const char *output) {
  if (out == NULL || graph == NULL || device == NULL || output == NULL) {
    return TD_ERR_INVALID;
  }
  if (!isfinite(remain) || remain < 0 || fps <= 0) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  char hardware_graph[TD_TMV_ARG_MAX];
  int n = snprintf(hardware_graph, sizeof(hardware_graph),
                   "%s;[outv]format=nv12,hwupload[outv_hw]", graph);
  if (n < 0 || (size_t)n >= sizeof(hardware_graph)) {
    return TD_ERR_NOMEM;
  }
  char fps_buf[16];
  n = snprintf(fps_buf, sizeof(fps_buf), "%d", fps);
  if (n < 0 || (size_t)n >= sizeof(fps_buf)) {
    return TD_ERR_NOMEM;
  }
  struct {
    const char *name;
    const char *value; /* NULL means numeric helper */
    double number;
  } seq[] = {
      {"-vaapi_device", device, 0},
      {"-filter_complex", hardware_graph, 0},
      {"-map", "[outv_hw]", 0},
      {"-map", "[aout]", 0},
      {"-c:v", "h264_vaapi", 0},
      {"-rc_mode", "CQP", 0},
      {"-qp", "22", 0},
      {"-r", fps_buf, 0},
      {"-c:a", "aac", 0},
      {"-b:a", "128k", 0},
      {"-movflags", "+faststart", 0},
      {"-t", NULL, remain},
      {"-progress", "pipe:1", 0},
      {"-y", output, 0},
  };
  for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
    int rc = push(out, seq[i].name);
    if (rc != TD_OK) {
      return rc;
    }
    if (seq[i].value != NULL) {
      rc = push(out, seq[i].value);
    } else {
      rc = push_num(out, seq[i].number);
    }
    if (rc != TD_OK) {
      return rc;
    }
  }
  return TD_OK;
}