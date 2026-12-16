/* test-shell-media.c — end-to-end: the real td-shell program decodes a media
 * key, applies it to the mixer model, and updates the OSD model
 * (phase M7: media keys + OSD).  Fixture path only (no --ctl), so it never
 * touches hardware.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> <args...>`, capturing stdout+stderr.  Returns the exit status;
 * writes the combined output into `out`. */
static int run_media(const char *bin, char *const argv[], char *out,
                     size_t cap) {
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

static void expect_line(const char *bin, const char *what, char *const argv[],
                        const char *needle, int want_status) {
  char out[4096];
  int st = run_media(bin, argv, out, sizeof(out));
  printf("--- td-shell %s ---\n%s-------------------\n", what, out);
  CHECK_EQ_INT(st, want_status);
  CHECK(strstr(out, needle) != NULL);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-media: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-media: SKIP (%s not built)\n", bin);
    return 0;
  }

  {
    char *argv[] = {(char *)"td-shell", (char *)"--media-key", (char *)"115",
                    (char *)"--step", (char *)"5", NULL};
    expect_line(bin, "volume-up 115", argv,
                "action=volume-up target=volume audio-level=55 muted=0 "
                "osd=volume/55 visible=1",
                0);
  }
  {
    char *argv[] = {(char *)"td-shell", (char *)"--media-key", (char *)"114",
                    (char *)"--step", (char *)"5", NULL};
    expect_line(bin, "volume-down 114", argv,
                "action=volume-down target=volume audio-level=45", 0);
  }
  {
    char *argv[] = {(char *)"td-shell", (char *)"--media-key", (char *)"113",
                    NULL};
    expect_line(bin, "mute 113", argv,
                "action=volume-mute target=volume audio-level=50 muted=1", 0);
  }
  {
    char *argv[] = {(char *)"td-shell", (char *)"--media-key", (char *)"225",
                    (char *)"--step", (char *)"5", NULL};
    expect_line(bin, "brightness-up 225", argv,
                "action=brightness-up target=brightness audio-level=-1 muted=0 "
                "osd=brightness/75 visible=1",
                0);
  }
  {
    char *argv[] = {(char *)"td-shell", (char *)"--media-key", (char *)"0",
                    NULL};
    char out[4096];
    int st = run_media(bin, argv, out, sizeof(out));
    printf("--- td-shell bad key 0 ---\n%s-------------------\n", out);
    CHECK(st != 0);
    CHECK(strstr(out, "failed") != NULL);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-media: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-media: ok\n");
  return 0;
}