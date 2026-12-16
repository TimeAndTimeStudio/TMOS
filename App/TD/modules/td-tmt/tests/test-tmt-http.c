/* test-tmt-http.c — TMT native JSON API over a real loopback socket. */
#include "test.h"
#include "td-tmt-test-util.h"

static void expect(tmt_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(tmt_http(srv->port, method, path, body, resp, sizeof(resp),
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

int main(void) {
  tmt_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tmt_start_server(&srv), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tmt-http: cannot start server\n");
    return 1;
  }

  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"pty\":true");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"sessions\":0");
  expect(&srv, "GET", "/api/config", NULL, 200, "\"maxSessions\":16");
  expect(&srv, "GET", "/api/config", NULL, 200, "\"launchTtlMs\":30000");

  /* launch queue: empty claim is 204, push/claim round-trips */
  expect(&srv, "GET", "/api/launch/claim", NULL, 204, NULL);
  expect(&srv, "POST", "/api/launch/terminal",
         "{\"cwd\":\"/tmp\",\"command\":\"echo hi\"}", 202, "\"queued\":true");
  expect(&srv, "GET", "/api/launch/claim", NULL, 200,
         "\"cwd\":\"/tmp\",\"command\":\"echo hi\"");
  expect(&srv, "GET", "/api/launch/claim", NULL, 204, NULL);
  expect(&srv, "POST", "/api/launch/terminal", "{\"cwd\":\"/tmp\"}", 400,
         "\"error\":\"INVALID\"");

  /* terminal lifecycle; `cat` keeps the PTY alive so input can be written */
  expect(&srv, "GET", "/api/terminal", NULL, 200, "\"sessions\":[]");
  expect(&srv, "POST", "/api/terminal",
         "{\"cols\":80,\"rows\":24,\"cwd\":\"/tmp\",\"command\":\"cat\"}", 201,
         "\"id\":\"t1\"");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"sessions\":1");
  expect(&srv, "GET", "/api/terminal", NULL, 200, "\"id\":\"t1\"");
  expect(&srv, "GET", "/api/terminal/t1", NULL, 200, "\"cols\":80");
  expect(&srv, "GET", "/api/terminal/t1", NULL, 200, "\"alive\":true");
  expect(&srv, "POST", "/api/terminal/t1/input", "{\"data\":\"aGVsbG8K\"}", 200,
         "\"written\":6");
  expect(&srv, "POST", "/api/terminal/t1/resize", "{\"cols\":100,\"rows\":40}",
         200, "\"cols\":100");
  expect(&srv, "GET", "/api/terminal/t1", NULL, 200, "\"rows\":40");
  expect(&srv, "POST", "/api/terminal/t1/resize", "{\"cols\":5,\"rows\":40}",
         400, "\"error\":\"INVALID\"");
  expect(&srv, "POST", "/api/terminal/t1/input", "{\"data\":\"@@@\"}", 400,
         "\"error\":\"INVALID\"");

  /* validation and errors */
  expect(&srv, "POST", "/api/terminal", "{\"cols\":5,\"rows\":24}", 400,
         "\"error\":\"INVALID\"");
  expect(&srv, "POST", "/api/terminal", "{\"cols\":80,\"rows\":24,\"cwd\":\"rel\"}",
         400, "\"error\":\"INVALID\"");
  expect(&srv, "GET", "/api/terminal/t9", NULL, 404, "\"error\":\"NOTFOUND\"");
  expect(&srv, "POST", "/api/terminal/t9/input", "{\"data\":\"eA==\"}", 404,
         "\"error\":\"NOTFOUND\"");
  expect(&srv, "DELETE", "/api/health", NULL, 405, "\"error\":\"METHOD\"");
  expect(&srv, "GET", "/api/nope", NULL, 404, "\"error\":\"NOTFOUND\"");

  expect(&srv, "DELETE", "/api/terminal/t1", NULL, 200, "\"closed\":\"t1\"");
  expect(&srv, "GET", "/api/terminal/t1", NULL, 404, "\"error\":\"NOTFOUND\"");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"sessions\":0");

  /* SSE stream: replay journal, exit event, Last-Event-ID/since resume */
  char resp[65536];
  int status = 0;
  expect(&srv, "POST", "/api/terminal",
         "{\"cols\":80,\"rows\":24,\"command\":\"printf 'hello-stream\\n'\"}", 201,
         "\"id\":\"t2\"");
  CHECK_EQ_INT(tmt_http_ex(srv.port, "GET", "/api/terminal/t2/stream", NULL, NULL,
                           resp, sizeof(resp), &status),
               0);
  CHECK_EQ_INT(status, 200);
  CHECK(strstr(resp, "retry: 500") != NULL);
  CHECK(strstr(resp, "id: 14") != NULL);
  CHECK(strstr(resp, "data: aGVsbG8tc3RyZWFtDQo=") != NULL);
  CHECK(strstr(resp, "event: exit") != NULL);
  CHECK(strstr(resp, "\"code\":0") != NULL);
  CHECK(strstr(resp, "\"signal\":null") != NULL);

  expect(&srv, "POST", "/api/terminal",
         "{\"cols\":80,\"rows\":24,\"command\":\"printf 'ABCDEFGH'\"}", 201,
         "\"id\":\"t3\"");
  CHECK_EQ_INT(tmt_http_ex(srv.port, "GET", "/api/terminal/t3/stream", NULL, NULL,
                           resp, sizeof(resp), &status),
               0);
  CHECK_EQ_INT(status, 200);
  CHECK(strstr(resp, "id: 8") != NULL);
  CHECK(strstr(resp, "data: QUJDREVGR0g=") != NULL);
  CHECK(strstr(resp, "event: exit") != NULL);

  /* Resume after byte 4 via Last-Event-ID: only EFGH remains. */
  CHECK_EQ_INT(tmt_http_ex(srv.port, "GET", "/api/terminal/t3/stream",
                           "Last-Event-ID: 4\r\n", NULL, resp, sizeof(resp),
                           &status),
               0);
  CHECK_EQ_INT(status, 200);
  CHECK(strstr(resp, "data: RUZHSA==") != NULL);
  CHECK(strstr(resp, "ABCD") == NULL);
  CHECK(strstr(resp, "event: exit") != NULL);

  /* The query parameter covers the first connect. */
  CHECK_EQ_INT(tmt_http_ex(srv.port, "GET", "/api/terminal/t3/stream?since=6",
                           NULL, NULL, resp, sizeof(resp), &status),
               0);
  CHECK_EQ_INT(status, 200);
  CHECK(strstr(resp, "data: R0g=") != NULL);
  CHECK(strstr(resp, "EFGH") == NULL);

  /* Live output: connect before the shell writes, stream the new bytes. */
  expect(&srv, "POST", "/api/terminal",
         "{\"cols\":80,\"rows\":24,\"command\":\"sleep 0.5; printf 'live\\n'\"}",
         201, "\"id\":\"t4\"");
  CHECK_EQ_INT(tmt_http_ex(srv.port, "GET", "/api/terminal/t4/stream", NULL, NULL,
                           resp, sizeof(resp), &status),
               0);
  CHECK_EQ_INT(status, 200);
  CHECK(strstr(resp, "id: 6") != NULL);
  CHECK(strstr(resp, "data: bGl2ZQ0K") != NULL);
  CHECK(strstr(resp, "event: exit") != NULL);

  /* Concurrency: keep one stream open while other connections are served. */
  expect(&srv, "POST", "/api/terminal",
         "{\"cols\":80,\"rows\":24,\"cwd\":\"/tmp\",\"command\":\"cat\"}", 201,
         "\"id\":\"t5\"");
  tmt_stream open;
  CHECK_EQ_INT(tmt_stream_open(&open, srv.port, "/api/terminal/t5/stream",
                               NULL),
               0);
  CHECK_EQ_INT(tmt_stream_wait(&open, "retry: 500", 3000), 0);
  expect(&srv, "POST", "/api/terminal/t5/input", "{\"data\":\"YWJjCg==\"}",
         200, "\"written\":4");
  CHECK_EQ_INT(tmt_stream_wait(&open, "data: YWJj", 3000), 0);
  expect(&srv, "POST", "/api/terminal/t5/resize", "{\"cols\":100,\"rows\":40}",
         200, "\"cols\":100");
  expect(&srv, "GET", "/api/health", NULL, 200, "\"sessions\":4");
  expect(&srv, "DELETE", "/api/terminal/t5", NULL, 200, "\"closed\":\"t5\"");
  tmt_stream_close(&open);

  expect(&srv, "DELETE", "/api/terminal/t2/stream", NULL, 405,
         "\"error\":\"METHOD\"");
  expect(&srv, "DELETE", "/api/terminal/t2", NULL, 200, "\"closed\":\"t2\"");
  expect(&srv, "DELETE", "/api/terminal/t3", NULL, 200, "\"closed\":\"t3\"");
  expect(&srv, "DELETE", "/api/terminal/t4", NULL, 200, "\"closed\":\"t4\"");

  tmt_stop_server(&srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmt-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmt-http: ok\n");
  return 0;
}
