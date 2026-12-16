/* test-wayland-write-nosigpipe.c — td_wl_write_nosigpipe() forwards bytes but
 * turns a closed destination pipe into EPIPE instead of SIGPIPE (which would
 * terminate the compositor). */
#include <errno.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-wl-write.h"

int main(void) {
  /* Normal pipe: bytes go through and are readable on the other end. */
  int p[2];
  CHECK_EQ_INT(pipe(p), 0);
  const char msg[] = "hello-tee";
  size_t mlen = sizeof(msg) - 1;
  CHECK_EQ_INT((int)td_wl_write_nosigpipe(p[1], msg, mlen), (int)mlen);
  char buf[32];
  ssize_t n = read(p[0], buf, sizeof(buf) - 1);
  CHECK_EQ_INT((int)n, (int)mlen);
  if (n > 0) {
    buf[n] = '\0';
  }
  CHECK(n > 0 && strcmp(buf, msg) == 0);
  close(p[0]);
  close(p[1]);

  /* Closed destination read end: the helper must report EPIPE, not die. */
  int q[2];
  CHECK_EQ_INT(pipe(q), 0);
  close(q[0]);
  errno = 0;
  ssize_t w = td_wl_write_nosigpipe(q[1], msg, mlen);
  CHECK_EQ_INT((int)w, -1);
  CHECK_EQ_INT(errno, EPIPE);
  close(q[1]);

  /* A zero-length write on a dead pipe returns 0 and raises no signal. */
  int z[2];
  CHECK_EQ_INT(pipe(z), 0);
  close(z[0]);
  CHECK_EQ_INT((int)td_wl_write_nosigpipe(z[1], msg, 0), 0);
  close(z[1]);

  /* The signal mask is restored: an ordinary pipe still works afterwards. */
  int s[2];
  CHECK_EQ_INT(pipe(s), 0);
  CHECK_EQ_INT((int)td_wl_write_nosigpipe(s[1], "x", 1), 1);
  close(s[0]);
  close(s[1]);

  if (g_failures != 0) {
    return 1;
  }
  return 0;
}