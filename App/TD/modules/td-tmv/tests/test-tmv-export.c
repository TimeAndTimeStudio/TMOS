/* test-tmv-export.c — VAAPI export argv. */
#include "test.h"
#include "td-tmv-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *args[] = {"td-tmv", "--export-args", "G", "12.5", "60",
                  "/dev/dri/renderD128", "/tmp/out.mp4", NULL};
  CHECK_EQ_INT(tmv_run(args, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "argv=28\n") != NULL);
  CHECK(strstr(out, "arg0=-vaapi_device\n") != NULL);
  CHECK(strstr(out, "arg1=/dev/dri/renderD128\n") != NULL);
  CHECK(strstr(out, "arg2=-filter_complex\n") != NULL);
  CHECK(strstr(out,
               "arg3=G;[outv]format=nv12,hwupload[outv_hw]\n") != NULL);
  CHECK(strstr(out, "arg4=-map\n") != NULL);
  CHECK(strstr(out, "arg5=[outv_hw]\n") != NULL);
  CHECK(strstr(out, "arg7=[aout]\n") != NULL);
  CHECK(strstr(out, "arg9=h264_vaapi\n") != NULL);
  CHECK(strstr(out, "arg11=CQP\n") != NULL);
  CHECK(strstr(out, "arg13=22\n") != NULL);
  CHECK(strstr(out, "arg15=60\n") != NULL);
  CHECK(strstr(out, "arg19=128k\n") != NULL);
  CHECK(strstr(out, "arg21=+faststart\n") != NULL);
  CHECK(strstr(out, "arg23=12.5\n") != NULL);
  CHECK(strstr(out, "arg25=pipe:1\n") != NULL);
  CHECK(strstr(out, "arg27=/tmp/out.mp4\n") != NULL);

  char *bad_remain[] = {"td-tmv", "--export-args", "G", "-1", "60",
                        "/dev/dri/renderD128", "/tmp/out.mp4", NULL};
  CHECK_EQ_INT(tmv_run(bad_remain, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *bad_fps[] = {"td-tmv", "--export-args", "G", "1", "0",
                     "/dev/dri/renderD128", "/tmp/out.mp4", NULL};
  CHECK_EQ_INT(tmv_run(bad_fps, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmv-export: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmv-export: ok\n");
  return 0;
}