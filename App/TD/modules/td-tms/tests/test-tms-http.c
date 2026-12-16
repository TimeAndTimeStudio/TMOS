/* test-tms-http.c — TMS loopback JSON API over a real socket.
 *
 * TMS plans ffmpeg/scrcpy invocations but this image ships neither binary, so
 * the test pins two things: that the settings layer agrees with the C models,
 * and that a plan is reported as a plan (`valid`, `run`, `argv`) rather than a
 * job that supposedly started.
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
} tms_server;

static int tms_start(tms_server *srv) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  if (dir == NULL) {
    fprintf(stderr, "td-tms test: TD_TEST_MODULE_DIR is not set\n");
    return -1;
  }
  char bin[4096];
  int n = snprintf(bin, sizeof(bin), "%s/build/td-tms", dir);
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

static void tms_stop(tms_server *srv) {
  if (srv->pid > 0) {
    kill(srv->pid, SIGTERM);
    waitpid(srv->pid, NULL, 0);
    srv->pid = -1;
  }
}

static int tms_http(int port, const char *method, const char *path,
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

static void expect(tms_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(
      tms_http(srv->port, method, path, body, resp, sizeof(resp), &status), 0);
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
  tms_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tms_start(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tms-http: cannot start server\n");
    return 1;
  }

  /* Neither tool is installed, so the UI must not be told they are. */
  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"encode\":false");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"scrcpy\":false");

  /* The locked stream settings come from the C constants. */
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"streamBitrateKbps\":4500");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"scrcpyMaxBitrate\":50000000");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"kinds\":[\"capture\"");
  expect(&srv, "GET", "/api/limits", NULL, 200, "\"height\":[32,2160]");

  /* RTMP normalisation: trim, blank is "unset", wrong scheme is refused. */
  expect(&srv, "GET", "/api/rtmp?url=%20rtmp://a/live/key%20", NULL, 200,
         "\"rtmp\":\"rtmp://a/live/key\"");
  expect(&srv, "GET", "/api/rtmp?url=%20rtmp://a/live/key%20", NULL, 200,
         "\"unset\":false");
  expect(&srv, "GET", "/api/rtmp?url=", NULL, 200, "\"unset\":true");
  expect(&srv, "GET", "/api/rtmp?url=http://x/y", NULL, 200, "\"SCHEME\"");
  expect(&srv, "GET", "/api/rtmp?url=rtmps://h/k", NULL, 200, "\"valid\":true");
  expect(&srv, "GET", "/api/rtmp", NULL, 400, "\"NO_URL\"");

  /* VAAPI device: only renderD<digits>. */
  expect(&srv, "GET", "/api/vaapi?device=/dev/dri/renderD128", NULL, 200,
         "\"valid\":true");
  expect(&srv, "GET", "/api/vaapi?device=/dev/dri/card0", NULL, 200,
         "\"valid\":false");
  expect(&srv, "GET", "/api/vaapi?device=/dev/dri/renderD", NULL, 200,
         "\"valid\":false");

  /* Encoder config is locked to 4500 kbps and fps 30|60. */
  expect(&srv, "GET",
         "/api/stream-config?encoder=h264_vaapi&width=1920&height=1080&fps=60"
         "&bitrate=4500",
         NULL, 200, "\"valid\":true");
  expect(&srv, "GET",
         "/api/stream-config?encoder=h264_vaapi&width=1920&height=1080&fps=59"
         "&bitrate=4500",
         NULL, 200, "\"valid\":false");
  expect(&srv, "GET",
         "/api/stream-config?encoder=h264_vaapi&width=1920&height=1080&fps=60"
         "&bitrate=6000",
         NULL, 200, "\"valid\":false");
  expect(&srv, "GET",
         "/api/stream-config?encoder=h264_vaapi&width=1920&height=1080&fps=60",
         NULL, 400, "\"INVALID\"");

  /* Phone scene: the default is valid; an over-large bitrate is clamped. */
  expect(&srv, "GET", "/api/phone", NULL, 200, "\"width\":360");
  expect(&srv, "POST", "/api/phone",
         "{\"serial\":\"ABC\",\"bitrate\":99000000,\"width\":400,"
         "\"height\":700}",
         200, "\"bitrate\":50000000");
  expect(&srv, "POST", "/api/phone",
         "{\"serial\":\"ABC\",\"bitrate\":99000000}", 200, "\"valid\":true");
  /* A serial with whitespace is refused, and the reply still shows the scene. */
  expect(&srv, "POST", "/api/phone", "{\"serial\":\"a b\",\"bitrate\":1000}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/phone", "{\"serial\":\"a b\"}", 200,
         "\"serial\":\"a b\"");

  /* Overlay: enabled needs a URL, crops must sum below 1 per axis. */
  expect(&srv, "POST", "/api/overlay",
         "{\"name\":\"cam\",\"url\":\"https://x/cam\",\"enabled\":1}", 200,
         "\"valid\":true");
  expect(&srv, "POST", "/api/overlay", "{\"enabled\":1}", 200,
         "\"valid\":false");
  expect(&srv, "POST", "/api/overlay",
         "{\"name\":\"c\",\"url\":\"ftp://x/c\",\"enabled\":1}", 200,
         "\"valid\":false");
  expect(&srv, "POST", "/api/overlay",
         "{\"name\":\"c\",\"url\":\"https://x/c\",\"enabled\":1,"
         "\"cropLeft\":0.6,\"cropRight\":0.5}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/overlay",
         "{\"name\":\"c\",\"url\":\"https://x/c\",\"enabled\":1,"
         "\"cropLeft\":0.2,\"cropRight\":0.2}",
         200, "\"valid\":true");

  /* Recording probe: 1920×1080 h264 60 fps for more than 0.2 s. */
  expect(&srv, "POST", "/api/recording",
         "{\"codec\":\"h264\",\"width\":1920,\"height\":1080,\"fps\":60,"
         "\"duration\":5,\"hasVideo\":1,\"hasAudio\":1,\"audioRequired\":1}",
         200, "\"valid\":true");
  expect(&srv, "POST", "/api/recording",
         "{\"codec\":\"h264\",\"width\":1920,\"height\":1080,\"fps\":60,"
         "\"duration\":5,\"hasVideo\":1,\"hasAudio\":0,\"audioRequired\":1}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/recording",
         "{\"codec\":\"h264\",\"width\":1920,\"height\":1080,\"fps\":30,"
         "\"duration\":5,\"hasVideo\":1}",
         200, "\"valid\":false");
  expect(&srv, "POST", "/api/recording",
         "{\"codec\":\"h264\",\"width\":1920,\"height\":1080,\"fps\":60,"
         "\"duration\":0.1,\"hasVideo\":1}",
         200, "\"valid\":false");

  /* A capture plan is the real 70-argument command line. */
  const char *capture =
      "{\"kind\":\"capture\",\"width\":1920,\"height\":1080,\"fps\":60,"
      "\"bitrate\":4500,\"device\":\"/dev/dri/renderD128\","
      "\"rtmp\":\"rtmp://a/live/key\"}";
  expect(&srv, "POST", "/api/plan", capture, 200, "\"valid\":true");
  expect(&srv, "POST", "/api/plan", capture, 200,
         "\"-vaapi_device\",\"/dev/dri/renderD128\"");
  expect(&srv, "POST", "/api/plan", capture, 200, "\"rtmp://a/live/key\"");
  expect(&srv, "POST", "/api/plan", capture, 200, "\"run\":\"ffmpeg\"");
  /* Wrong bitrate makes the plan invalid, not an error. */
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"capture\",\"width\":1920,\"height\":1080,\"fps\":60,"
         "\"bitrate\":999,\"device\":\"/dev/dri/renderD128\","
         "\"rtmp\":\"rtmp://a/live/key\"}",
         200, "\"valid\":false");
  /* A device that is not a render node is refused. */
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"capture\",\"width\":1920,\"height\":1080,\"fps\":60,"
         "\"bitrate\":4500,\"device\":\"/dev/dri/card0\","
         "\"rtmp\":\"rtmp://a/live/key\"}",
         200, "\"valid\":false");

  /* Audio toggles the audio half of the graph. */
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"record\",\"output\":\"/tmp/r.mkv\",\"audio\":1}", 200,
         "\"-f\",\"s16le\"");
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"record\",\"output\":\"/tmp/r.mkv\",\"audio\":0}", 200,
         "\"valid\":true");
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"record\",\"output\":\"/tmp/r.mkv\",\"audio\":0}", 200,
         "\"argv\":[\"-hide_banner\",\"-loglevel\",\"warning\",\"-nostdin\","
         "\"-nostats\",\"-thread_queue_size\",\"32\",\"-f\",\"matroska\","
         "\"-i\",\"pipe:0\"");
  /* No output path is not a plan. */
  expect(&srv, "POST", "/api/plan", "{\"kind\":\"record\"}", 200,
         "\"valid\":false");

  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"remux\",\"input\":\"a.mkv\",\"output\":\"b.mp4\"}", 200,
         "\"-movflags\",\"+faststart\"");
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"transcode\",\"input\":\"a.mp4\",\"output\":\"b.mp4\","
         "\"device\":\"/dev/dri/renderD128\"}",
         200, "\"h264_vaapi\"");
  /* transcode only requires the /dev/dri/ prefix, which is the model's rule. */
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"transcode\",\"input\":\"a.mp4\",\"output\":\"b.mp4\","
         "\"device\":\"dri/renderD128\"}",
         200, "\"valid\":false");

  /* A scrcpy plan runs scrcpy, not ffmpeg. */
  const char *scrcpy =
      "{\"kind\":\"scrcpy\",\"serial\":\"ABC\","
      "\"remote\":\"/data/local/tmp/scrcpy-server.jar\",\"scid\":\"0123\","
      "\"bitrate\":8000000,\"fps\":60,\"version\":\"5.0\"}";
  expect(&srv, "POST", "/api/plan", scrcpy, 200, "\"run\":\"scrcpy\"");
  expect(&srv, "POST", "/api/plan", scrcpy, 200,
         "\"CLASSPATH=/data/local/tmp/scrcpy-server.jar\"");
  expect(&srv, "POST", "/api/plan", scrcpy, 200, "\"video_bit_rate=8000000\"");
  /* 45 fps is not a scrcpy frame rate. */
  expect(&srv, "POST", "/api/plan",
         "{\"kind\":\"scrcpy\",\"serial\":\"A\",\"remote\":\"r\","
         "\"scid\":\"s\",\"bitrate\":8000000,\"fps\":45,\"version\":\"5.0\"}",
         200, "\"valid\":false");

  /* Unknown and missing job kinds are caller errors. */
  expect(&srv, "POST", "/api/plan", "{\"kind\":\"nope\"}", 400,
         "\"UNKNOWN_KIND\"");
  expect(&srv, "POST", "/api/plan", "{}", 400, "\"NO_KIND\"");

  /* Guards. */
  expect(&srv, "GET", "/api/overlay", NULL, 405, "\"METHOD\"");
  expect(&srv, "POST", "/api/health", NULL, 405, "\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"NOT_FOUND\"");
  expect(&srv, "POST", "/api/plan", "", 400, "\"EMPTY\"");
  expect(&srv, "POST", "/api/plan", "{oops", 400, "\"BAD_JSON\"");
  expect(&srv, "POST", "/api/plan", "[1,2]", 400, "\"BAD_JSON\"");

  tms_stop(&srv);
  return g_failures == 0 ? 0 : 1;
}
