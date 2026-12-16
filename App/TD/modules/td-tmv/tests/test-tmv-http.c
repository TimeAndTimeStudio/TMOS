/* test-tmv-http.c — TMV loopback JSON API over a real socket.
 *
 * These checks cover the editor's shared rules as seen by the UI: geometry,
 * timing, overlap, attribute ranges and freeze clamps. The API deliberately
 * reports `encode:false`, so the test also pins that the server does not claim
 * a capability this image lacks.
 */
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
#include <unistd.h>

#include "test.h"

typedef struct {
  pid_t pid;
  int port;
} tmv_server;

static int tmv_start(tmv_server *srv) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tmv test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmv", dir);
  if (n < 0 || (size_t)n >= sizeof(bin)) {
    return -1;
  }
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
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

static void tmv_stop(tmv_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static int tmv_http(int port, const char *method, const char *path,
                    const char *body, char *resp, size_t cap, int *status) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  struct timeval tv = {.tv_sec = 10, .tv_usec = 0};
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
                   "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                   "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                   method, path, port, body_len);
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

static void expect(tmv_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(
      tmv_http(srv->port, method, path, body, resp, sizeof(resp), &status), 0);
  if (status != want_status || (want != NULL && strstr(resp, want) == NULL)) {
    fprintf(stderr, "http %s %s status=%d want=%d body=%.400s\n", method, path,
            status, want_status, resp);
  }
  CHECK_EQ_INT(status, want_status);
  if (want != NULL) {
    CHECK(strstr(resp, want) != NULL);
  }
}

int main(void) {
  tmv_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tmv_start(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tmv-http: cannot start server\n");
    return 1;
  }

  /* The UI must not offer export when the image cannot encode. */
  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"encode\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"fps\":60");

  /* Bounds come from the C models, so the UI does not duplicate the table. */
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"scale\":[0.01,8]");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"textSize\":[8,512]");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"width\":1080");

  /* Freeze clamps: default 3 s / 60 s, clamped into 0.1..600 and 60..600. */
  expect(&srv, "GET", "/api/freeze", NULL, 200, "\"seconds\":3");
  expect(&srv, "GET", "/api/freeze?seconds=1000", NULL, 200, "\"seconds\":600");
  expect(&srv, "GET", "/api/freeze?seconds=0.001", NULL, 200, "\"seconds\":0.1");
  expect(&srv, "GET", "/api/freeze?source=5", NULL, 200, "\"source\":60");
  expect(&srv, "GET", "/api/freeze?source=9000", NULL, 200, "\"source\":600");

  /* end = start + out - in */
  expect(&srv, "GET", "/api/clip-end?start=10&in=2&out=7.5", NULL, 200,
         "\"end\":15.5");
  expect(&srv, "GET", "/api/clip-end?start=10&in=2", NULL, 400, "\"INVALID\"");

  /* A clean 1080p timeline validates and reports its length. */
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5},{\"start\":5,\"in\":0,\"out\":3}]]}",
         200, "\"valid\":true");
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5},{\"start\":5,\"in\":0,\"out\":3}]]}",
         200, "\"duration\":8");
  /* Vertical is the other accepted geometry. */
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1080,\"height\":1920,\"tracks\":[]}", 200,
         "\"valid\":true");

  /* Same-track clips may not overlap. */
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5},{\"start\":2,\"in\":0,\"out\":1}]]}",
         200, "\"OVERLAP\"");
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5},{\"start\":2,\"in\":0,\"out\":1}]]}",
         200, "\"valid\":false");

  /* Geometry and attribute ranges, each reported separately. */
  expect(&srv, "POST", "/api/validate",
         "{\"width\":800,\"height\":600,\"tracks\":[]}", 200, "\"SIZE\"");
  expect(&srv, "POST", "/api/validate",
         "{\"tracks\":[]}", 200, "\"NO_SIZE\"");
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5,\"opacity\":9}]]}",
         200, "\"ATTRS\"");
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":0,\"out\":5,\"textSize\":9999}]]}",
         200, "\"TEXT\"");
  /* out <= in is not a clip. */
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":"
         "[[{\"start\":0,\"in\":5,\"out\":5}]]}",
         200, "\"TIMING\"");

  /* Malformed bodies are rejected, not half-parsed. */
  expect(&srv, "POST", "/api/validate", "", 400, "\"EMPTY\"");
  expect(&srv, "POST", "/api/validate", "{oops", 400, "\"BAD_JSON\"");
  expect(&srv, "POST", "/api/validate", "{\"width\":1920}", 400,
         "\"NO_TRACKS\"");
  expect(&srv, "POST", "/api/validate",
         "{\"width\":1920,\"height\":1080,\"tracks\":[{}]}", 400,
         "\"BAD_TRACK\"");

  /* Method and route guards. */
  expect(&srv, "GET", "/api/validate", NULL, 405, "\"METHOD\"");
  expect(&srv, "POST", "/api/health", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"NOT_FOUND\"");

  tmv_stop(&srv);
  return g_failures == 0 ? 0 : 1;
}
