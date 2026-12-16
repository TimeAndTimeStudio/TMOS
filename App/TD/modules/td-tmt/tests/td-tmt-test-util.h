/* td-tmt-test-util.h — exec helpers for the td-tmt CLI tests. */
#ifndef TD_TMT_TEST_UTIL_H
#define TD_TMT_TEST_UTIL_H

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static inline int tmt_run(char *const argv[], char *out, size_t cap, int *status) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tmt test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmt", dir);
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

/* --- loopback API server helpers ---------------------------------- */

typedef struct {
  pid_t pid;
  int port;
} tmt_server;

static inline int tmt_start_server(tmt_server *srv) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmt", dir);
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
    char *args[] = {bin, "--serve", "0", NULL};
    execv(bin, args);
    _exit(127);
  }
  close(fds[1]);
  char line[128];
  size_t used = 0;
  for (;;) {
    char c;
    ssize_t r = read(fds[0], &c, 1);
    if (r <= 0) {
      close(fds[0]);
      kill(pid, SIGKILL);
      waitpid(pid, NULL, 0);
      return -1;
    }
    line[used++] = c;
    if (c == '\n' || used + 1 >= sizeof(line)) {
      break;
    }
  }
  line[used] = '\0';
  close(fds[0]);
  int port = -1;
  if (sscanf(line, "listening=%d", &port) != 1 || port <= 0) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return -1;
  }
  srv->pid = pid;
  srv->port = port;
  return 0;
}

static inline void tmt_stop_server(tmt_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static inline int tmt_http_ex(int port, const char *method, const char *path,
                              const char *headers, const char *body,
                              char *resp, size_t cap, int *status) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  struct timeval tv;
  tv.tv_sec = 10;
  tv.tv_usec = 0;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  size_t body_len = body != NULL ? strlen(body) : 0;
  char head[1024];
  int n = snprintf(head, sizeof(head),
                   "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n%s"
                   "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                   method, path, port, headers != NULL ? headers : "", body_len);
  if (n < 0 || (size_t)n >= sizeof(head)) {
    close(fd);
    return -1;
  }
  size_t sent = 0;
  while (sent < (size_t)n) {
    ssize_t w = send(fd, head + sent, (size_t)n - sent, 0);
    if (w <= 0) {
      close(fd);
      return -1;
    }
    sent += (size_t)w;
  }
  sent = 0;
  while (sent < body_len) {
    ssize_t w = send(fd, body + sent, body_len - sent, 0);
    if (w <= 0) {
      close(fd);
      return -1;
    }
    sent += (size_t)w;
  }
  size_t used = 0;
  for (;;) {
    ssize_t r = recv(fd, resp + used, cap - 1 - used, 0);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
    if (used + 1 >= cap) {
      break;
    }
  }
  resp[used] = '\0';
  close(fd);
  *status = 0;
  sscanf(resp, "HTTP/1.1 %d", status);
  char *sep = strstr(resp, "\r\n\r\n");
  if (sep != NULL) {
    memmove(resp, sep + 4, strlen(sep + 4) + 1);
  }
  return 0;
}

static inline int tmt_http(int port, const char *method, const char *path,
                           const char *body, char *resp, size_t cap,
                           int *status) {
  return tmt_http_ex(port, method, path, NULL, body, resp, cap, status);
}

/* --- deferred SSE client (for input-while-streaming tests) ---------- */

typedef struct {
  int fd;
  char buf[65536];
  size_t len;
} tmt_stream;

/* Send GET path and keep the socket open without reading the response. */
static inline int tmt_stream_open(tmt_stream *st, int port, const char *path,
                                  const char *headers) {
  memset(st, 0, sizeof(*st));
  st->fd = -1;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  struct timeval tv;
  tv.tv_sec = 5;
  tv.tv_usec = 0;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  char head[1024];
  int n = snprintf(head, sizeof(head),
                   "GET %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n%s"
                   "Content-Length: 0\r\nConnection: close\r\n\r\n",
                   path, port, headers != NULL ? headers : "");
  if (n < 0 || (size_t)n >= sizeof(head)) {
    close(fd);
    return -1;
  }
  size_t sent = 0;
  while (sent < (size_t)n) {
    ssize_t w = send(fd, head + sent, (size_t)n - sent, 0);
    if (w <= 0) {
      close(fd);
      return -1;
    }
    sent += (size_t)w;
  }
  st->fd = fd;
  return 0;
}

/* Read until needle appears in the accumulated response, or timeout_ms. */
static inline int tmt_stream_wait(tmt_stream *st, const char *needle,
                                  int timeout_ms) {
  if (st->fd < 0) {
    return -1;
  }
  struct timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (;;) {
    if (strstr(st->buf, needle) != NULL) {
      return 0;
    }
    ssize_t r = recv(st->fd, st->buf + st->len, sizeof(st->buf) - 1 - st->len, 0);
    if (r > 0) {
      st->len += (size_t)r;
      st->buf[st->len] = '\0';
      if (strstr(st->buf, needle) != NULL) {
        return 0;
      }
      if (st->len + 1 >= sizeof(st->buf)) {
        return -1;
      }
    } else if (r == 0) {
      return -1;
    } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
      return -1;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long elapsed = (now.tv_sec - start.tv_sec) * 1000L +
                   (now.tv_nsec - start.tv_nsec) / 1000000L;
    if (elapsed >= timeout_ms) {
      return -1;
    }
  }
}

static inline void tmt_stream_close(tmt_stream *st) {
  if (st->fd >= 0) {
    close(st->fd);
    st->fd = -1;
  }
}

#endif /* TD_TMT_TEST_UTIL_H */
