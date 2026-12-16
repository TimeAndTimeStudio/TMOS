/* test-wayland-clipboard-tee.c — clipboard capture-and-forward: the server-side
 * tee for wl_data_offer.receive (phase M7, pipe fixture). */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-error.h"
#include "td-wayland.h"

/* A fresh pipe with `data` written and the write end closed; returns the read
 * end (or -1). */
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

/* Read everything currently in `fd` into `out` (NUL-terminated until cap). */
static size_t drain(int fd, char *out, size_t cap) {
  size_t used = 0;
  while (used < cap - 1) {
    ssize_t r = read(fd, out + used, cap - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  return used;
}

int main(void) {
  td_clipboard *cb = td_clipboard_create();
  CHECK(cb != NULL);
  if (cb == NULL) {
    return 1;
  }

  /* Capture + forward: the destination gets the bytes and the store keeps them. */
  int in = pipe_with("hello tee", 9);
  CHECK(in >= 0);
  int out[2];
  CHECK_EQ_INT(pipe(out), 0);
  CHECK_EQ_INT(td_clipboard_capture_to(cb, 0, "text/plain;charset=utf-8", in,
                                       out[1]),
               TD_OK);
  close(in);
  close(out[1]); /* the tee wrote the read end's data; close the write end */
  char got[64];
  CHECK_EQ_INT((int)drain(out[0], got, sizeof(got)), 9);
  CHECK(strcmp(got, "hello tee") == 0);
  close(out[0]);
  char stored[64];
  size_t n = 0;
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain;charset=utf-8", stored,
                                sizeof(stored), &n),
               TD_OK);
  CHECK(strcmp(stored, "hello tee") == 0);
  CHECK_EQ_INT((int)n, 9);
  CHECK_EQ_INT((int)td_clipboard_history_count(cb), 1);

  /* out_fd = -1 captures only (no forward). */
  in = pipe_with("capture only", 12);
  CHECK(in >= 0);
  CHECK_EQ_INT(td_clipboard_capture_to(cb, 0, "text/plain", in, -1), TD_OK);
  close(in);
  CHECK_EQ_INT(td_clipboard_get(cb, 0, "text/plain", stored, sizeof(stored), &n),
               TD_OK);
  CHECK(strcmp(stored, "capture only") == 0);

  /* Empty stream forwards nothing but still stores an empty value. */
  in = pipe_with("", 0);
  CHECK(in >= 0);
  CHECK_EQ_INT(pipe(out), 0);
  CHECK_EQ_INT(td_clipboard_capture_to(cb, 0, "text/plain", in, out[1]), TD_OK);
  close(in);
  close(out[1]);
  char empty[8];
  CHECK_EQ_INT((int)drain(out[0], empty, sizeof(empty)), 0);
  CHECK(strcmp(empty, "") == 0);
  close(out[0]);

  /* Validation. */
  CHECK_EQ_INT(td_clipboard_capture_to(NULL, 0, "text/plain", 0, -1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_capture_to(cb, 0, NULL, 0, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clipboard_capture_to(cb, 0, "text/plain", -1, -1),
               TD_ERR_INVALID);

  td_clipboard_destroy(cb);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-clipboard-tee: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-clipboard-tee: ok\n");
  return 0;
}
