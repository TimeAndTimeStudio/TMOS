/* test-tmgit-http.c — JSON HTTP API over a real loopback socket. */
#include <dirent.h>
#include <sys/stat.h>

#include "test.h"
#include "td-tmgit-test-util.h"

static void remove_tree(const char *path) {
  DIR *d = opendir(path);
  if (d == NULL) {
    return;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    char child[4096];
    if (snprintf(child, sizeof(child), "%s/%s", path, ent->d_name) < 0) {
      continue;
    }
    struct stat st;
    if (lstat(child, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
      remove_tree(child);
    } else {
      unlink(child);
    }
  }
  closedir(d);
  rmdir(path);
}

#define API_HEADER "X-TMGit-Request: 1\r\n"

static size_t mp_append(char *buf, size_t cap, size_t used, const char *text) {
  size_t n = strlen(text);
  if (used + n + 1 > cap) {
    return used;
  }
  memcpy(buf + used, text, n);
  return used + n;
}

static size_t mp_text(char *buf, size_t cap, size_t used,
                      const char *boundary, const char *name,
                      const char *value) {
  used = mp_append(buf, cap, used, "--");
  used = mp_append(buf, cap, used, boundary);
  used = mp_append(buf, cap, used, "\r\nContent-Disposition: form-data; name=\"");
  used = mp_append(buf, cap, used, name);
  used = mp_append(buf, cap, used, "\"\r\n\r\n");
  used = mp_append(buf, cap, used, value);
  return mp_append(buf, cap, used, "\r\n");
}

static size_t mp_file_part(char *buf, size_t cap, size_t used,
                           const char *boundary, const char *filename,
                           const char *content) {
  used = mp_append(buf, cap, used, "--");
  used = mp_append(buf, cap, used, boundary);
  used = mp_append(buf, cap, used,
                   "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"");
  used = mp_append(buf, cap, used, filename);
  used = mp_append(buf, cap, used, "\"\r\n\r\n");
  used = mp_append(buf, cap, used, content);
  return mp_append(buf, cap, used, "\r\n");
}

static size_t mp_finish(char *buf, size_t cap, size_t used,
                        const char *boundary) {
  used = mp_append(buf, cap, used, "--");
  used = mp_append(buf, cap, used, boundary);
  return mp_append(buf, cap, used, "--\r\n");
}

static void expect(tmgit_server *srv, const char *method, const char *path,
                   const char *headers, const char *body, int want_status,
                   const char *want) {
  char resp[8192];
  int status = 0;
  CHECK_EQ_INT(tmgit_http(srv->port, method, path, headers, body, resp,
                          sizeof(resp), &status),
               0);
  if (status != want_status || (want != NULL && strstr(resp, want) == NULL)) {
    fprintf(stderr, "http %s %s status=%d want=%d body=%s\n", method, path,
            status, want_status, resp);
  }
  CHECK_EQ_INT(status, want_status);
  if (want != NULL) {
    CHECK(strstr(resp, want) != NULL);
  }
}

int main(void) {
  char tmpl[] = "/tmp/td-tmgit-http.XXXXXX";
  char *data = mkdtemp(tmpl);
  CHECK(data != NULL);
  if (data == NULL) {
    return 1;
  }
  char repos[4096];
  CHECK(snprintf(repos, sizeof(repos), "%s/repos", data) > 0);
  CHECK_EQ_INT(mkdir(repos, 0755), 0);

  tmgit_server srv;
  memset(&srv, 0, sizeof(srv));
  srv.pid = -1;
  CHECK_EQ_INT(tmgit_start_server(data, &srv), 0);
  if (srv.pid <= 0) {
    remove_tree(data);
    return 1;
  }

  expect(&srv, "GET", "/api/health", NULL, NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/api/repos", NULL, NULL, 200, "\"repos\":[]");

  /* Embedded UI: exact resources with safe content types and headers. */
  {
    char raw[65536];
    size_t raw_len = 0;
    int ustatus = 0;
    CHECK_EQ_INT(tmgit_http_raw(srv.port, "GET", "/", NULL, NULL, raw,
                                sizeof(raw), &raw_len, &ustatus),
                 0);
    CHECK_EQ_INT(ustatus, 200);
    CHECK(raw_len > 200);
    CHECK(strstr(raw, "Content-Type: text/html; charset=utf-8\r\n") != NULL);
    CHECK(strstr(raw, "Content-Security-Policy: default-src 'none';") != NULL);
    CHECK(strstr(raw, "X-Frame-Options: DENY\r\n") != NULL);
    CHECK(strstr(raw, "<title>TMGit</title>") != NULL);
    CHECK(strstr(raw, "href=\"/assets/app.css\"") != NULL);
    CHECK(strstr(raw, "src=\"/assets/app.js\"") != NULL);

    CHECK_EQ_INT(tmgit_http_raw(srv.port, "GET", "/index.html", NULL, NULL,
                                raw, sizeof(raw), &raw_len, &ustatus),
                 0);
    CHECK_EQ_INT(ustatus, 200);
    CHECK(strstr(raw, "<title>TMGit</title>") != NULL);

    CHECK_EQ_INT(tmgit_http_raw(srv.port, "GET", "/assets/app.css?cache=1",
                                NULL, NULL, raw, sizeof(raw), &raw_len,
                                &ustatus),
                 0);
    CHECK_EQ_INT(ustatus, 200);
    CHECK(strstr(raw, "Content-Type: text/css; charset=utf-8\r\n") != NULL);
    CHECK(strstr(raw, "--accent: #ff4d00;") != NULL);

    CHECK_EQ_INT(tmgit_http_raw(srv.port, "GET", "/assets/app.js", NULL, NULL,
                                raw, sizeof(raw), &raw_len, &ustatus),
                 0);
    CHECK_EQ_INT(ustatus, 200);
    CHECK(strstr(raw, "Content-Type: text/javascript; charset=utf-8\r\n") !=
          NULL);
    CHECK(strstr(raw, "\"/api/repos\"") != NULL);
    CHECK(strstr(raw, "X-TMGit-Request") != NULL);

    /* No filesystem lookup: unknown assets and traversal stay 404. */
    expect(&srv, "GET", "/assets/missing.css", NULL, NULL, 404, "NOT_FOUND");
    expect(&srv, "GET", "/assets/../index.html", NULL, NULL, 404,
           "NOT_FOUND");
    expect(&srv, "POST", "/", API_HEADER, "", 405, "METHOD_NOT_ALLOWED");
    expect(&srv, "GET", "/", "Host: evil.example\r\n", NULL, 403,
           "FORBIDDEN_HOST");
  }

  expect(&srv, "POST", "/api/repos", API_HEADER, "{\"name\":\"demo\"}", 201,
         "\"name\":\"demo\"");
  expect(&srv, "POST", "/api/repos", API_HEADER, "{\"name\":\"demo\"}", 409,
         "REPO_EXISTS");
  expect(&srv, "GET", "/api/repos", NULL, NULL, 200, "\"name\":\"demo\"");
  expect(&srv, "GET", "/api/repos/demo", NULL, NULL, 200,
         "\"subject\":\"Initial commit\"");
  expect(&srv, "GET", "/api/repos/demo/history", NULL, NULL, 200,
         "\"commits\":[");
  expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
         "\"files\":[]");

  expect(&srv, "POST", "/api/repos/demo/upload", API_HEADER,
         "{\"message\":\"Add a.txt\",\"files\":[{\"path\":\"a.txt\","
         "\"content\":\"hello\"}]}",
         201, "\"ok\":true");
  expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
         "\"path\":\"a.txt\"");
  expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
         "\"size\":5");
  expect(&srv, "GET", "/api/repos/demo/history?limit=1", NULL, NULL, 200,
         "\"subject\":\"Add a.txt\"");

  /* Multipart upload: message field + path/file pairs. */
  {
    char body[4096];
    size_t used = 0;
    used = mp_text(body, sizeof(body), used, "BOUND", "message",
                   "Multipart add");
    used = mp_text(body, sizeof(body), used, "BOUND", "path", "a.txt");
    used = mp_file_part(body, sizeof(body), used, "BOUND", "a.txt",
                        "hello multi");
    used = mp_text(body, sizeof(body), used, "BOUND", "path", "dir/b.bin");
    used = mp_file_part(body, sizeof(body), used, "BOUND", "b.bin", "xyz");
    used = mp_finish(body, sizeof(body), used, "BOUND");
    body[used] = '\0';
    char headers[256];
    snprintf(headers, sizeof(headers),
             "Content-Type: multipart/form-data; boundary=BOUND\r\n%s",
             API_HEADER);
    expect(&srv, "POST", "/api/repos/demo/uploads", headers, body, 201,
           "\"fileCount\":2");
    expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
           "\"path\":\"a.txt\"");
    expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
           "\"size\":11");
    expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
           "\"path\":\"dir/b.bin\"");
    expect(&srv, "GET", "/api/repos/demo/history?limit=1", NULL, NULL, 200,
           "\"subject\":\"Multipart add\"");
  }

  /* Releases: create, list, get, asset upload/get/delete, delete. */
  expect(&srv, "POST", "/api/repos/demo/releases", API_HEADER,
         "{\"tag\":\"v1.0.0\",\"title\":\"First\",\"notes\":\"Notes\"}",
         201, "\"tag\":\"v1.0.0\"");
  expect(&srv, "POST", "/api/repos/demo/releases", API_HEADER,
         "{\"tag\":\"v1.0.0\"}", 409, "TAG_EXISTS");
  expect(&srv, "POST", "/api/repos/demo/releases", API_HEADER,
         "{\"tag\":\"-bad\"}", 400, "INVALID_TAG_NAME");
  expect(&srv, "GET", "/api/repos/demo/releases", NULL, NULL, 200,
         "\"title\":\"First\"");
  expect(&srv, "GET", "/api/repos/demo/releases/v1.0.0", NULL, NULL, 200,
         "\"notes\":\"Notes\"");
  expect(&srv, "GET", "/api/repos/demo/releases/nope", NULL, NULL, 404,
         "RELEASE_NOT_FOUND");

  /* Source archives: tar.gz and zip downloads with attachment headers. */
  {
    char raw[131072];
    size_t raw_len = 0;
    int status = 0;
    CHECK_EQ_INT(
        tmgit_http_raw(srv.port, "GET",
                       "/api/repos/demo/releases/v1.0.0/archive?format=tar.gz",
                       NULL, NULL, raw, sizeof(raw), &raw_len, &status),
        0);
    CHECK_EQ_INT(status, 200);
    CHECK(strstr(raw, "Content-Type: application/gzip") != NULL);
    CHECK(strstr(raw, "attachment; filename=\"demo-v1.0.0.tar.gz\"") != NULL);
    char *split = strstr(raw, "\r\n\r\n");
    CHECK(split != NULL);
    if (split != NULL) {
      const unsigned char *payload = (const unsigned char *)(split + 4);
      size_t payload_len = raw_len - (size_t)(payload - (unsigned char *)raw);
      CHECK(payload_len > 20);
      CHECK(payload[0] == 0x1f && payload[1] == 0x8b);
    }
  }

  {
    char raw[131072];
    size_t raw_len = 0;
    int status = 0;
    CHECK_EQ_INT(
        tmgit_http_raw(srv.port, "GET",
                       "/api/repos/demo/releases/v1.0.0/archive?format=zip",
                       NULL, NULL, raw, sizeof(raw), &raw_len, &status),
        0);
    CHECK_EQ_INT(status, 200);
    CHECK(strstr(raw, "Content-Type: application/zip") != NULL);
    CHECK(strstr(raw, "attachment; filename=\"demo-v1.0.0.zip\"") != NULL);
    char *split = strstr(raw, "\r\n\r\n");
    CHECK(split != NULL);
    if (split != NULL) {
      const unsigned char *payload = (const unsigned char *)(split + 4);
      size_t payload_len = raw_len - (size_t)(payload - (unsigned char *)raw);
      CHECK(payload_len > 20);
      CHECK(payload[0] == 'P' && payload[1] == 'K');
    }
  }

  /* Default format is zip. */
  {
    char raw[131072];
    size_t raw_len = 0;
    int status = 0;
    CHECK_EQ_INT(tmgit_http_raw(srv.port, "GET",
                                "/api/repos/demo/releases/v1.0.0/archive", NULL,
                                NULL, raw, sizeof(raw), &raw_len, &status),
                 0);
    CHECK_EQ_INT(status, 200);
    CHECK(strstr(raw, "Content-Type: application/zip") != NULL);
  }

  expect(&srv, "GET", "/api/repos/demo/releases/nope/archive", NULL, NULL, 404,
         "RELEASE_NOT_FOUND");
  expect(&srv, "GET", "/api/repos/nope/releases/v1/archive", NULL, NULL, 404,
         "REPO_NOT_FOUND");

  {
    char body[1024];
    size_t used = 0;
    used = mp_file_part(body, sizeof(body), used, "ASSET", "asset.bin",
                        "assetdata");
    used = mp_finish(body, sizeof(body), used, "ASSET");
    body[used] = '\0';
    char headers[256];
    snprintf(headers, sizeof(headers),
             "Content-Type: multipart/form-data; boundary=ASSET\r\n%s",
             API_HEADER);
    expect(&srv, "POST", "/api/repos/demo/releases/v1.0.0/assets", headers,
           body, 201, "\"filename\":\"asset.bin\"");
    expect(&srv, "GET", "/api/repos/demo/releases/v1.0.0", NULL, NULL, 200,
           "\"filename\":\"asset.bin\"");
    expect(&srv, "GET", "/api/repos/demo/releases/v1.0.0/assets/asset.bin",
           NULL, NULL, 200, "assetdata");
    expect(&srv, "DELETE", "/api/repos/demo/releases/v1.0.0/assets/asset.bin",
           API_HEADER, NULL, 200, "\"deleted\":true");
    expect(&srv, "GET", "/api/repos/demo/releases/v1.0.0/assets/asset.bin",
           NULL, NULL, 404, "ASSET_NOT_FOUND");
  }

  expect(&srv, "DELETE", "/api/repos/demo/releases/v1.0.0", API_HEADER, NULL,
         200, "\"deleted\":true");
  expect(&srv, "GET", "/api/repos/demo/releases/v1.0.0", NULL, NULL, 404,
         "RELEASE_NOT_FOUND");

  /* Nested files and a second upload. */
  expect(&srv, "POST", "/api/repos/demo/upload", API_HEADER,
         "{\"files\":[{\"path\":\"dir/b.bin\",\"content\":\"xyz2\"}]}", 201,
         "\"ok\":true");
  expect(&srv, "GET", "/api/repos/demo/files", NULL, NULL, 200,
         "\"path\":\"dir/b.bin\"");
  expect(&srv, "GET", "/api/repos/demo/history", NULL, NULL, 200,
         "\"subject\":\"Upload: 1 file\"");

  /* Guards and errors. */
  expect(&srv, "POST", "/api/repos", NULL, "{\"name\":\"x\"}", 403,
         "FORBIDDEN");
  expect(&srv, "POST", "/api/repos", "Host: evil.example\r\n" API_HEADER,
         "{\"name\":\"x\"}", 403, "FORBIDDEN_HOST");
  expect(&srv, "POST", "/api/repos", API_HEADER, "{", 400, "INVALID_REQUEST");
  expect(&srv, "POST", "/api/repos", API_HEADER, "{\"name\":\"bad name\"}",
         400, "INVALID_REPO_NAME");
  expect(&srv, "GET", "/api/repos/nope", NULL, NULL, 404, "REPO_NOT_FOUND");
  expect(&srv, "GET", "/api/repos/nope/history", NULL, NULL, 404,
         "REPO_NOT_FOUND");
  expect(&srv, "POST", "/api/repos/demo/upload", API_HEADER,
         "{\"files\":[{\"path\":\"../x\",\"content\":\"x\"}]}", 400,
         "INVALID_PATH");
  expect(&srv, "GET", "/api/unknown", NULL, NULL, 404, "NOT_FOUND");

  tmgit_stop_server(&srv);
  remove_tree(data);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmgit-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmgit-http: ok\n");
  return 0;
}