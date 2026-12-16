/* test-tml-http.c — TML loopback JSON API over a real socket.
 *
 * TML owns launcher rules, not launcher downloads. This image has no JDK and no
 * token exchange, so the test pins two things: the rules match the C models
 * byte for byte, and /api/health refuses to advertise download/auth/java as
 * available. A UI that reads those flags can hide its Play button instead of
 * handing the user a button that cannot work.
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
} tml_server;

static int tml_start(tml_server *srv) {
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

static void tml_stop(tml_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static int tml_http(int port, const char *method, const char *path,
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

static void expect(tml_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(
      tml_http(srv->port, method, path, body, resp, sizeof(resp), &status), 0);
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
  tml_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tml_start(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tml-http: cannot start server\n");
    return 1;
  }

  /* No JDK, no downloader, no token exchange in this image. */
  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"download\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"auth\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"java\":false");

  /* Limits come from the C constants, not from a second copy of the numbers. */
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"nameMax\":80");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"extraArgsMax\":64");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"defaultPort\":25565");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"slowDownStep\":5");

  /* Instance ids: lower/underscore/dash, must not look like a path. */
  expect(&srv, "GET", "/api/instance-id?value=my-world_1", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/instance-id?value=MyWorld", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/instance-id?value=..%2Fetc", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/instance-id", NULL, 400, "\"NO_VALUE\"");

  /* Names are trimmed, and a trimmed-to-empty name is refused. */
  expect(&srv, "GET", "/api/instance-name?value=%20%20My%20World%20%20", NULL,
         200, "\"name\":\"My World\"");
  expect(&srv, "GET", "/api/instance-name?value=%20%20", NULL, 200,
         "\"valid\":false");

  /* Memory canonicalisation: 4g -> 4G and exactly 4 GiB in bytes. */
  expect(&srv, "GET", "/api/memory?value=4g", NULL, 200,
         "\"bytes\":4294967296");
  expect(&srv, "GET", "/api/memory?value=4g", NULL, 200,
         "\"canonical\":\"4G\"");
  expect(&srv, "GET", "/api/memory?value=0G", NULL, 200, "\"valid\":false");
  expect(&srv, "GET", "/api/memory?value=4X", NULL, 200, "\"valid\":false");
  expect(&srv, "GET", "/api/memory-pair?min=2G&max=4G", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/memory-pair?min=8G&max=4G", NULL, 200,
         "\"valid\":false");

  /* Java runtime names and the major that a launcher would index by. */
  expect(&srv, "GET", "/api/java?name=21.0.2", NULL, 200, "\"major\":21");
  expect(&srv, "GET", "/api/java?name=jdk-21", NULL, 200, "\"major\":0");
  expect(&srv, "GET", "/api/java?name=JDK", NULL, 200, "\"valid\":false");

  /* Modrinth refs must be slugs, not paths. */
  expect(&srv, "GET", "/api/modrinth-ref?value=fabric-api", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/modrinth-ref?value=%2Fetc%2Fpasswd", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/search-limit?limit=25", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/search-limit?limit=101", NULL, 200,
         "\"valid\":false");

  /* Hashes are exact-length hex; the length is the only thing distinguishing
   * a digest from a truncated one. */
  char path[512];
  snprintf(path, sizeof(path), "/api/hash?kind=sha1&value=%s",
           "0123456789abcdef0123456789abcdef01234567");
  expect(&srv, "GET", path, NULL, 200, "\"valid\":true");
  snprintf(path, sizeof(path), "/api/hash?kind=sha1&value=%s",
           "0123456789abcdef0123456789abcdef0123456");
  expect(&srv, "GET", path, NULL, 200, "\"valid\":false");
  snprintf(path, sizeof(path), "/api/hash?kind=sha512&value=%s",
           "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
           "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
  expect(&srv, "GET", path, NULL, 200, "\"valid\":true");
  expect(&srv, "GET", "/api/hash?kind=md5&value=x", NULL, 400,
         "\"UNKNOWN_KIND\"");

  /* Device flow expiry is a millisecond comparison, not a second one. */
  expect(&srv, "GET", "/api/device-expired?now=2000&expiresAt=1000", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/device-expired?now=1000&expiresAt=2000", NULL, 200,
         "\"valid\":false");

  /* Instance metadata: only fabric + minecraft-bundled are accepted. */
  expect(&srv, "POST", "/api/instance-meta",
         "{\"type\":\"client\",\"loader\":\"fabric\",\"java\":"
         "\"minecraft-bundled\",\"port\":25565,\"eula\":1}",
         200, "\"valid\":true");
  expect(&srv, "POST", "/api/instance-meta",
         "{\"type\":\"server\",\"loader\":\"forge\",\"java\":"
         "\"minecraft-bundled\",\"port\":25565,\"eula\":1}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/instance-meta",
         "{\"type\":\"client\",\"loader\":\"fabric\",\"java\":"
         "\"minecraft-bundled\",\"port\":0,\"eula\":1}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/instance-meta",
         "{\"type\":\"client\",\"loader\":\"fabric\",\"java\":"
         "\"minecraft-bundled\",\"port\":25565,\"eula\":2}",
         200, "\"valid\":false");

  /* Extra JVM args: blank and control characters are refused, not trimmed. */
  expect(&srv, "POST", "/api/extra-args",
         "{\"args\":[\"-XX:+UseG1GC\",\"-Dfoo=bar\"]}", 200, "\"valid\":true");
  expect(&srv, "POST", "/api/extra-args", "{\"args\":[\"   \"]}", 200,
         "\"valid\":false");
  expect(&srv, "POST", "/api/extra-args", "{\"args\":[1,2]}", 200,
         "\"valid\":false");
  expect(&srv, "POST", "/api/extra-args", "{}", 200, "\"valid\":false");

  /* Java pick returns the index of the highest major, which is what the
   * launcher needs to map back to a runtime it has on disk. */
  expect(&srv, "POST", "/api/java-pick", "{\"majors\":[17,21,8]}", 200,
         "\"index\":1");
  expect(&srv, "POST", "/api/java-pick", "{\"majors\":[]}", 200,
         "\"valid\":false");
  expect(&srv, "POST", "/api/java-pick", "{\"majors\":[-1]}", 200,
         "\"valid\":false");

  /* Device-code state machine: defaults, slow_down step, terminal states. */
  expect(&srv, "POST", "/api/device-start", "{\"expiresIn\":0,\"interval\":0}",
         200, "\"expiresIn\":900");
  expect(&srv, "POST", "/api/device-start", "{\"expiresIn\":0,\"interval\":0}",
         200, "\"interval\":5");
  expect(&srv, "POST", "/api/device-start",
         "{\"expiresIn\":120,\"interval\":9}", 200, "\"expiresIn\":120");
  expect(&srv, "POST", "/api/device-poll",
         "{\"error\":\"authorization_pending\",\"interval\":5}", 200,
         "\"status\":\"pending\"");
  expect(&srv, "POST", "/api/device-poll", "{\"interval\":5}", 200,
         "\"status\":\"pending\"");
  expect(&srv, "POST", "/api/device-poll",
         "{\"error\":\"slow_down\",\"interval\":5}", 200, "\"interval\":10");
  expect(&srv, "POST", "/api/device-poll",
         "{\"error\":\"expired_token\",\"interval\":5}", 200,
         "\"status\":\"expired\"");
  expect(&srv, "POST", "/api/device-poll",
         "{\"error\":\"authorization_declined\"}", 200,
         "\"status\":\"declined\"");
  expect(&srv, "POST", "/api/device-poll", "{\"error\":\"boom\"}", 200,
         "\"status\":\"failed\"");

  /* Verb and path guards: the path exists, so the verb is what is wrong. */
  expect(&srv, "GET", "/api/instance-meta", NULL, 405, "\"METHOD\"");
  expect(&srv, "POST", "/api/health", "{}", 405, "\"METHOD\"");
  expect(&srv, "DELETE", "/api/health", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"NOT_FOUND\"");
  expect(&srv, "POST", "/api/device-poll", "", 400, "\"EMPTY\"");
  expect(&srv, "POST", "/api/device-poll", "{oops", 400, "\"BAD_JSON\"");
  expect(&srv, "POST", "/api/device-poll", "[1,2]", 400, "\"BAD_JSON\"");

  tml_stop(&srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-tml-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tml-http: ok\n");
  return 0;
}
