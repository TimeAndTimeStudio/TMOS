/* test-tmsys-http.c — TMSystem files/startup JSON API over loopback. */
#include "test.h"
#include "td-tmsystem-test-util.h"

#include <sys/stat.h>

static void make_fixture(char *root, size_t cap) {
  snprintf(root, cap, "/tmp/td-tmsys-http-%ld", (long)getpid());
  char cmd[2048];
  snprintf(cmd, sizeof(cmd),
           "rm -rf '%s' && mkdir -p '%s/sub' '%s/data' '%s/tools' && "
           "printf 'hello\\n' > '%s/a.txt' && ln -s /etc/passwd '%s/outside' && "
           "truncate -s 1048577 '%s/big.bin'",
           root, root, root, root, root, root, root);
  CHECK_EQ_INT(system(cmd), 0);
}

static void write_tool(const char *path, const char *log) {
  FILE *f = fopen(path, "wb");
  CHECK(f != NULL);
  if (f == NULL) {
    return;
  }
  /* Stateful fake: new-session creates a per-session stamp, has-session
   * reports it, kill-session removes it. Lets tests exercise live detection
   * without a real tmux server. */
  fprintf(f,
          "#!/bin/sh\n"
          "printf '%%s\\n' \"$@\" >> '%s'\n"
          "cmd=\"\"\nsess=\"\"\nprev=\"\"\n"
          "for a in \"$@\"; do\n"
          "  case \"$a\" in\n"
          "    has-session|new-session|kill-session|attach|capture-pane|send-keys) cmd=\"$a\";;\n"
          "  esac\n"
          "  if [ \"$prev\" = \"-s\" ] || [ \"$prev\" = \"-t\" ]; then sess=\"$a\"; fi\n"
          "  prev=\"$a\"\n"
          "done\n"
          "case \"$cmd\" in\n"
          "  new-session) : > '%s.state.'\"$sess\";;\n"
          "  has-session) [ -f '%s.state.'\"$sess\" ] || exit 1;;\n"
          "  kill-session) rm -f '%s.state.'\"$sess\";;\n"
          "  capture-pane) printf 'pane:%%s\\n' \"$sess\";;\n"
          "esac\n"
          "exit 0\n",
          log, path, path, path);
  fclose(f);
  CHECK_EQ_INT(chmod(path, 0755), 0);
}

static void expect(tmsys_server *srv, const char *method, const char *path,
                   const char *body, int want_status, const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(tmsys_http(srv->port, method, path, body, resp, sizeof(resp),
                          &status),
               0);
  if (status != want_status || (want != NULL && strstr(resp, want) == NULL)) {
    fprintf(stderr, "http %s %s status=%d want=%d body=%.500s\n", method, path,
            status, want_status, resp);
  }
  CHECK_EQ_INT(status, want_status);
  if (want != NULL) {
    CHECK(strstr(resp, want) != NULL);
  }
}

static void expect_h(tmsys_server *srv, const char *method, const char *path,
                     const char *headers, const char *body, int want_status,
                     const char *want) {
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(tmsys_http_ex(srv->port, method, path, headers, body, resp,
                             sizeof(resp), &status),
               0);
  if (status != want_status || (want != NULL && strstr(resp, want) == NULL)) {
    fprintf(stderr, "http %s %s status=%d want=%d body=%.500s\n", method, path,
            status, want_status, resp);
  }
  CHECK_EQ_INT(status, want_status);
  if (want != NULL) {
    CHECK(strstr(resp, want) != NULL);
  }
}

