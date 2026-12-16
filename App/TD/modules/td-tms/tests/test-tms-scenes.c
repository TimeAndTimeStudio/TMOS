/* test-tms-scenes.c — phone/scrcpy/overlay/recording models. */
#include "test.h"
#include "td-tms-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *p1[] = {"td-tms", "--phone",
                "serial=EMU-1,bitrate=60000000,x=10,y=20,width=360,"
                "height=640", NULL};
  CHECK_EQ_INT(tms_run(p1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "serial=EMU-1\n") != NULL);
  CHECK(strstr(out, "bitrate=50000000\n") != NULL);
  CHECK(strstr(out, "x=10 y=20 width=360 height=640\n") != NULL);

  char *p2[] = {"td-tms", "--phone", "serial=bad serial", NULL};
  CHECK_EQ_INT(tms_run(p2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *p3[] = {"td-tms", "--phone", "width=10", NULL};
  CHECK_EQ_INT(tms_run(p3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *s1[] = {"td-tms", "--scrcpy-args", "EMU-1",
                "/data/local/tmp/scrcpy-server", "1234", "50000000", "30",
                "5.0.1", NULL};
  CHECK_EQ_INT(tms_run(s1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "arg0=-s\n") != NULL);
  CHECK(strstr(out, "arg1=EMU-1\n") != NULL);
  CHECK(strstr(out, "arg2=shell\n") != NULL);
  CHECK(strstr(out, "CLASSPATH=/data/local/tmp/scrcpy-server\n") != NULL);
  CHECK(strstr(out, "com.genymobile.scrcpy.Server\n") != NULL);
  CHECK(strstr(out, "5.0.1\n") != NULL);
  CHECK(strstr(out, "scid=1234\n") != NULL);
  CHECK(strstr(out, "video_bit_rate=50000000\n") != NULL);
  CHECK(strstr(out, "max_fps=30\n") != NULL);
  CHECK(strstr(out, "video_codec_options=i-frame-interval=1\n") != NULL);

  char *s2[] = {"td-tms", "--scrcpy-args", "EMU", "/r", "1", "50000000", "45",
                "5.0.1", NULL};
  CHECK_EQ_INT(tms_run(s2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *o1[] = {"td-tms", "--overlay", "name=Chat,url=https://example.com/live,"
                                         "enabled=1", NULL};
  CHECK_EQ_INT(tms_run(o1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  char *o2[] = {"td-tms", "--overlay", "enabled=1", NULL};
  CHECK_EQ_INT(tms_run(o2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *o3[] = {"td-tms", "--overlay", "url=ftp://example.com,enabled=1",
                NULL};
  CHECK_EQ_INT(tms_run(o3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *o4[] = {"td-tms", "--overlay",
                "url=https://user:pass@example.com,enabled=1", NULL};
  CHECK_EQ_INT(tms_run(o4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *o5[] = {"td-tms", "--overlay",
                "url=https://example.com,enabled=1,crop_left=0.6,"
                "crop_right=0.5", NULL};
  CHECK_EQ_INT(tms_run(o5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *o6[] = {"td-tms", "--overlay", "opacity=200", NULL};
  CHECK_EQ_INT(tms_run(o6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *rec1[] = {"td-tms", "--recording", "h264", "1920", "1080", "60", "5.0",
                  "1", "1", "1", NULL};
  CHECK_EQ_INT(tms_run(rec1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_rec[][8] = {
      {"hevc", "1920", "1080", "60", "5", "1", "1", "1"},
      {"h264", "1280", "720", "60", "5", "1", "1", "1"},
      {"h264", "1920", "1080", "59.5", "5", "1", "1", "1"},
      {"h264", "1920", "1080", "60", "0.1", "1", "1", "1"},
      {"h264", "1920", "1080", "60", "5", "1", "0", "1"},
      {"h264", "1920", "1080", "60", "5", "0", "1", "1"},
  };
  for (size_t i = 0; i < sizeof(bad_rec) / sizeof(bad_rec[0]); i++) {
    char *args[] = {"td-tms", "--recording", (char *)bad_rec[i][0],
                    (char *)bad_rec[i][1], (char *)bad_rec[i][2],
                    (char *)bad_rec[i][3], (char *)bad_rec[i][4],
                    (char *)bad_rec[i][5], (char *)bad_rec[i][6],
                    (char *)bad_rec[i][7], NULL};
    CHECK_EQ_INT(tms_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-tms-scenes: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tms-scenes: ok\n");
  return 0;
}