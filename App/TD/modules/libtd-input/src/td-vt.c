/* td-vt.c — VT/KD ioctls (pure tty-name parser + hardware path). */
#include "td-vt.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "td-core.h"
#include "td-error.h"

/* Linux VT / console ioctls (no libinput/libdrm dependency). */
#define K_VT_OPENQRY 0x5600
#define K_VT_ACTIVATE 0x5606
#define K_VT_WAITACTIVE 0x5607
#define K_KDGETMODE 0x4B3B
#define K_KDSETMODE 0x4B3A

int td_vt_parse_number(const char *path) {
  if (path == NULL) {
    return 0;
  }
  const char *p = strrchr(path, '/');
  p = (p != NULL) ? p + 1 : path;
  if (strncmp(p, "tty", 3) != 0) {
    return 0;
  }
  p += 3;
  if (*p == '\0') {
    return 0; /* "tty" or "/dev/tty" is not a numbered VT */
  }
  int n = 0;
  for (; *p != '\0'; p++) {
    if (*p < '0' || *p > '9') {
      return 0;
    }
    n = n * 10 + (*p - '0');
    if (n > 63) {
      return 0; /* out of range */
    }
  }
  return n > 0 ? n : 0;
}

int td_vt_open(const char *path) {
  if (path == NULL) {
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDWR | O_CLOEXEC);
  return (fd < 0) ? TD_ERR_IO : fd;
}

int td_vt_close(int fd) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  return close(fd) == 0 ? TD_OK : TD_ERR_IO;
}

int td_vt_set_mode(int fd, int mode) {
  if (fd < 0 || (mode != TD_VT_MODE_TEXT && mode != TD_VT_MODE_GRAPHICS)) {
    return TD_ERR_INVALID;
  }
  return ioctl(fd, K_KDSETMODE, &mode) == 0 ? TD_OK : TD_ERR_IO;
}

int td_vt_get_mode(int fd) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  int mode = 0;
  if (ioctl(fd, K_KDGETMODE, &mode) != 0) {
    return TD_ERR_IO;
  }
  return mode;
}

int td_vt_activate(int fd, int vt) {
  if (fd < 0 || vt <= 0) {
    return TD_ERR_INVALID;
  }
  return ioctl(fd, K_VT_ACTIVATE, &vt) == 0 ? TD_OK : TD_ERR_IO;
}

int td_vt_wait_active(int fd, int vt, int timeout_ms) {
  if (fd < 0 || vt <= 0) {
    return TD_ERR_INVALID;
  }
  uint64_t deadline = (timeout_ms >= 0) ? td_now_ms() + (uint64_t)timeout_ms : 0;
  for (;;) {
    if (ioctl(fd, K_VT_WAITACTIVE, &vt) == 0) {
      return TD_OK;
    }
    if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
      return TD_ERR_IO;
    }
    if (timeout_ms < 0) {
      continue; /* blocking fd: just retry after a signal interrupt */
    }
    uint64_t now = td_now_ms();
    if (now >= deadline) {
      return TD_ERR_NOTFOUND; /* timed out */
    }
    struct pollfd p;
    p.fd = fd;
    p.events = POLLIN;
    p.revents = 0;
    int pr = poll(&p, 1, (int)(deadline - now));
    if (pr < 0 && errno != EINTR) {
      return TD_ERR_IO;
    }
    if (pr == 0) {
      return TD_ERR_NOTFOUND;
    }
  }
}

int td_vt_open_query(int fd) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  int vt = 0;
  if (ioctl(fd, K_VT_OPENQRY, &vt) != 0) {
    return TD_ERR_IO;
  }
  return vt > 0 ? vt : TD_ERR_NOTFOUND;
}
