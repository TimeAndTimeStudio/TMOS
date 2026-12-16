/* td-tml-test-util.h — exec helpers for the td-tml CLI tests. */
#ifndef TD_TML_TEST_UTIL_H
#define TD_TML_TEST_UTIL_H

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static inline int tml_run(char *const argv[], char *out, size_t cap, int *status) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tml test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tml", dir);
  if (n < 0 || (size_t)n >= sizeof(bin)) {
    return -1;
  }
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
    if (dup2(fds[1], STDOUT_FILENO) < 0) {
      _exit(127);
    }
    close(fds[1]);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    char *child_argv[32];
    size_t i = 0;
    child_argv[i++] = bin;
    for (size_t a = 1; argv[a] != NULL && i < 31; a++) {
      child_argv[i++] = argv[a];
    }
    child_argv[i] = NULL;
    execv(bin, child_argv);
    _exit(127);
  }
  close(fds[1]);
  size_t used = 0;
  if (cap > 0) {
    out[0] = '\0';
  }
  for (;;) {
    char chunk[512];
    ssize_t r = read(fds[0], chunk, sizeof(chunk));
    if (r <= 0) {
      break;
    }
    if (used + (size_t)r < cap) {
      memcpy(out + used, chunk, (size_t)r);
      used += (size_t)r;
      out[used] = '\0';
    }
  }
  close(fds[0]);
  int st = 0;
  if (waitpid(pid, &st, 0) < 0) {
    return -1;
  }
  if (status != NULL) {
    *status = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
  }
  return 0;
}

#endif /* TD_TML_TEST_UTIL_H */
