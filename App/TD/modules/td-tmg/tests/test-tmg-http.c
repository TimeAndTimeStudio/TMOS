/* test-tmg-http.c — TMG loopback JSON API over a real socket.
 *
 * TMG owns project-relative path rules and the TME/TSL command lines. This
 * image ships no TME and no TSL compiler, so the test pins two things: the
 * rules match the C models, and /api/health refuses to advertise a toolchain.
 * The API must never reach td_tmg_build_run — a route that spawned a process
 * would be a build button that silently does nothing (or worse).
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
} tmg_server;

static int tmg_start(tmg_server *srv) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tmg test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmg", dir);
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

static void tmg_stop(tmg_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static int tmg_http(int port, const char *method, const char *path,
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

static void expect(tmg_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(
      tmg_http(srv->port, method, path, body, resp, sizeof(resp), &status), 0);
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
  tmg_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tmg_start(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tmg-http: cannot start server\n");
    return 1;
  }

  /* No TME, no TSL compiler, no way to run a game in this image. */
  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"tme\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"build\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"run\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"tsl\":false");

  /* Candidate lists and caps come from the C constants. */
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"argvMax\":8");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"argMax\":1024");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"buildCaptureMax\":65536");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"buildTimeoutSec\":300");

  /* Path containment is the security boundary: escaping the project root must
   * never produce a path, in either the `..` or the absolute form. */
  expect(&srv, "GET", "/api/resolve-safe?root=/home/a/proj&rel=src/main.tsl",
         NULL, 200, "\"path\":\"/home/a/proj/src/main.tsl\"");
  expect(&srv, "GET", "/api/resolve-safe?root=/home/a/proj&rel=../../etc/passwd",
         NULL, 200, "\"valid\":false");
  expect(&srv, "GET", "/api/resolve-safe?root=/home/a/proj&rel=/etc/passwd",
         NULL, 200, "\"valid\":false");
  expect(&srv, "GET", "/api/resolve-safe?root=/home/a/proj&rel=./a/../b",
         NULL, 200, "\"path\":\"/home/a/proj/b\"");
  /* A relative root is not a project root. */
  expect(&srv, "GET", "/api/resolve-safe?root=relative&rel=x", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/resolve-safe?root=/a", NULL, 400, "\"NO_VALUE\"");

  /* Rename names are a single path component. */
  expect(&srv, "GET", "/api/rename-name?value=main.ts", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/rename-name?value=.", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/rename-name?value=..", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/rename-name?value=a/b", NULL, 200,
         "\"valid\":false");

  /* Project name is the last component, trailing slashes stripped. */
  expect(&srv, "GET", "/api/project-name?path=/home/a/myproj/", NULL, 200,
         "\"name\":\"myproj\"");

  /* A project root needs a TME directory plus a tme or TSL entry. */
  expect(&srv, "GET", "/api/project-root?tmeDir=1&tme=1&tsl=0", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/project-root?tmeDir=1&tme=0&tsl=1", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/project-root?tmeDir=1&tme=0&tsl=0", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/project-root?tmeDir=0&tme=1&tsl=1", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/project-root?tmeDir=x", NULL, 400, "\"BAD_VALUE\"");

  /* The four CLI candidates and three build outputs, in their fixed order. */
  expect(&srv, "GET", "/api/tme-path?path=/p&index=0", NULL, 200,
         "\"path\":\"/p/TME/tme/bin/tme\"");
  expect(&srv, "GET", "/api/tme-path?path=/p/&index=3", NULL, 200,
         "\"path\":\"/p/tme/bin/tme.cmd\"");
  expect(&srv, "GET", "/api/tme-path?path=/p&index=4", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/build-output?path=/p&index=0", NULL, 200,
         "\"path\":\"/p/build/index.html\"");
  expect(&srv, "GET", "/api/build-output?path=/p&index=1", NULL, 200,
         "\"path\":\"/p/dist/index.html\"");
  expect(&srv, "GET", "/api/build-output?path=/p&index=2", NULL, 200,
         "\"path\":\"/p/out/index.html\"");

  /* Tool whitelist. */
  expect(&srv, "GET", "/api/tool?value=pixel", NULL, 200, "\"valid\":true");
  expect(&srv, "GET", "/api/tool?value=tileset", NULL, 200, "\"valid\":true");
  expect(&srv, "GET", "/api/tool?value=editor", NULL, 200, "\"valid\":false");

  /* Build/run argv: the command line a real build would use, not a job. */
  expect(&srv, "POST", "/api/build-args", "{\"cli\":\"/p/tme/bin/tme\"}", 200,
         "\"argv\":[\"/p/tme/bin/tme\",\"build\"]");
  expect(&srv, "POST", "/api/run-args", "{\"cli\":\"/p/tme/bin/tme\"}", 200,
         "\"argv\":[\"/p/tme/bin/tme\",\"run\"]");
  expect(&srv, "POST", "/api/build-args", "{}", 200, "\"NO_CLI\"");
  expect(&srv, "POST", "/api/build-args", "{\"cli\":\"\"}", 200, "\"NO_CLI\"");

  /* TSL argv: `-o` only on build, and only when an output is given. */
  expect(&srv, "POST", "/api/tsl-args",
         "{\"command\":\"build\",\"file\":\"a.tsl\",\"output\":\"a.js\"}", 200,
         "\"argv\":[\"build\",\"a.tsl\",\"-o\",\"a.js\"]");
  expect(&srv, "POST", "/api/tsl-args", "{\"command\":\"check\",\"file\":\"a.tsl\"}",
         200, "\"argv\":[\"check\",\"a.tsl\"]");
  expect(&srv, "POST", "/api/tsl-args",
         "{\"command\":\"build\",\"file\":\"a.tsl\"}", 200,
         "\"argv\":[\"build\",\"a.tsl\"]");
  expect(&srv, "POST", "/api/tsl-args", "{\"command\":\"check\",\"file\":\"a.js\"}",
         200, "\"NOT_TSL\"");
  expect(&srv, "POST", "/api/tsl-args", "{\"command\":\"check\"}", 200,
         "\"NO_FILE\"");
  expect(&srv, "POST", "/api/tsl-args", "{\"file\":\"a.tsl\"}", 200,
         "\"NO_COMMAND\"");

  /* Verb and path guards. */
  expect(&srv, "GET", "/api/build-args", NULL, 405, "\"METHOD\"");
  expect(&srv, "POST", "/api/health", "{}", 405, "\"METHOD\"");
  expect(&srv, "DELETE", "/api/tool", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"NOT_FOUND\"");
  expect(&srv, "POST", "/api/tsl-args", "", 400, "\"EMPTY\"");
  expect(&srv, "POST", "/api/tsl-args", "{oops", 400, "\"BAD_JSON\"");
  expect(&srv, "POST", "/api/tsl-args", "[1]", 400, "\"BAD_JSON\"");

  tmg_stop(&srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmg-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmg-http: ok\n");
  return 0;
}