int main(void) {
  char root[128];
  make_fixture(root, sizeof(root));
  char data[512];
  char tools[512];
  snprintf(data, sizeof(data), "%s/data", root);
  snprintf(tools, sizeof(tools), "%s/tools", root);
  char tmlog[640];
  snprintf(tmlog, sizeof(tmlog), "%s/tmux.log", root);
  char tmux[640];
  snprintf(tmux, sizeof(tmux), "%s/tmux", tools);
  write_tool(tmux, tmlog);

  tmsys_server srv = {.pid = -1, .port = 0};
  CHECK_EQ_INT(tmsys_start_server(&srv, data, root, tools), 0);
  if (srv.port <= 0) {
    fprintf(stderr, "test-tmsys-http: cannot start server\n");
    return 1;
  }

  expect(&srv, "GET", "/api/health", NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/files", NULL, 200, "\"path\":\"\"");
  expect(&srv, "GET", "/api/files", NULL, 200, "\"name\":\"a.txt\"");
  expect(&srv, "GET", "/api/files?path=sub", NULL, 200, "\"parent\":\"\"");
  expect(&srv, "GET", "/api/files?path=../etc", NULL, 400, "INVALID_PATH");
  expect(&srv, "GET", "/api/files?path=missing", NULL, 404, "NOT_FOUND");
  expect(&srv, "GET", "/api/files/content?path=a.txt", NULL, 200,
         "\"content\":\"hello\\n\"");
  expect(&srv, "GET", "/api/files/content?path=sub", NULL, 400,
         "INVALID_PATH");
  expect(&srv, "GET", "/api/files/content?path=outside", NULL, 400,
         "INVALID_PATH");
  expect(&srv, "GET", "/api/files/content?path=big.bin", NULL, 413,
         "TOO_LARGE");
  expect(&srv, "GET", "/api/files/content?path=nope", NULL, 404, "NOT_FOUND");

  /* Host/Origin guards: only loopback browsers may call the API. */
  expect_h(&srv, "GET", "/api/health", "Host: evil.example\r\n", NULL, 403,
           "FORBIDDEN");
  expect_h(&srv, "GET", "/api/health", "Origin: http://evil.example\r\n", NULL,
           403, "FORBIDDEN");
  expect_h(&srv, "GET", "/api/health", "Origin: http://127.0.0.1:1234\r\n",
           NULL, 200, "\"ok\":true");

  /* Startup store through HTTP. */
  expect(&srv, "GET", "/api/startup", NULL, 200, "\"entries\":[]");
  expect(&srv, "POST", "/api/startup", "{\"name\":\"Build\",\"command\":\"make\","
                                      "\"cwd\":\"sub\"}",
         201, "\"id\":\"");
  expect(&srv, "POST", "/api/startup", "{}", 400, "INVALID");
  expect(&srv, "POST", "/api/startup", "{\"name\":\"\",\"command\":\"x\"}", 400,
         "INVALID");
  expect(&srv, "POST", "/api/startup", "{\"name\":\"Bad\",\"command\":\"x\","
                                      "\"cwd\":\"../..\"}",
         201, "\"id\":\"");
  expect(&srv, "GET", "/api/startup", NULL, 200, "\"name\":\"Build\"");
  expect(&srv, "GET", "/api/startup", NULL, 200, "\"session\":\"tm-st-");
  expect(&srv, "GET", "/api/startup", NULL, 200,
         "\"attachCommand\":\"tmux -L tmsystem attach -t tm-st-");

  /* Extract ids from the payload to run one. */
  char resp[65536];
  int status = 0;
  CHECK_EQ_INT(tmsys_http(srv.port, "GET", "/api/startup", NULL, resp,
                          sizeof(resp), &status),
               0);
  char id[32] = "";
  const char *p = strstr(resp, "\"id\":\"");
  CHECK(p != NULL);
  if (p != NULL && sscanf(p, "\"id\":\"%15[0-9a-f]", id) == 1) {
    char run_path[64];
    snprintf(run_path, sizeof(run_path), "/api/startup/%s/run", id);
    expect(&srv, "POST", run_path, "", 201, "\"started\":true");
    char log[4096];
    FILE *f = fopen(tmlog, "rb");
    CHECK(f != NULL);
    if (f != NULL) {
      size_t n = fread(log, 1, sizeof(log) - 1, f);
      fclose(f);
      log[n] = '\0';
      CHECK(strstr(log, "\nmake\n") != NULL);
      CHECK(strstr(log, "tm-st-") != NULL);
    }
    char entry_path[64];
    snprintf(entry_path, sizeof(entry_path), "/api/startup/%s", id);
    char stop_path[64];
    snprintf(stop_path, sizeof(stop_path), "/api/startup/%s/stop", id);
    char output_path[72];
    snprintf(output_path, sizeof(output_path), "/api/startup/%s/output", id);
    expect(&srv, "GET", "/api/startup", NULL, 200, "\"running\":true");
    expect(&srv, "GET", output_path, NULL, 200, "\"text\":\"pane:tm-st-");
    expect(&srv, "POST", run_path, "", 409, "ALREADY_RUNNING");
    expect(&srv, "PATCH", entry_path, "{\"enabled\":false}", 200,
           "\"enabled\":false");
    expect(&srv, "GET", "/api/startup", NULL, 200, "\"enabled\":false");
    expect(&srv, "PATCH", "/api/startup/deadbeef", "{\"enabled\":true}", 404,
           "ENTRY_NOT_FOUND");
    expect(&srv, "PATCH", entry_path, "{\"enabled\":\"yes\"}", 400,
           "INVALID");
    expect(&srv, "PATCH", entry_path, "{}", 400, "INVALID");
    expect(&srv, "POST", stop_path, "", 200, "\"stopped\":true");
    expect(&srv, "POST", stop_path, "", 409, "NOT_RUNNING");
    expect(&srv, "GET", output_path, NULL, 409, "NOT_RUNNING");
    expect(&srv, "GET", "/api/startup", NULL, 200, "\"running\":false");
    expect(&srv, "POST", run_path, "", 201, "\"started\":true");
    expect(&srv, "DELETE", entry_path, NULL, 200, "\"deleted\":true");
    expect(&srv, "POST", run_path, "", 404, "ENTRY_NOT_FOUND");
    expect(&srv, "DELETE", entry_path, NULL, 404, "ENTRY_NOT_FOUND");
    expect(&srv, "GET", "/api/startup/deadbeef/output", NULL, 404,
           "ENTRY_NOT_FOUND");
  }
  expect(&srv, "POST", "/api/startup/deadbeef/run", "", 404, "ENTRY_NOT_FOUND");
  expect(&srv, "POST", "/api/startup/nope", "", 404, "NOT_FOUND");
  expect(&srv, "DELETE", "/api/startup", NULL, 405, "METHOD_NOT_ALLOWED");
  expect(&srv, "GET", "/api/unknown", NULL, 404, "NOT_FOUND");

  /* --- create/save/mkdir/rename/delete ------------------------------ */
  expect(&srv, "POST", "/api/files/create",
         "{\"path\":\"ops/nested.txt\",\"content\":\"one\"}", 201,
         "\"path\":\"ops/nested.txt\"");
  expect(&srv, "POST", "/api/files/create",
         "{\"path\":\"ops/nested.txt\",\"content\":\"one\"}", 409, "EXISTS");
  expect(&srv, "POST", "/api/files/save",
         "{\"path\":\"ops/nested.txt\",\"content\":\"two\"}", 200,
         "\"saved\":true");
  expect(&srv, "GET", "/api/files/content?path=ops/nested.txt", NULL, 200,
         "\"content\":\"two\"");
  expect(&srv, "POST", "/api/files/mkdir", "{\"path\":\"ops/deep/dir\"}", 201,
         "\"path\":\"ops/deep/dir\"");
  expect(&srv, "POST", "/api/files/mkdir", "{\"path\":\"ops/deep/dir\"}", 409,
         "EXISTS");
  expect(&srv, "POST", "/api/files/mkdir", "{\"path\":\"../escape\"}", 400,
         "INVALID_PATH");
  expect(&srv, "POST", "/api/files/rename",
         "{\"path\":\"ops/nested.txt\",\"newName\":\"renamed.txt\"}", 200,
         "\"path\":\"ops/renamed.txt\"");
  expect(&srv, "POST", "/api/files/rename",
         "{\"path\":\"ops/renamed.txt\",\"newName\":\"bad/name\"}", 400,
         "INVALID_PATH");
  expect(&srv, "POST", "/api/files/rename",
         "{\"path\":\"ops/renamed.txt\",\"newName\":\"deep\"}", 409, "EXISTS");
  expect(&srv, "POST", "/api/files/rename",
         "{\"path\":\"\",\"newName\":\"x\"}", 400, "INVALID_PATH");
  expect(&srv, "DELETE", "/api/files?path=", NULL, 400, "INVALID_PATH");
  expect(&srv, "DELETE", "/api/files?path=ops/renamed.txt", NULL, 200,
         "\"deleted\":true");
  expect(&srv, "DELETE", "/api/files?path=ops/renamed.txt", NULL, 404,
         "NOT_FOUND");
  expect(&srv, "DELETE", "/api/files?path=outside", NULL, 200,
         "\"deleted\":true");
  CHECK_EQ_INT(access("/etc/passwd", F_OK), 0);

  /* --- multipart upload --------------------------------------------- */
  {
    const char *bd = "tdtestboundary";
    char body[2048];
    int n = snprintf(body, sizeof(body),
                     "--%s\r\n"
                     "Content-Disposition: form-data; name=\"file\"; "
                     "filename=\"a.bin\"\r\n"
                     "Content-Type: application/octet-stream\r\n\r\n"
                     "ABC\r\n"
                     "--%s\r\n"
                     "Content-Disposition: form-data; name=\"file\"; "
                     "filename=\"b.bin\"\r\n"
                     "Content-Type: application/octet-stream\r\n\r\n"
                     "DEFG\r\n"
                     "--%s--\r\n",
                     bd, bd, bd);
    CHECK(n > 0 && (size_t)n < sizeof(body));
    char headers[160];
    snprintf(headers, sizeof(headers),
             "Content-Type: multipart/form-data; boundary=%s\r\n", bd);
    char resp[65536];
    int status = 0;
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST", "/api/files/upload?path=sub",
                               headers, body, resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 201);
    CHECK(strstr(resp, "\"name\":\"a.bin\"") != NULL);
    CHECK(strstr(resp, "\"name\":\"b.bin\"") != NULL);
    CHECK(strstr(resp, "\"size\":3") != NULL);
    expect(&srv, "GET", "/api/files/content?path=sub/a.bin", NULL, 200,
           "\"content\":\"ABC\"");
    expect(&srv, "GET", "/api/files/content?path=sub/b.bin", NULL, 200,
           "\"content\":\"DEFG\"");
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST",
                               "/api/files/upload?path=sub", headers, body,
                               resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 409);
    CHECK(strstr(resp, "EXISTS") != NULL);
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST",
                               "/api/files/upload?path=sub&overwrite=1",
                               headers, body, resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 201);
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST",
                               "/api/files/upload?path=missing", headers, body,
                               resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 404);
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST",
                               "/api/files/upload?path=../etc", headers, body,
                               resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 400);
    /* No boundary header at all. */
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST", "/api/files/upload?path=sub",
                               "X-Test: 1\r\n", body, resp, sizeof(resp),
                               &status),
                 0);
    CHECK_EQ_INT(status, 400);
    /* A filename with a path is reduced to its basename. */
    n = snprintf(body, sizeof(body),
                 "--%s\r\n"
                 "Content-Disposition: form-data; name=\"file\"; "
                 "filename=\"../evil.bin\"\r\n\r\n"
                 "xyz\r\n"
                 "--%s--\r\n",
                 bd, bd);
    CHECK(n > 0 && (size_t)n < sizeof(body));
    CHECK_EQ_INT(tmsys_http_ex(srv.port, "POST", "/api/files/upload?path=sub",
                               headers, body, resp, sizeof(resp), &status), 0);
    CHECK_EQ_INT(status, 201);
    CHECK(strstr(resp, "\"name\":\"evil.bin\"") != NULL);
    CHECK_EQ_INT(access("/tmp/evil.bin", F_OK), -1);
  }

  tmsys_stop_server(&srv);

  /* --- boot pass runs enabled entries when the server starts --------- */
  {
    char data2[512];
    snprintf(data2, sizeof(data2), "%s/data2", root);
    CHECK_EQ_INT(mkdir(data2, 0755), 0);
    char store2[640];
    snprintf(store2, sizeof(store2), "%s/startup.json", data2);
    FILE *f = fopen(store2, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
      fputs("{\"version\":1,\"entries\":["
            "{\"id\":\"aaaabbbb\",\"name\":\"Boot\",\"command\":\"make\","
            "\"cwd\":\"\",\"enabled\":true,\"created\":1},"
            "{\"id\":\"ccccdddd\",\"name\":\"Off\",\"command\":\"make\","
            "\"cwd\":\"\",\"enabled\":false,\"created\":1}]}\n",
            f);
      fclose(f);
    }
    tmsys_server srv2 = {.pid = -1, .port = 0};
    CHECK_EQ_INT(tmsys_start_server(&srv2, data2, root, tools), 0);
    if (srv2.port > 0) {
      expect(&srv2, "GET", "/api/startup", NULL, 200, "\"running\":true");
      expect(&srv2, "GET", "/api/startup", NULL, 200, "\"name\":\"Off\"");
      expect(&srv2, "GET", "/api/startup/aaaabbbb/output", NULL, 200,
             "\"text\":\"pane:tm-st-aaaabbbb");
      expect(&srv2, "GET", "/api/startup/ccccdddd/output", NULL, 409,
             "NOT_RUNNING");
      tmsys_stop_server(&srv2);
    }
  }

  char cleanup[512];
  snprintf(cleanup, sizeof(cleanup), "rm -rf '%s'", root);
  CHECK_EQ_INT(system(cleanup), 0);
  if (g_failures != 0) {
    fprintf(stderr, "test-tmsys-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmsys-http: ok\n");
  return 0;
}
