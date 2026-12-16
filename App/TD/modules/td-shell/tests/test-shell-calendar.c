/* test-shell-calendar.c — end-to-end: the real td-shell program builds the
 * top-bar month grid model and prints it (phase M4/M7: calendar model hosted in
 * a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_cal(const char *bin, char *const argv[], char *out, size_t cap) {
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
    execv(bin, argv);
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
    printf("test-shell-calendar: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-calendar: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* December 2026: starts Tuesday, 31 days, 5 rows. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--calendar", (char *)"--year",
                    (char *)"2026", (char *)"--month", (char *)"12", NULL};
    int st = run_cal(bin, argv, out, sizeof(out));
    printf("--- td-shell --calendar 2026-12 ---\n%s"
           "-----------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "calendar December 2026 rows=5") != NULL);
    CHECK(strstr(out, "Su Mo Tu We Th Fr Sa") != NULL);
    CHECK(strstr(out, "27 28 29 30 31") != NULL);
  }

  /* Leap February 2024: 29 days. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--calendar", (char *)"--year",
                    (char *)"2024", (char *)"--month", (char *)"2", NULL};
    int st = run_cal(bin, argv, out, sizeof(out));
    printf("--- td-shell --calendar 2024-02 ---\n%s"
           "-----------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "calendar February 2024") != NULL);
    CHECK(strstr(out, "29") != NULL);
  }

  /* Non-leap February 2023: no 29. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--calendar", (char *)"--year",
                    (char *)"2023", (char *)"--month", (char *)"2", NULL};
    int st = run_cal(bin, argv, out, sizeof(out));
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "29") == NULL);
  }

  /* Bad month: error, non-zero exit. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--calendar", (char *)"--year",
                    (char *)"2026", (char *)"--month", (char *)"13", NULL};
    int st = run_cal(bin, argv, out, sizeof(out));
    printf("--- td-shell --calendar 2026-13 ---\n%s"
           "-----------------------------------\n",
           out);
    CHECK(st != 0);
    CHECK(strstr(out, "bad calendar month") != NULL);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-calendar: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-calendar: ok\n");
  return 0;
}