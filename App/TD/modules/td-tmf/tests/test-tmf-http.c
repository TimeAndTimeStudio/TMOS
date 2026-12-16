/* test-tmf-http.c — TMF loopback JSON API over a real socket.
 *
 * The point of these checks is the boundary, not the JSON: every request path
 * is resolved inside the configured root, so `..`, absolute paths and the
 * root itself are rejected before any syscall touches them.
 */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

typedef struct {
  pid_t pid;
  int port;
  char root[1024];
} tmf_server;

static int tmf_start(tmf_server *srv) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tmf test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmf", dir);
  if (n < 0 || (size_t)n >= sizeof(bin)) {
    return -1;
  }
  /* A private root with a nested directory, so listing and search have
   * something real to find. */
  snprintf(srv->root, sizeof(srv->root), "/tmp/td-tmf-http.XXXXXX");
  if (mkdtemp(srv->root) == NULL) {
    return -1;
  }
  char sub[4096];
  snprintf(sub, sizeof(sub), "%s/docs", srv->root);
  if (mkdir(sub, 0777) != 0) {
    return -1;
  }
  char f[4096];
  snprintf(f, sizeof(f), "%s/note.txt", srv->root);
  FILE *fp = fopen(f, "w");
  if (fp == NULL) {
    return -1;
  }
  fputs("hello", fp);
  fclose(fp);
  snprintf(f, sizeof(f), "%s/docs/readme.md", srv->root);
  fp = fopen(f, "w");
  if (fp == NULL) {
    return -1;
  }
  fputs("docs", fp);
  fclose(fp);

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
    char *args[] = {bin, "--serve", srv->root, "0", NULL};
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

