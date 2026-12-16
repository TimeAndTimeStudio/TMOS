/* test-trayd-dump.c — end-to-end: the real td-trayd program builds the tray
 * registry and prints the items + activation + context menus (phase M7). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> <args...>`, capturing stdout+stderr.  Returns the exit status and
 * writes the combined output into `out`. */
static int run(const char *bin, char *const argv[], char *out, size_t cap) {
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
    printf("test-trayd-dump: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-trayd", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-trayd-dump: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* Empty tray. */
  char *args1[] = {(char *)"td-trayd", (char *)"--dump", NULL};
  CHECK_EQ_INT(run(bin, args1, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd: items 0") != NULL);

  /* Two items, the second with a title and needs-attention status. */
  char *args2[] = {(char *)"td-trayd",     (char *)"--dump",
                   (char *)"--item",        (char *)"app1/audio-x",
                   (char *)"--item",
                   (char *)"app2/mail/Mail/needs-attention",
                   NULL};
  CHECK_EQ_INT(run(bin, args2, out, sizeof(out)), 0);
  printf("--- td-trayd --dump ---\n%s-----------------------\n", out);
  CHECK(strstr(out, "td-trayd: items 2") != NULL);
  CHECK(strstr(out, "item[0] id=app1 icon=audio-x title= status=active") != NULL);
  CHECK(strstr(out, "item[1] id=app2 icon=mail title=Mail "
                    "status=needs-attention") != NULL);
  /* Left-click activate returns the id. */
  CHECK(strstr(out, "activate[0] app1") != NULL);
  CHECK(strstr(out, "activate[1] app2") != NULL);
  /* Context menu ends with the TMOS close entry. */
  CHECK(strstr(out, "menu[0] | Close app") != NULL);
  CHECK(strstr(out, "menu[1] | Close app") != NULL);

  /* --wire-item: encode a StatusNotifierItem a{sv}, decode it with the codec
   * and register the decoded item (the live-item path). */
  char *args7[] = {(char *)"td-trayd",
                   (char *)"--dump",
                   (char *)"--wire-item",
                   (char *)"wireapp/wire-icon/Wire Title/passive",
                   NULL};
  CHECK_EQ_INT(run(bin, args7, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd: items 1") != NULL);
  CHECK(strstr(out, "td-trayd: wire id=wireapp icon=wire-icon "
                    "status=passive item_is_menu=0") != NULL);
  CHECK(strstr(out, "item[0] id=wireapp icon=wire-icon title=Wire Title "
                    "status=passive") != NULL);

  /* --version. */
  char *args3[] = {(char *)"td-trayd", (char *)"--version", NULL};
  CHECK_EQ_INT(run(bin, args3, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd") != NULL);

  /* Empty tray prints an empty media row. */
  CHECK_EQ_INT(run(bin, args1, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd: players 0") != NULL);
  CHECK(strstr(out, "td-trayd: active none") != NULL);

  /* MPRIS panel row: two players, the second chosen as active; play-pause then
   * stop drive the active player's status. */
  char *args4[] = {(char *)"td-trayd",
                   (char *)"--dump",
                   (char *)"--player",
                   (char *)"org.mpris.MediaPlayer2.alpha",
                   (char *)"--player",
                   (char *)"org.mpris.MediaPlayer2.beta",
                   (char *)"--active",
                   (char *)"org.mpris.MediaPlayer2.beta",
                   NULL};
  CHECK_EQ_INT(run(bin, args4, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd: players 2") != NULL);
  CHECK(strstr(out, "player[0] name=org.mpris.MediaPlayer2.alpha "
                    "status=stopped title=org.mpris.MediaPlayer2.alpha") != NULL);
  CHECK(strstr(out, "player[1] name=org.mpris.MediaPlayer2.beta "
                    "status=stopped title=org.mpris.MediaPlayer2.beta") != NULL);
  CHECK(strstr(out, "td-trayd: active org.mpris.MediaPlayer2.beta") != NULL);
  CHECK(strstr(out, "td-trayd: media play-pause rc=0 status=playing") != NULL);
  CHECK(strstr(out, "td-trayd: media stop rc=0 status=stopped") != NULL);

  /* No --active: the first player is shown. */
  char *args5[] = {(char *)"td-trayd", (char *)"--dump", (char *)"--player",
                   (char *)"org.mpris.MediaPlayer2.solo", NULL};
  CHECK_EQ_INT(run(bin, args5, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-trayd: active org.mpris.MediaPlayer2.solo") != NULL);

  /* Unknown --active is an error. */
  char *args6[] = {(char *)"td-trayd", (char *)"--dump", (char *)"--active",
                   (char *)"org.mpris.MediaPlayer2.missing", NULL};
  CHECK_EQ_INT(run(bin, args6, out, sizeof(out)), 1);

  if (g_failures != 0) {
    fprintf(stderr, "test-trayd-dump: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-trayd-dump: ok\n");
  return 0;
}
