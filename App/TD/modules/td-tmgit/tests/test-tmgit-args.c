/* test-tmgit-args.c — config defaults, upload limits, message, git argv. */
#include "test.h"
#include "td-tmgit-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *config[] = {"td-tmgit", "--config", NULL};
  CHECK_EQ_INT(tmgit_run(config, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "port=8000\n") != NULL);
  CHECK(strstr(out, "host=127.0.0.1\n") != NULL);
  CHECK(strstr(out, "maxFileMB=100\n") != NULL);
  CHECK(strstr(out, "maxTotalMB=500\n") != NULL);
  CHECK(strstr(out, "maxReleaseAssetGB=10\n") != NULL);
  CHECK(strstr(out, "maxFiles=5000\n") != NULL);
  CHECK(strstr(out, "maxMessageLength=1000\n") != NULL);
  CHECK(strstr(out, "gitTimeoutMs=900000\n") != NULL);
  CHECK(strstr(out, "repoNamePattern=^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$\n") !=
        NULL);
  CHECK(strstr(out, "commitName=TMGit\n") != NULL);
  CHECK(strstr(out, "commitEmail=tmgit@localhost\n") != NULL);

  char *up_ok[] = {"td-tmgit", "--check-upload", "2", "1000",
                   "100,900", NULL};
  CHECK_EQ_INT(tmgit_run(up_ok, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "ok=1\n") != NULL);

  char *up_none[] = {"td-tmgit", "--check-upload", "0", "0", "", NULL};
  CHECK_EQ_INT(tmgit_run(up_none, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *up_file[] = {"td-tmgit", "--check-upload", "1", "105906176",
                     "105906177", NULL};
  CHECK_EQ_INT(tmgit_run(up_file, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *up_total[] = {"td-tmgit", "--check-upload", "2", "525336577",
                      "1,1", NULL};
  CHECK_EQ_INT(tmgit_run(up_total, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *up_count[] = {"td-tmgit", "--check-upload", "5001", "0", "", NULL};
  CHECK_EQ_INT(tmgit_run(up_count, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *msg[] = {"td-tmgit", "--upload-message", "3", "  hello  ", NULL};
  CHECK_EQ_INT(tmgit_run(msg, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "message=hello\n") != NULL);

  char *msg_default[] = {"td-tmgit", "--upload-message", "1", NULL};
  CHECK_EQ_INT(tmgit_run(msg_default, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "message=Upload: 1 file\n") != NULL);

  char *msg_many[] = {"td-tmgit", "--upload-message", "4", "", NULL};
  CHECK_EQ_INT(tmgit_run(msg_many, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "message=Upload: 4 files\n") != NULL);

  char *msg_crlf[] = {"td-tmgit", "--upload-message", "2", "a\r\nb", NULL};
  CHECK_EQ_INT(tmgit_run(msg_crlf, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "message=a\nb\n") != NULL);

  char longmsg[1100];
  for (size_t i = 0; i < 1001; i++) {
    longmsg[i] = 'a';
  }
  longmsg[1001] = '\0';
  char *msg_long[] = {"td-tmgit", "--upload-message", "1", longmsg, NULL};
  CHECK_EQ_INT(tmgit_run(msg_long, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  struct {
    char *args[8];
    size_t argv;
    const char *first;
    const char *last;
  } cases[] = {
      {{"td-tmgit", "--git-args", "init", NULL}, 2, "arg0=init",
       "arg1=--initial-branch=main"},
      {{"td-tmgit", "--git-args", "status", NULL}, 3, "arg0=status",
       "arg2=-z"},
      {{"td-tmgit", "--git-args", "add", NULL}, 4, "arg0=add",
       "arg3=--pathspec-file-nul"},
      {{"td-tmgit", "--git-args", "commit", NULL}, 10, "arg0=-c",
       "arg9=-"},
      {{"td-tmgit", "--git-args", "log", "10", "20", NULL}, 8, "arg0=log",
       "arg7=--"},
      {{"td-tmgit", "--git-args", "rev-parse", "HEAD", NULL}, 4,
       "arg0=rev-parse", "arg3=HEAD^{commit}"},
      {{"td-tmgit", "--git-args", "tag-delete", "v1", NULL}, 3, "arg0=tag",
       "arg2=v1"},
      {{"td-tmgit", "--git-args", "archive", "zip", "repo", "HEAD", NULL}, 4,
       "arg0=archive", "arg3=HEAD"},
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    CHECK_EQ_INT(tmgit_run(cases[i].args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char argv_line[64];
    CHECK(snprintf(argv_line, sizeof(argv_line), "argv=%zu\n", cases[i].argv) >
          0);
    CHECK(strstr(out, argv_line) != NULL);
    CHECK(strstr(out, cases[i].first) != NULL);
    CHECK(strstr(out, cases[i].last) != NULL);
  }

  char *tag[] = {"td-tmgit", "--git-args", "tag-create", "v1",
                 "0123456789012345678901234567890123456789", NULL};
  CHECK_EQ_INT(tmgit_run(tag, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "argv=12\n") != NULL);
  CHECK(strstr(out, "arg5=core.hooksPath=/dev/null\n") != NULL);
  CHECK(strstr(out, "arg6=tag\n") != NULL);
  CHECK(strstr(out, "arg7=-a\n") != NULL);
  CHECK(strstr(out, "arg8=v1\n") != NULL);
  CHECK(strstr(out, "arg10=-F\n") != NULL);

  char *archive[] = {"td-tmgit", "--git-args", "archive", "zip", "repo",
                     "HEAD", NULL};
  CHECK_EQ_INT(tmgit_run(archive, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "arg1=--format=zip\n") != NULL);
  CHECK(strstr(out, "arg2=--prefix=repo/\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmgit-args: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmgit-args: ok\n");
  return 0;
}