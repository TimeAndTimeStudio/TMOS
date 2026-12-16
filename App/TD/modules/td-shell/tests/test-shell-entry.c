/* test-shell-entry.c — end-to-end: the real td-shell program drives the
 * single-line text entry (UTF-8-safe insert/backspace/delete, caret moves, byte
 * vs codepoint counts, password masking) and the Super-tap detector (clean tap
 * vs cancelled) (phase M4/M7: entry + Super-tap hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_entry(const char *bin, char *out, size_t cap) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  if (pid == 0) {
    close(fds[0]);
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    execl(bin, "td-shell", "--entry", (char *)NULL);
    _exit(127);
  }
  close(fds[1]);
  size_t used = 0;
  for (;;) {
    if (used >= cap - 1) {
      break;
    }
    ssize_t r = read(fds[0], out + used, cap - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  close(fds[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) != pid) {
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-entry: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-entry: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_entry(bin, out, sizeof(out));
  printf("--- td-shell --entry ---\n%s"
         "------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Plain insert: 3 bytes == 3 codepoints, caret at end. */
  CHECK(strstr(out, "entry insert text=abc bytes=3 cps=3 caret=3") != NULL);

  /* Inserting a 2-byte é at caret 1: bytes +2 (5), codepoints +1 (4). */
  CHECK(strstr(out, "entry insert-mb bytes=5 cps=4 caret=3") != NULL);

  /* Backspace removes the whole é (bytes back to 3); caret before "bc". */
  CHECK(strstr(out, "entry backspace text=abc bytes=3 cps=3 caret=1") != NULL);

  /* Delete removes the "b" after the caret → "ac". */
  CHECK(strstr(out, "entry delete text=ac bytes=2 cps=2 caret=1") != NULL);
  CHECK(strstr(out, "entry move+1 caret=2") != NULL);

  /* Password masks codepoints to '*'; plain shows the text. */
  CHECK(strstr(out, "entry password display=** is_password=1") != NULL);
  CHECK(strstr(out, "entry plain display=ac is_password=0") != NULL);

  /* Clear empties everything; hit-testing is half-open within the rect. */
  CHECK(strstr(out, "entry clear text= bytes=0 cps=0 caret=0") != NULL);
  CHECK(strstr(out, "entry hit 20,20 -> 1") != NULL);
  CHECK(strstr(out, "entry hit 0,0 -> 0") != NULL);

  /* Super-tap: clean tap returns 1; another key cancels it to 0. */
  CHECK(strstr(out, "supertap clean tap=1 active=0") != NULL);
  CHECK(strstr(out, "supertap cancelled tap=0") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-entry: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-entry: ok\n");
  return 0;
}