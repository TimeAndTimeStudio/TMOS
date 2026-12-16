/* td-http-static.c — path-safe static file serving for the TD app servers.
 *
 * The app bundles ship their web UI under <bundle>/web; each server exposes
 * that directory on loopback for its own runtime.  Only regular files inside
 * the root are served; anything else is a 404 so a bad path can never escape.
 */
#include "td-core.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *ctype(const char *path) {
  const char *dot = strrchr(path, '.');
  if (dot == NULL) {
    return "application/octet-stream";
  }
  if (strcmp(dot, ".html") == 0 || strcmp(dot, ".htm") == 0) {
    return "text/html; charset=utf-8";
  }
  if (strcmp(dot, ".css") == 0) {
    return "text/css; charset=utf-8";
  }
  if (strcmp(dot, ".js") == 0 || strcmp(dot, ".mjs") == 0) {
    return "text/javascript; charset=utf-8";
  }
  if (strcmp(dot, ".json") == 0) {
    return "application/json; charset=utf-8";
  }
  if (strcmp(dot, ".svg") == 0) {
    return "image/svg+xml";
  }
  if (strcmp(dot, ".png") == 0) {
    return "image/png";
  }
  if (strcmp(dot, ".jpg") == 0 || strcmp(dot, ".jpeg") == 0) {
    return "image/jpeg";
  }
  if (strcmp(dot, ".webp") == 0) {
    return "image/webp";
  }
  if (strcmp(dot, ".ico") == 0) {
    return "image/x-icon";
  }
  if (strcmp(dot, ".woff2") == 0) {
    return "font/woff2";
  }
  if (strcmp(dot, ".woff") == 0) {
    return "font/woff";
  }
  return "application/octet-stream";
}

static int write_all(int fd, const char *data, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t w = send(fd, data + done, len - done, 0);
    if (w <= 0) {
      return -1;
    }
    done += (size_t)w;
  }
  return 0;
}

int td_http_static_serve(int fd, const char *web_root, const char *path) {
  if (fd < 0 || web_root == NULL || web_root[0] == '\0' || path == NULL) {
    return TD_ERR_INVALID;
  }
  if (strstr(path, "..") != NULL) {
    return TD_ERR_NOTFOUND;
  }
  const char *rel = path[0] == '/' ? path + 1 : path;
  char rel_buf[2048];
  size_t rel_len = strlen(rel);
  if (rel_len == 0 || rel[rel_len - 1] == '/') {
    int n = snprintf(rel_buf, sizeof(rel_buf), "%sindex.html", rel);
    if (n < 0 || (size_t)n >= sizeof(rel_buf)) {
      return TD_ERR_NOTFOUND;
    }
    rel = rel_buf;
  }
  char root_real[PATH_MAX];
  char file_real[PATH_MAX];
  char file[PATH_MAX];
  if (realpath(web_root, root_real) == NULL) {
    return TD_ERR_NOTFOUND;
  }
  int n = snprintf(file, sizeof(file), "%s/%s", web_root, rel);
  if (n < 0 || (size_t)n >= sizeof(file) || realpath(file, file_real) == NULL) {
    return TD_ERR_NOTFOUND;
  }
  size_t root_len = strlen(root_real);
  if (strncmp(file_real, root_real, root_len) != 0 ||
      file_real[root_len] != '/') {
    return TD_ERR_NOTFOUND;
  }
  int in = open(file_real, O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    return TD_ERR_NOTFOUND;
  }
  struct stat st;
  if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
      (unsigned long long)st.st_size > 64ull * 1024ull * 1024ull) {
    close(in);
    return TD_ERR_NOTFOUND;
  }
  size_t len = (size_t)st.st_size;
  char head[512];
  int hn = snprintf(head, sizeof(head),
                    "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                    "Content-Length: %zu\r\nCache-Control: no-cache\r\n"
                    "X-Content-Type-Options: nosniff\r\nConnection: close\r\n"
                    "\r\n",
                    ctype(file_real), len);
  int rc = hn > 0 && (size_t)hn < sizeof(head) && write_all(fd, head, (size_t)hn) == 0
               ? TD_OK
               : TD_ERR_IO;
  if (rc == TD_OK) {
    char buf[65536];
    size_t left = len;
    while (left > 0) {
      ssize_t r = read(in, buf, left < sizeof(buf) ? left : sizeof(buf));
      if (r <= 0) {
        rc = TD_ERR_IO;
        break;
      }
      if (write_all(fd, buf, (size_t)r) != 0) {
        rc = TD_ERR_IO;
        break;
      }
      left -= (size_t)r;
    }
  }
  close(in);
  return rc;
}
