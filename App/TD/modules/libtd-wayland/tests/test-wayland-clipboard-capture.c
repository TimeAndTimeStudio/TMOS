/* test-wayland-clipboard-capture.c — server-owned clipboard store capture from
 * a pipe (the compositor's tee point, phase M7). */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-error.h"
#include "td-wayland.h"

/* Write `data` into a fresh pipe, close the write end (so the reader sees EOF),
 * and return the read end. */
static int pipe_with(const char *data, size_t len) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  if (len > 0 && write(fds[1], data, len) != (ssize_t)len) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  close(fds[1]);
  return fds[0];
}

int main(void) {
  td_clipboard *cb = td_clipboard_create();
  CHECK(cb != NULL);
  if (cb == NULL) {
    return 1;
  }

  /* Capture plain text into the regular selection. */
  int fd = pipe_with("hello clipboard", 15);
  CHECK(fd >= 0);
  CHECK_EQ_INT(td_clipboard_capture(cb, 0, "text/plain;charset=utf-8", fd),
               TD_OK);
  close(fd);
  char out[64];
  size_t n = 0;
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain;charset=utf-8", out,
                                sizeof(out), &n),
               TD_OK);
  CHECK(strcmp(out, "hello clipboard") == 0);
  CHECK_EQ_INT((int)n, 15);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 1);

  /* Empty selection is stored as an empty value, not an error. */
  fd = pipe_with("", 0);
  CHECK(fd >= 0);
  CHECK_EQ_INT(td_clipboard_capture(cb, 0, "text/plain", fd), TD_OK);
  close(fd);
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain", out, sizeof(out), &n),
               TD_OK);
  CHECK(strcmp(out, "") == 0);
  CHECK_EQ_INT((int)n, 0);

  /* Primary selection is separate from the regular one. */
  fd = pipe_with("primary bytes", 13);
  CHECK(fd >= 0);
  CHECK_EQ_INT(td_clipboard_capture(cb, 1, "text/plain", fd), TD_OK);
  close(fd);
  CHECK_EQ_INT(td_clipboard_get(cb, 1, "text/plain", out, sizeof(out), &n),
               TD_OK);
  CHECK(strcmp(out, "primary bytes") == 0);
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain", out, sizeof(out), &n),
               TD_OK);
  CHECK(strcmp(out, "") == 0);

  /* Validation. */
  CHECK_EQ_INT(td_clipboard_capture(NULL, 0, "text/plain", 0), TD_ERR_INVALID);
  fd = pipe_with("x", 1);
  CHECK(fd >= 0);
  CHECK_EQ_INT(td_clipboard_capture(cb, 0, NULL, fd), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_capture(cb, 0, "", fd), TD_ERR_INVALID);
  close(fd);
  CHECK_EQ_INT(td_clipboard_capture(cb, 0, "text/plain", -1), TD_ERR_INVALID);

  td_clipboard_destroy(cb);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-clipboard-capture: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-wayland-clipboard-capture: ok\n");
  return 0;
}