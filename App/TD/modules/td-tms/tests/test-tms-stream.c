/* test-tms-stream.c — RTMP/VAAPI/config + capture/publish/record/transcode args. */
#include "test.h"
#include "td-tms-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *version[] = {"td-tms", "--version", NULL};
  CHECK_EQ_INT(tms_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tms 0.1.0") != NULL);

  char *r1[] = {"td-tms", "--rtmp", "  rtmp://a/live/key  ", NULL};
  CHECK_EQ_INT(tms_run(r1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "rtmp=rtmp://a/live/key\n") != NULL);
  char *r2[] = {"td-tms", "--rtmp", "", NULL};
  CHECK_EQ_INT(tms_run(r2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "rtmp=unset\n") != NULL);
  char *r3[] = {"td-tms", "--rtmp", "http://x/y", NULL};
  CHECK_EQ_INT(tms_run(r3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *r4[] = {"td-tms", "--rtmp", "rtmp://", NULL};
  CHECK_EQ_INT(tms_run(r4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *v1[] = {"td-tms", "--vaapi", "/dev/dri/renderD128", NULL};
  CHECK_EQ_INT(tms_run(v1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *v2[] = {"td-tms", "--vaapi", "/dev/dri/card0", NULL};
  CHECK_EQ_INT(tms_run(v2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *v3[] = {"td-tms", "--vaapi", "/dev/dri/renderD128x", NULL};
  CHECK_EQ_INT(tms_run(v3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *c1[] = {"td-tms", "--stream-config", "h264_vaapi", "1920", "1080",
                "60", "4500", NULL};
  CHECK_EQ_INT(tms_run(c1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *c2[] = {"td-tms", "--stream-config", "h264_vaapi", "1920", "1080",
                "45", "4500", NULL};
  CHECK_EQ_INT(tms_run(c2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *c3[] = {"td-tms", "--stream-config", "h264_vaapi", "1920", "1080",
                "60", "4000", NULL};
  CHECK_EQ_INT(tms_run(c3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *c4[] = {"td-tms", "--stream-config", "libx264", "1920", "1080",
                "60", "4500", NULL};
  CHECK_EQ_INT(tms_run(c4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *cap[] = {"td-tms", "--capture-args", "1920", "1080", "60", "4500",
                 "/dev/dri/renderD128", "rtmp://a/live", "1", NULL};
  CHECK_EQ_INT(tms_run(cap, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "arg0=-hide_banner\n") != NULL);
  CHECK(strstr(out, "arg1=-loglevel\n") != NULL);
  CHECK(strstr(out, "-vaapi_device\n") != NULL);
  CHECK(strstr(out, "/dev/dri/renderD128\n") != NULL);
  CHECK(strstr(out, "-video_size\n") != NULL);
  CHECK(strstr(out, "1920x1080\n") != NULL);
  CHECK(strstr(out, "-framerate\n") != NULL);
  CHECK(strstr(out, "pipe:3\n") != NULL);
  CHECK(strstr(out, "h264_vaapi\n") != NULL);
  CHECK(strstr(out, "4500k\n") != NULL);
  CHECK(strstr(out, "9000k\n") != NULL);
  CHECK(strstr(out, "TMS_VIDEO_BYTES={size}\n") != NULL);
  CHECK(strstr(out, "scale=1920:1080,format=nv12,hwupload\n") != NULL);
  CHECK(strstr(out, "alimiter=limit=0.95:level=false:latency=true\n") != NULL);
  CHECK(strstr(out, "rtmp://a/live\n") != NULL);

  char *cap_noaudio[] = {"td-tms", "--capture-args", "1280", "720", "30",
                         "4500", "/dev/dri/renderD2", "rtmps://b/x", "0",
                         NULL};
  CHECK_EQ_INT(tms_run(cap_noaudio, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "pipe:3") == NULL);
  CHECK(strstr(out, "scale=1280:720,format=nv12,hwupload\n") != NULL);
  CHECK(strstr(out, "rtmps://b/x\n") != NULL);

  char *pub[] = {"td-tms", "--publisher-args", "rtmp://a/live", "1", NULL};
  CHECK_EQ_INT(tms_run(pub, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "matroska\n") != NULL);
  CHECK(strstr(out, "arg0=-hide_banner\n") != NULL);
  CHECK(strstr(out, "-c:v\n") != NULL);
  CHECK(strstr(out, "copy\n") != NULL);
  CHECK(strstr(out, "no_duration_filesize\n") != NULL);
  CHECK(strstr(out, "rtmp://a/live\n") != NULL);

  char *rec[] = {"td-tms", "--recorder-args", "/tmp/out.mkv", "0", NULL};
  CHECK_EQ_INT(tms_run(rec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "pipe:3") == NULL);
  CHECK(strstr(out, "-y\n") != NULL);
  CHECK(strstr(out, "/tmp/out.mkv\n") != NULL);

  char *remux[] = {"td-tms", "--remux-args", "/tmp/in.mkv", "/tmp/out.mp4",
                   NULL};
  CHECK_EQ_INT(tms_run(remux, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "in.mkv\n") != NULL);
  CHECK(strstr(out, "+faststart\n") != NULL);
  CHECK(strstr(out, "mp4\n") != NULL);
  CHECK(strstr(out, "out.mp4\n") != NULL);

  char *tc[] = {"td-tms", "--transcode-args", "/tmp/in.mkv", "/tmp/out.mp4",
                "/dev/dri/renderD128", NULL};
  CHECK_EQ_INT(tms_run(tc, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "h264_vaapi\n") != NULL);
  CHECK(strstr(out, "fps=60,scale=1920:1080") != NULL);
  CHECK(strstr(out, "CQP\n") != NULL);

  char *tc_bad[] = {"td-tms", "--transcode-args", "/tmp/in", "/tmp/out",
                    "gpu0", NULL};
  CHECK_EQ_INT(tms_run(tc_bad, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tms-stream: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tms-stream: ok\n");
  return 0;
}