/* td-tmsystem-test-util.h — exec helpers for the td-tmsystem CLI tests. */
#ifndef TD_TMSYSTEM_TEST_UTIL_H
#define TD_TMSYSTEM_TEST_UTIL_H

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

static inline int tmsys_run_input(char *const argv[], const char *input,
                                  char *out, size_t cap, int *status) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tmsystem test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmsystem", dir);
  if (n < 0 || (size_t)n >= sizeof(bin)) {
    return -1;
  }
  int fds[2];
  int in[2] = {-1, -1};
  if (pipe(fds) != 0) {
    return -1;
  }
  if (input != NULL && pipe(in) != 0) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    if (input != NULL) {
      close(in[0]);
      close(in[1]);
    }
    return -1;
  }
  if (pid == 0) {
    close(fds[0]);
    if (input != NULL) {
      close(in[1]);
      if (dup2(in[0], STDIN_FILENO) < 0) {
        _exit(127);
      }
      close(in[0]);
    }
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
  if (input != NULL) {
    close(in[0]);
    size_t in_len = strlen(input);
    size_t written = 0;
    while (written < in_len) {
      ssize_t w = write(in[1], input + written, in_len - written);
      if (w < 0) {
        if (errno == EINTR) {
          continue;
        }
        break; /* child exited early: ignore EPIPE */
      }
      written += (size_t)w;
    }
    close(in[1]);
  }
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

static inline int tmsys_run(char *const argv[], char *out, size_t cap,
                            int *status) {
  return tmsys_run_input(argv, NULL, out, cap, status);
}


/* --- loopback API server helpers ---------------------------------- */

typedef struct {
  pid_t pid;
  int port;
} tmsys_server;

static inline int tmsys_start_server(tmsys_server *srv, const char *data_dir,
                                     const char *files_root,
                                     const char *tool_root) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tmsystem", dir);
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
    char *args[] = {bin, "--serve", "0", (char *)data_dir,
                    (char *)files_root, (char *)tool_root, NULL};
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
  if (sscanf(line, "port=%d", &port) != 1 || port <= 0) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return -1;
  }
  srv->pid = pid;
  srv->port = port;
  return 0;
}

static inline void tmsys_stop_server(tmsys_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static inline int tmsys_http_ex(int port, const char *method, const char *path,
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

static inline int tmsys_http(int port, const char *method, const char *path,
                             const char *body, char *resp, size_t cap,
                             int *status) {
  return tmsys_http_ex(port, method, path, NULL, body, resp, cap, status);
}

#endif /* TD_TMSYSTEM_TEST_UTIL_H */
