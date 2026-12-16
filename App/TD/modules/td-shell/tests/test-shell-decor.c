/* test-shell-decor.c — end-to-end: the real td-shell program prints the default
 * window-decoration style and its pure geometry (content/frame round-trip,
 * title-bar button rects, and part hit-tests) (phase M3/M7: decoration model
 * hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_decor(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--decor", (char *)NULL);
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
    printf("test-shell-decor: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-decor: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_decor(bin, out, sizeof(out));
  printf("--- td-shell --decor ---\n%s"
         "------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Default style + content/frame round-trip. */
  CHECK(strstr(out, "decor default border=1 title=28 button=20 valid=1") !=
        NULL);
  CHECK(strstr(out, "decor content x=101 y=78 w=798 h=571") != NULL);
  CHECK(strstr(out, "decor frame x=100 y=50 w=800 h=600") != NULL);

  /* Title-bar buttons sit flush right, inset by the border. */
  CHECK(strstr(out, "decor button close x=879 y=54 w=20 h=20") != NULL);
  CHECK(strstr(out, "decor button maximize x=859 y=54 w=20 h=20") != NULL);
  CHECK(strstr(out, "decor button minimize x=839 y=54 w=20 h=20") != NULL);

  /* Hit-tests: title, content, button, border, outside. */
  CHECK(strstr(out, "decor hit 110,60 -> title") != NULL);
  CHECK(strstr(out, "decor hit 110,100 -> content") != NULL);
  CHECK(strstr(out, "decor hit 889,64 -> close") != NULL);
  CHECK(strstr(out, "decor hit 100,640 -> border") != NULL);
  CHECK(strstr(out, "decor hit 0,0 -> none") != NULL);

  /* Too narrow for buttons (NOTFOUND = -4); button taller than title invalid. */
  CHECK(strstr(out, "decor narrow buttons rc=-4") != NULL);
  CHECK(strstr(out, "decor invalid button-in-title rc=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-decor: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-decor: ok\n");
  return 0;
}
