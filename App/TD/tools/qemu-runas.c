/* qemu-runas.c — drop to uid/gid and exec a command (QEMU gate helper only).
 *
 * The guest runs /init as root (PID 1).  TMB Chromium refuses to run as root
 * without a sandbox switch it does not honour, so the gate runs it as an
 * unprivileged numeric user.  Not part of TD and never linked by a module.
 */
#include <grp.h>
#include <sys/types.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: %s UID GID COMMAND [ARGS...]\n", argv[0]);
    return 2;
  }
  uid_t uid = (uid_t)strtoul(argv[1], NULL, 10);
  gid_t gid = (gid_t)strtoul(argv[2], NULL, 10);
  if (setgroups(0, NULL) != 0 || setgid(gid) != 0 || setuid(uid) != 0) {
    perror("runas");
    return 3;
  }
  execvp(argv[3], &argv[3]);
  perror("exec");
  return 4;
}