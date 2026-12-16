/* td-wl-capture.c — non-blocking clipboard tee for the wl_data_offer.receive
 * path (phase M7).
 *
 * The synchronous tee (td_clipboard_capture_to) reads the source's pipe to EOF,
 * which pauses the compositor's event loop until the source writes.  This file
 * keeps the same source->store+destination forwarding but drives it from a
 * td_loop fd-watch: each receive registers the pipe read end, the loop callback
 * drains whatever is available into the destination fd and an in-memory buffer,
 * and finalizes at EOF.  If the loop is not available the caller keeps the
 * synchronous path.
 */
#include "td-wl-internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <unistd.h>

#include "td-error.h"
#include "td-wl-write.h"

#define TD_WL_CAPTURE_INIT_CAP 65536u
#define TD_WL_CAPTURE_CHUNK 8192u

static void capture_finish(struct td_wl_capture *c);

/* Forward `len` bytes to the destination, tolerating short writes. */
static void capture_forward(struct td_wl_capture *c, const unsigned char *buf,
                            size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t w = td_wl_write_nosigpipe(c->dest_fd, buf + off, len - off);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      return; /* destination gone: keep capturing for the store */
    }
    if (w == 0) {
      return;
    }
    off += (size_t)w;
  }
}

/* Append bytes to the store buffer, growing up to TD_CLIPBOARD_MAX_DATA. */
static void capture_append(struct td_wl_capture *c, const unsigned char *buf,
                           size_t len) {
  if (c->overflow || len == 0) {
    return;
  }
  if (c->len + len > c->cap) {
    size_t ncap = c->cap == 0 ? TD_WL_CAPTURE_INIT_CAP : c->cap;
    while (ncap < c->len + len && ncap < TD_CLIPBOARD_MAX_DATA) {
      ncap *= 2;
    }
    if (ncap > TD_CLIPBOARD_MAX_DATA) {
      ncap = TD_CLIPBOARD_MAX_DATA;
    }
    if (ncap >= c->len + len) {
      unsigned char *nd = realloc(c->data, ncap);
      if (nd != NULL) {
        c->data = nd;
        c->cap = ncap;
      }
    }
    if (c->cap < c->len + len) {
      c->overflow = 1;
      return;
    }
  }
  memcpy(c->data + c->len, buf, len);
  c->len += len;
}

static void capture_ready(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)loop;
  (void)events;
  struct td_wl_capture *c = user;
  unsigned char buf[TD_WL_CAPTURE_CHUNK];
  for (;;) {
    ssize_t r = read(fd, buf, sizeof(buf));
    if (r > 0) {
      capture_forward(c, buf, (size_t)r);
      capture_append(c, buf, (size_t)r);
      continue;
    }
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return; /* drained for now; wait for the next readable event */
    }
    break; /* EOF (r == 0) or a hard error */
  }
  capture_finish(c);
}

static void capture_finish(struct td_wl_capture *c) {
  struct td_wl_server *srv = c->srv;
  if (c->read_fd >= 0) {
    if (srv->loop != NULL) {
      (void)td_loop_remove(srv->loop, c->read_fd);
    }
    close(c->read_fd);
    c->read_fd = -1;
  }
  if (c->dest_fd >= 0) {
    close(c->dest_fd);
    c->dest_fd = -1;
  }
  if (!c->overflow && srv->clipboard != NULL && c->data != NULL) {
    (void)td_clipboard_set(srv->clipboard, c->primary, c->mime, c->data,
                           c->len);
  }
  wl_list_remove(&c->link);
  free(c->data);
  free(c);
}

int td_wl_capture_begin(struct td_wl_server *srv, int read_fd, int dest_fd,
                        int primary, const char *mime) {
  if (srv == NULL || srv->loop == NULL || srv->clipboard == NULL ||
      read_fd < 0 || dest_fd < 0 || mime == NULL || mime[0] == '\0') {
    return TD_ERR_INVALID;
  }
  struct td_wl_capture *c = calloc(1, sizeof(*c));
  if (c == NULL) {
    return TD_ERR_NOMEM;
  }
  c->srv = srv;
  c->read_fd = read_fd;
  c->dest_fd = dest_fd;
  c->primary = primary != 0;
  snprintf(c->mime, sizeof(c->mime), "%s", mime);
  c->cap = TD_WL_CAPTURE_INIT_CAP;
  c->data = malloc(c->cap);
  if (c->data == NULL) {
    free(c);
    return TD_ERR_NOMEM;
  }
  /* Non-blocking so the callback never stalls on a partially written pipe. */
  int flags = fcntl(read_fd, F_GETFL, 0);
  if (flags >= 0) {
    (void)fcntl(read_fd, F_SETFL, flags | O_NONBLOCK);
  }
  if (td_loop_add(srv->loop, read_fd, EPOLLIN, capture_ready, c) != TD_OK) {
    if (flags >= 0) {
      (void)fcntl(read_fd, F_SETFL, flags); /* restore for the sync fallback */
    }
    free(c->data);
    free(c);
    return TD_ERR_IO;
  }
  wl_list_insert(&srv->captures, &c->link);
  return TD_OK;
}

void td_wl_captures_flush(struct td_wl_server *srv) {
  if (srv == NULL) {
    return;
  }
  struct td_wl_capture *c;
  struct td_wl_capture *tmp;
  wl_list_for_each_safe(c, tmp, &srv->captures, link) { capture_finish(c); }
}