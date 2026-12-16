/* test-shell-mpris-model.c — end-to-end: the real td-shell program drives the
 * MPRIS media-player model + registry (metadata/label, status/loop parse,
 * capability-gated controls, tick/end-of-track, volume clamp, seek clamp,
 * registry add/find/active/remove) (phase M7: MPRIS model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_mpris_model(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--mpris", (char *)NULL);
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
    printf("test-shell-mpris-model: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-mpris-model: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_mpris_model(bin, out, sizeof(out));
  printf("--- td-shell --mpris ---\n%s"
         "------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Defaults: unnamed (so uncontrollable), stopped/none, shuffle off, volume
   * 100, unknown length, position 0. */
  CHECK(strstr(out, "mpris defaults name='' status=stopped loop=none shuffle=0 "
                    "volume=100 length=-1 position=0") != NULL);
  CHECK(strstr(out, "mpris play-unnamed rc=-4") != NULL);

  /* An empty player's label is empty. */
  CHECK(strstr(out, "mpris empty-label written=0 label=''") != NULL);

  /* Metadata; duplicate artist ignored; label joins artists with " - Title". */
  CHECK(strstr(out, "mpris meta name='org.mpris.MediaPlayer2.vlc' title='Song' "
                    "album='Album' artists=2 a0='Artist1' a1='Artist2' "
                    "label='Artist1, Artist2 - Song' a2-null=1") != NULL);

  /* Status/loop names round-trip; parse is case-insensitive; bad is INVALID. */
  CHECK(strstr(out, "mpris parse playing rc=0 val=2 loop rc=0 val=1 "
                    "bad-rc=-1") != NULL);
  CHECK(strstr(out, "mpris names status-bad-null=1 loop-bad-null=1") != NULL);

  /* Playback: tick advances while playing; paused does not; end-of-track
   * clamps to the length and stops. */
  CHECK(strstr(out, "mpris play rc=0 status=playing") != NULL);
  CHECK(strstr(out, "mpris tick-play pos=400000 status=playing") != NULL);
  CHECK(strstr(out, "mpris tick-paused pos=400000 status=paused") != NULL);
  CHECK(strstr(out, "mpris tick-eot pos=1000000 status=stopped") != NULL);

  /* Volume clamps to 0..100. */
  CHECK(strstr(out, "mpris volume hi=100 lo=0 set=80") != NULL);

  /* Capability gates: master-off and play-off refuse; bad cap index is -1. */
  CHECK(strstr(out, "mpris caps master-off=-4 play-off=-4 bad-cap=-1") != NULL);

  /* Seek adjusts and clamps at 0; a disabled seek capability refuses. */
  CHECK(strstr(out, "mpris seek rc1=0 pos1=700000 rc2=0 pos2=0") != NULL);
  CHECK(strstr(out, "mpris seek-cap-off rc=-4") != NULL);

  /* Stop rewinds; play_pause toggles play/pause. */
  CHECK(strstr(out, "mpris stop rc=0 status=stopped pos=0") != NULL);
  CHECK(strstr(out, "mpris play-pause1 rc=0 status=playing") != NULL);
  CHECK(strstr(out, "mpris play-pause2 rc=0 status=paused") != NULL);

  /* Registry: add is idempotent by name; active switches; removing the active
   * player falls back to the first; missing ops are NOTFOUND. */
  CHECK(strstr(out, "mpris registry count=2 add-same=1") != NULL);
  CHECK(strstr(out, "mpris registry set-active rc=0 active-mpv=1") != NULL);
  CHECK(strstr(out, "mpris registry remove rc=0 count=1 active-vlc=1") != NULL);
  CHECK(strstr(out, "mpris registry set-missing=-4 remove-missing=-4 "
                    "find-null=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-mpris-model: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-mpris-model: ok\n");
  return 0;
}
