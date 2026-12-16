/* td-wl-write.h — write() that never raises SIGPIPE (libtd-wayland internal).
 *
 * The clipboard tee forwards selection bytes to a destination fd that belongs
 * to a Wayland client.  If that client closed its read end (e.g. it crashed
 * mid-paste) a plain write() would raise SIGPIPE and kill the compositor.  This
 * helper blocks SIGPIPE just for the write and drains any signal the write
 * generates, so the caller sees EPIPE instead.  It is meant for the
 * single-threaded compositor event loop (uses sigprocmask, like td-loop.c).
 */
#ifndef TD_WL_WRITE_H
#define TD_WL_WRITE_H

#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

static inline ssize_t td_wl_write_nosigpipe(int fd, const void *buf,
                                            size_t len) {
  sigset_t set;
  sigset_t old;
  sigemptyset(&set);
  sigaddset(&set, SIGPIPE);
  if (sigprocmask(SIG_BLOCK, &set, &old) != 0) {
    return write(fd, buf, len); /* best effort if the mask cannot change */
  }

  /* Do not disturb a SIGPIPE that was already pending.  With the default
   * disposition it normally never is, but a caller may have blocked it. */
  sigset_t before;
  int had_before = sigpending(&before) == 0 && sigismember(&before, SIGPIPE);

  ssize_t r = write(fd, buf, len);
  int saved = errno;

  sigset_t after;
  if (!had_before && sigpending(&after) == 0 &&
      sigismember(&after, SIGPIPE)) {
    struct timespec zero;
    zero.tv_sec = 0;
    zero.tv_nsec = 0;
    while (sigtimedwait(&set, NULL, &zero) < 0 && errno == EINTR) {
    }
  }
  sigprocmask(SIG_SETMASK, &old, NULL);
  errno = saved;
  return r;
}

#endif /* TD_WL_WRITE_H */