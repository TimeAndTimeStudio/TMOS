/* test-tmc-hash.c — SHA-256 vectors and file hashing. */
#include "test.h"
#include "td-tmc-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *empty[] = {"td-tmc", "--sha256", "", NULL};
  CHECK_EQ_INT(tmc_run(empty, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "sha256=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca"
                    "495991b7852b855\n") != NULL);

  char *abc[] = {"td-tmc", "--sha256", "abc", NULL};
  CHECK_EQ_INT(tmc_run(abc, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb4"
                    "10ff61f20015ad\n") != NULL);

  /* 56-byte FIPS 180-2 vector: exercises the two-block padding path. */
  char *fips[] = {"td-tmc", "--sha256",
                  "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                  NULL};
  CHECK_EQ_INT(tmc_run(fips, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "sha256=248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f"
                    "6ecedd419db06c1\n") != NULL);

  /* A >64-byte input crosses the block boundary. */
  char big[200];
  for (size_t i = 0; i < sizeof(big) - 1; i++) {
    big[i] = (char)('a' + (i % 26));
  }
  big[sizeof(big) - 1] = '\0';
  char *bigargs[] = {"td-tmc", "--sha256", big, NULL};
  CHECK_EQ_INT(tmc_run(bigargs, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "sha256=") != NULL);
  CHECK(strlen(out) == strlen("sha256=") + 64 + 1);

  char tmpl[] = "/tmp/td-tmc-hash.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }
  char path[4096];
  CHECK(snprintf(path, sizeof(path), "%s/abc.txt", dir) > 0);
  FILE *f = fopen(path, "wb");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("abc", f);
    fclose(f);
  }
  char *fileargs[] = {"td-tmc", "--sha256-file", path, NULL};
  CHECK_EQ_INT(tmc_run(fileargs, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb4"
                    "10ff61f20015ad\n") != NULL);

  char *missing[] = {"td-tmc", "--sha256-file", "/tmp/td-tmc-no-such-file",
                     NULL};
  CHECK_EQ_INT(tmc_run(missing, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  remove(path);
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-hash: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-hash: ok\n");
  return 0;
}