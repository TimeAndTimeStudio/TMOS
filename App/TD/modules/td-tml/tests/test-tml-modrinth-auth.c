/* test-tml-modrinth-auth.c — Java runtimes, Modrinth refs, device flow. */
#include "test.h"
#include "td-tml-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *j1[] = {"td-tml", "--java-name", "java-runtime-gamma", NULL};
  CHECK_EQ_INT(tml_run(j1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *j2[] = {"td-tml", "--java-name", "Java", NULL};
  CHECK_EQ_INT(tml_run(j2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *j3[] = {"td-tml", "--java-name", ".x", NULL};
  CHECK_EQ_INT(tml_run(j3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *m1[] = {"td-tml", "--java-major", "17.0.9", NULL};
  CHECK_EQ_INT(tml_run(m1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "major=17\n") != NULL);
  char *m2[] = {"td-tml", "--java-major", "java", NULL};
  CHECK_EQ_INT(tml_run(m2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "major=0\n") != NULL);
  char *m3[] = {"td-tml", "--java-major", "21", NULL};
  CHECK_EQ_INT(tml_run(m3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "major=21\n") != NULL);

  char *pick1[] = {"td-tml", "--java-pick", "8,17,21", NULL};
  CHECK_EQ_INT(tml_run(pick1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "index=2\n") != NULL);
  char *pick2[] = {"td-tml", "--java-pick", "17,8", NULL};
  CHECK_EQ_INT(tml_run(pick2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "index=0\n") != NULL);
  char *pick3[] = {"td-tml", "--java-pick", "", NULL};
  CHECK_EQ_INT(tml_run(pick3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  static const char *good_refs[] = {"sodium", "a.b_c-1", "fabric-api"};
  for (size_t i = 0; i < sizeof(good_refs) / sizeof(good_refs[0]); i++) {
    char *args[] = {"td-tml", "--modrinth-ref", (char *)good_refs[i], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }
  static const char *bad_refs[] = {"", "-x", "a b", "a/b"};
  for (size_t i = 0; i < sizeof(bad_refs) / sizeof(bad_refs[0]); i++) {
    char *args[] = {"td-tml", "--modrinth-ref", (char *)bad_refs[i], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  char long_ref[120];
  memset(long_ref, 'a', 101);
  long_ref[101] = '\0';
  char *lref[] = {"td-tml", "--modrinth-ref", long_ref, NULL};
  CHECK_EQ_INT(tml_run(lref, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *s1[] = {"td-tml", "--search-limit", "1", NULL};
  CHECK_EQ_INT(tml_run(s1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *s2[] = {"td-tml", "--search-limit", "100", NULL};
  CHECK_EQ_INT(tml_run(s2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *s3[] = {"td-tml", "--search-limit", "0", NULL};
  CHECK_EQ_INT(tml_run(s3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *s4[] = {"td-tml", "--search-limit", "101", NULL};
  CHECK_EQ_INT(tml_run(s4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char sha1[41];
  memset(sha1, 'a', 40);
  sha1[40] = '\0';
  char *h1[] = {"td-tml", "--sha1", sha1, NULL};
  CHECK_EQ_INT(tml_run(h1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  sha1[39] = '\0';
  char *h2[] = {"td-tml", "--sha1", sha1, NULL};
  CHECK_EQ_INT(tml_run(h2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *h3[] = {"td-tml", "--sha1",
                "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz", NULL};
  CHECK_EQ_INT(tml_run(h3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char sha512[129];
  memset(sha512, 'F', 128);
  sha512[128] = '\0';
  char *h4[] = {"td-tml", "--sha512", sha512, NULL};
  CHECK_EQ_INT(tml_run(h4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  char *d1[] = {"td-tml", "--device-start", "900", "5", NULL};
  CHECK_EQ_INT(tml_run(d1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "expires=900\n") != NULL);
  CHECK(strstr(out, "interval=5\n") != NULL);
  char *d2[] = {"td-tml", "--device-start", "0", "0", NULL};
  CHECK_EQ_INT(tml_run(d2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "expires=900\n") != NULL);
  CHECK(strstr(out, "interval=5\n") != NULL);

  char *po1[] = {"td-tml", "--device-poll", "-", "5", NULL};
  CHECK_EQ_INT(tml_run(po1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "status=pending\n") != NULL);
  CHECK(strstr(out, "interval=5\n") != NULL);
  char *po2[] = {"td-tml", "--device-poll", "slow_down", "5", NULL};
  CHECK_EQ_INT(tml_run(po2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "status=slow_down\n") != NULL);
  CHECK(strstr(out, "interval=10\n") != NULL);
  char *po3[] = {"td-tml", "--device-poll", "expired_token", "5", NULL};
  CHECK_EQ_INT(tml_run(po3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "status=expired\n") != NULL);
  char *po4[] = {"td-tml", "--device-poll", "authorization_declined", "5",
                 NULL};
  CHECK_EQ_INT(tml_run(po4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "status=declined\n") != NULL);
  char *po5[] = {"td-tml", "--device-poll", "weird", "5", NULL};
  CHECK_EQ_INT(tml_run(po5, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "status=failed\n") != NULL);

  char *e1[] = {"td-tml", "--device-expired", "1000", "1001", NULL};
  CHECK_EQ_INT(tml_run(e1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *e2[] = {"td-tml", "--device-expired", "1001", "1001", NULL};
  CHECK_EQ_INT(tml_run(e2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *e3[] = {"td-tml", "--device-expired", "2000", "1000", NULL};
  CHECK_EQ_INT(tml_run(e3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tml-modrinth-auth: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tml-modrinth-auth: ok\n");
  return 0;
}