/* test-shell-mpris.c — end-to-end: the real td-shell program builds the MPRIS
 * player registry, refreshes metadata/status/loop/volume, switches the active
 * player, and drives play/pause/tick/seek, printing the panel state after each
 * step (phase M7: control media from the panel).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_mpris(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--mpris-panel", (char *)NULL);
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
    printf("test-shell-mpris: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-mpris: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_mpris(bin, out, sizeof(out));
  printf("--- td-shell --mpris-panel ---\n%s"
         "------------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Registry + seeded metadata/defaults. */
  CHECK(strstr(out, "mpris players=2") != NULL);
  CHECK(strstr(out, "mpris player 0 spotify status=playing loop=track "
                    "shuffle=1 volume=70 pos=30000000/180000000 "
                    "label=Artist A, Artist B - Song") != NULL);
  CHECK(strstr(out, "mpris player 1 firefox status=paused loop=none "
                    "shuffle=0 volume=100 pos=0/-1 label=Video") != NULL);

  /* Active selection: default first, then the explicit switch, then back. */
  CHECK(strstr(out, "mpris active=spotify") != NULL);
  CHECK(strstr(out, "mpris active=firefox") != NULL);

  /* Pause holds the position; play+tick5s advances to 35 s; seek+10s to 45 s. */
  CHECK(strstr(out, "status=paused loop=track shuffle=1 volume=70 "
                    "pos=30000000/180000000") != NULL);
  CHECK(strstr(out, "status=playing loop=track shuffle=1 volume=70 "
                    "pos=35000000/180000000") != NULL);
  CHECK(strstr(out, "status=playing loop=track shuffle=1 volume=70 "
                    "pos=45000000/180000000") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-mpris: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-mpris: ok\n");
  return 0;
}