/* test-tmv-timeline.c — geometry, clip timing, overlap, attrs, freezes. */
#include "test.h"
#include "td-tmv-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *version[] = {"td-tmv", "--version", NULL};
  CHECK_EQ_INT(tmv_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmv 0.1.0") != NULL);

  char *s1[] = {"td-tmv", "--size", "1920", "1080", NULL};
  CHECK_EQ_INT(tmv_run(s1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *s2[] = {"td-tmv", "--size", "1080", "1920", NULL};
  CHECK_EQ_INT(tmv_run(s2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *s3[] = {"td-tmv", "--size", "1280", "720", NULL};
  CHECK_EQ_INT(tmv_run(s3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *e1[] = {"td-tmv", "--clip-end", "0", "0", "5", NULL};
  CHECK_EQ_INT(tmv_run(e1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "end=5\n") != NULL);
  char *e2[] = {"td-tmv", "--clip-end", "10", "2", "7", NULL};
  CHECK_EQ_INT(tmv_run(e2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "end=15\n") != NULL);

  char *d1[] = {"td-tmv", "--duration", "0,0,5;10,0,4;3,1,2", NULL};
  CHECK_EQ_INT(tmv_run(d1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "duration=14\n") != NULL);

  char *t1[] = {"td-tmv", "--clip-timing", "0", "5", "0", "10", NULL};
  CHECK_EQ_INT(tmv_run(t1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_timing[][4] = {
      {"-1", "5", "0", "10"}, {"0", "5", "0", "4"},
      {"0", "5", "-1", "10"}, {"5", "5", "0", "10"}};
  for (size_t i = 0; i < sizeof(bad_timing) / sizeof(bad_timing[0]); i++) {
    char *args[] = {"td-tmv", "--clip-timing", (char *)bad_timing[i][0],
                    (char *)bad_timing[i][1], (char *)bad_timing[i][2],
                    (char *)bad_timing[i][3], NULL};
    CHECK_EQ_INT(tmv_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  char *t2[] = {"td-tmv", "--clip-timing", "0", "5", "0", "0", NULL};
  CHECK_EQ_INT(tmv_run(t2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  char *o1[] = {"td-tmv", "--no-overlap", "0,0,5;5,0,5", NULL};
  CHECK_EQ_INT(tmv_run(o1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *o2[] = {"td-tmv", "--no-overlap", "5,0,5;0,0,5", NULL};
  CHECK_EQ_INT(tmv_run(o2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *o3[] = {"td-tmv", "--no-overlap", "0,0,5;4,0,5", NULL};
  CHECK_EQ_INT(tmv_run(o3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *o4[] = {"td-tmv", "--no-overlap", "0,0,5", NULL};
  CHECK_EQ_INT(tmv_run(o4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  char *a1[] = {"td-tmv", "--clip-attrs", "1", "1", "0", "0",
                "0", "1", "1", "1", NULL};
  CHECK_EQ_INT(tmv_run(a1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_attrs[][8] = {
      {"2", "1", "0", "0", "0", "1", "1", "1"},
      {"1", "1.6", "0", "0", "0", "1", "1", "1"},
      {"1", "1", "40000", "0", "0", "1", "1", "1"},
      {"1", "1", "0", "101", "0", "1", "1", "1"},
      {"1", "1", "0", "0", "1.1", "1", "1", "1"},
      {"1", "1", "0", "0", "0", "5", "1", "1"},
      {"1", "1", "0", "0", "0", "1", "4", "1"},
      {"1", "1", "0", "0", "0", "1", "1", "0.001"},
  };
  for (size_t i = 0; i < sizeof(bad_attrs) / sizeof(bad_attrs[0]); i++) {
    char *args[] = {"td-tmv", "--clip-attrs", (char *)bad_attrs[i][0],
                    (char *)bad_attrs[i][1], (char *)bad_attrs[i][2],
                    (char *)bad_attrs[i][3], (char *)bad_attrs[i][4],
                    (char *)bad_attrs[i][5], (char *)bad_attrs[i][6],
                    (char *)bad_attrs[i][7], NULL};
    CHECK_EQ_INT(tmv_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *ts1[] = {"td-tmv", "--text-size", "8", NULL};
  CHECK_EQ_INT(tmv_run(ts1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *ts2[] = {"td-tmv", "--text-size", "512", NULL};
  CHECK_EQ_INT(tmv_run(ts2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *ts3[] = {"td-tmv", "--text-size", "7", NULL};
  CHECK_EQ_INT(tmv_run(ts3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *ts4[] = {"td-tmv", "--text-size", "513", NULL};
  CHECK_EQ_INT(tmv_run(ts4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *f1[] = {"td-tmv", "--freeze", "0", NULL};
  CHECK_EQ_INT(tmv_run(f1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "seconds=3\n") != NULL);
  char *f2[] = {"td-tmv", "--freeze", "0.05", NULL};
  CHECK_EQ_INT(tmv_run(f2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "seconds=0.1\n") != NULL);
  char *f3[] = {"td-tmv", "--freeze", "1000", NULL};
  CHECK_EQ_INT(tmv_run(f3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "seconds=600\n") != NULL);

  char *h1[] = {"td-tmv", "--freeze-hold", "0", NULL};
  CHECK_EQ_INT(tmv_run(h1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "source=60\n") != NULL);
  char *h2[] = {"td-tmv", "--freeze-hold", "120", NULL};
  CHECK_EQ_INT(tmv_run(h2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "source=120\n") != NULL);
  char *h3[] = {"td-tmv", "--freeze-hold", "1000", NULL};
  CHECK_EQ_INT(tmv_run(h3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "source=600\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmv-timeline: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmv-timeline: ok\n");
  return 0;
}