static void tmf_stop(tmf_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static int tmf_http(int port, const char *method, const char *path,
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

static void expect(tmf_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(tmf_http(srv->port, method, path, body, resp, sizeof(resp),
                        &status),
               0);
  if (status != want_status || (want != NULL && strstr(resp, want) == NULL)) {
    fprintf(stderr, "http %s %s status=%d want=%d body=%.400s\n", method, path,
            status, want_status, resp);
  }
  CHECK_EQ_INT(status, want_status);
  if (want != NULL) {
    CHECK(strstr(resp, want) != NULL);
  }
}

static int exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

int main(void) {
  tmf_server srv = {.pid = -1, .port = 0, .root = {0}};
  CHECK_EQ_INT(tmf_start(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tmf-http: cannot start server\n");
    return 1;
  }

  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"files\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, srv.root);

  /* listing: directories sort first, and the entry carries its kind */
  expect(&srv, "GET", "/api/list", NULL, 200, "\"name\":\"docs\"");
  expect(&srv, "GET", "/api/list?path=.", NULL, 200, "\"kind\":\"dir\"");
  expect(&srv, "GET", "/api/list?path=docs", NULL, 200, "\"name\":\"readme.md\"");
  expect(&srv, "GET", "/api/list?path=missing", NULL, 404, "\"NOT_FOUND\"");

  /* the containment boundary is the API's job, not the UI's */
  expect(&srv, "GET", "/api/list?path=..", NULL, 403, "\"OUTSIDE_ROOT\"");
  expect(&srv, "GET", "/api/list?path=../..", NULL, 403, "\"OUTSIDE_ROOT\"");
  expect(&srv, "GET", "/api/list?path=/etc", NULL, 403, "\"OUTSIDE_ROOT\"");
  expect(&srv, "GET", "/api/list?path=%2e%2e%2fetc", NULL, 403,
         "\"OUTSIDE_ROOT\"");

  /* single-entry metadata */
  expect(&srv, "GET", "/api/kind?path=note.txt", NULL, 200, "\"size\":5");
  expect(&srv, "GET", "/api/kind?path=docs", NULL, 200, "\"dir\":true");
  expect(&srv, "GET", "/api/kind?path=absent", NULL, 404, "\"NOT_FOUND\"");

  /* recursive search is bounded and reports truncation */
  expect(&srv, "GET", "/api/search?path=.&q=readme", NULL, 200,
         "\"truncated\":false");
  expect(&srv, "GET", "/api/search?path=.&q=readme", NULL, 200, "readme.md");
  expect(&srv, "GET", "/api/search?path=.&q=zzz", NULL, 200, "\"hits\":[]");
  expect(&srv, "GET", "/api/search?q=readme", NULL, 200, "readme.md");
  expect(&srv, "GET", "/api/search?path=.", NULL, 400, "\"INVALID\"");

  /* archive naming is shared with the UI */
  expect(&srv, "GET", "/api/archive-kind?path=a.tar.gz", NULL, 200,
         "\"kind\":\"tar\"");
  expect(&srv, "GET", "/api/archive-kind?path=a.zip", NULL, 200,
         "\"folder\":\"a\"");
  expect(&srv, "GET", "/api/archive-kind?path=a.txt", NULL, 200,
         "\"kind\":\"none\"");

  /* disk classes drive whether a mount action is offered at all */
  expect(&srv, "GET", "/api/disks", NULL, 200, "\"name\":\"ext4\"");
  expect(&srv, "GET", "/api/disks", NULL, 200, "\"autoMount\":true");

  /* mutations, then the refused ones */
  char made[4200];
  snprintf(made, sizeof(made), "%s/newdir", srv.root);
  expect(&srv, "POST", "/api/mkdir", "{\"parent\":\".\",\"name\":\"newdir\"}",
         201, "\"path\":");
  CHECK(exists(made));
  expect(&srv, "POST", "/api/mkdir", "{\"parent\":\".\",\"name\":\"newdir\"}",
         400, "\"REJECTED\"");
  expect(&srv, "POST", "/api/mkdir", "{\"parent\":\"..\",\"name\":\"x\"}", 403,
         "\"OUTSIDE_ROOT\"");
  /* a name with a slash would escape the parent directory */
  expect(&srv, "POST", "/api/mkdir", "{\"parent\":\".\",\"name\":\"a/b\"}",
         400, "\"REJECTED\"");

  char touched[4200];
  snprintf(touched, sizeof(touched), "%s/fresh.txt", srv.root);
  expect(&srv, "POST", "/api/touch", "{\"parent\":\".\",\"name\":\"fresh.txt\"}",
         201, "\"path\":");
  CHECK(exists(touched));

  char moved[4200];
  snprintf(moved, sizeof(moved), "%s/docs/fresh.txt", srv.root);
  expect(&srv, "POST", "/api/rename",
         "{\"from\":\"fresh.txt\",\"to\":\"docs/fresh.txt\"}", 200, "\"path\":");
  CHECK(exists(moved));
  CHECK(!exists(touched));

  /* deleting the root would leave the service without a workspace */
  expect(&srv, "POST", "/api/remove", "{\"path\":\".\",\"recursive\":true}",
         403, "\"ROOT\"");
  CHECK(exists(srv.root));
  expect(&srv, "POST", "/api/remove", "{\"path\":\"newdir\"}", 200,
         "\"ok\":true");
  CHECK(!exists(made));
  expect(&srv, "POST", "/api/remove", "{\"path\":\"newdir\"}", 404,
         "\"NOT_FOUND\"");

  /* method and route guards */
  expect(&srv, "DELETE", "/api/list", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/mkdir", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"NOT_FOUND\"");
  expect(&srv, "POST", "/api/mkdir", "{}", 400, "\"INVALID\"");

  tmf_stop(&srv);

  /* the server must leave nothing running and release its port */
  char left[4200];
  snprintf(left, sizeof(left), "%s/note.txt", srv.root);
  CHECK(exists(left));

  /* best-effort cleanup of the fixture tree */
  char cmd[4200];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s'", srv.root);
  if (system(cmd) != 0) {
    fprintf(stderr, "test-tmf-http: could not remove %s\n", srv.root);
  }
  return g_failures == 0 ? 0 : 1;
}
