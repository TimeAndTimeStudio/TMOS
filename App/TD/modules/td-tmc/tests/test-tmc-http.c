/* test-tmc-http.c — TMC native JSON API over a real loopback socket. */
#include <dirent.h>
#include <sys/stat.h>

#include "test.h"
#include "td-tmc-test-util.h"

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

static void write_file(const char *dir, const char *name, const char *body) {
  char path[4096];
  int n = snprintf(path, sizeof(path), "%s/%s", dir, name);
  CHECK(n > 0 && (size_t)n < sizeof(path));
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(body, f);
    fclose(f);
  }
}

static void expect(tmc_server *srv, const char *method, const char *path,
                   const char *headers, const char *body, int want_status,
                   const char *want) {
  char resp[16384];
  int status = 0;
  CHECK_EQ_INT(tmc_http(srv->port, method, path, headers, body, resp,
                        sizeof(resp), &status),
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
  static const char *ID_A =
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  static const char *ID_B =
      "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

  char tmpl[] = "/tmp/td-tmc-http.XXXXXX";
  char *root = mkdtemp(tmpl);
  CHECK(root != NULL);
  if (root == NULL) {
    return 1;
  }
  char apps[4096];
  char state[4096];
  char sub[4096];
  CHECK(snprintf(apps, sizeof(apps), "%s/apps", root) > 0);
  CHECK(snprintf(state, sizeof(state), "%s/state", root) > 0);
  CHECK(snprintf(sub, sizeof(sub), "%s/sub", apps) > 0);
  CHECK_EQ_INT(mkdir(apps, 0755), 0);
  CHECK_EQ_INT(mkdir(state, 0755), 0);
  CHECK_EQ_INT(mkdir(sub, 0755), 0);

  write_file(apps, "a.desktop",
             "[Desktop Entry]\nType=Application\nName=Alpha\n"
             "Exec=/bin/echo hi\nCategories=Utility;\n");
  write_file(apps, "managed.desktop",
             "[Desktop Entry]\nType=Application\nName=Stream\n"
             "Exec=apps/tms/run-tms.sh\n");
  write_file(apps, "hidden.desktop",
             "[Desktop Entry]\nType=Application\nName=Hidden\n"
             "Hidden=true\nExec=/bin/true\n");
  write_file(sub, "nested.desktop",
             "[Desktop Entry]\nType=Application\nName=Nested\n"
             "Exec=/bin/true\n");
  char tms_dir[4096];
  char tmv_dir[4096];
  CHECK(snprintf(tms_dir, sizeof(tms_dir), "%s/tms", apps) > 0);
  CHECK(snprintf(tmv_dir, sizeof(tmv_dir), "%s/tmv", apps) > 0);
  CHECK_EQ_INT(mkdir(tms_dir, 0755), 0);
  CHECK_EQ_INT(mkdir(tmv_dir, 0755), 0);
  char tms_script[4096];
  char tmv_script[4096];
  CHECK(snprintf(tms_script, sizeof(tms_script), "%s/run-tms.sh", tms_dir) > 0);
  CHECK(snprintf(tmv_script, sizeof(tmv_script), "%s/run-tmv.sh", tmv_dir) > 0);
  {
    FILE *f = fopen(tms_script, "w");
    CHECK(f != NULL);
    if (f != NULL) {
      fputs("#!/bin/sh\nsleep 30 &\nchild=$!\n"
            "trap 'kill \"$child\" 2>/dev/null; exit 0' TERM\n"
            "wait \"$child\"\n",
            f);
      fclose(f);
    }
    CHECK_EQ_INT(chmod(tms_script, 0755), 0);
    f = fopen(tmv_script, "w");
    CHECK(f != NULL);
    if (f != NULL) {
      fputs("#!/bin/sh\ntrap '' TERM\nwhile :; do sleep 1; done\n", f);
      fclose(f);
    }
    CHECK_EQ_INT(chmod(tmv_script, 0755), 0);
  }
  char tms_desktop[1024];
  char tmv_desktop[1024];
  CHECK(snprintf(tms_desktop, sizeof(tms_desktop),
                 "[Desktop Entry]\nType=Application\nName=TMS Test\n"
                 "Exec=%s\n", tms_script) > 0);
  CHECK(snprintf(tmv_desktop, sizeof(tmv_desktop),
                 "[Desktop Entry]\nType=Application\nName=TMV Test\n"
                 "Exec=%s\n", tmv_script) > 0);
  write_file(apps, "tms.desktop", tms_desktop);
  write_file(apps, "tmv.desktop", tmv_desktop);

  char marker_body[1024];
  CHECK(snprintf(marker_body, sizeof(marker_body),
                 "[Desktop Entry]\nType=Application\nName=Marker\n"
                 "Exec=/bin/sh -c \"echo ok > %s/marker\"\n",
                 root) > 0);
  write_file(apps, "marker.desktop", marker_body);

  char catalog[1024];
  CHECK(snprintf(catalog, sizeof(catalog),
                 "[{\"id\":\"%s\",\"name\":\"Sunset\","
                 "\"file\":\"/lib/sunset.png\",\"kind\":\"image\"},"
                 "{\"id\":\"%s\",\"name\":\"Clip\","
                 "\"file\":\"/lib/clip.mp4\",\"kind\":\"video\"}]",
                 ID_A, ID_B) > 0);
  write_file(state, "wallpapers.json", catalog);

  char web[4096];
  char web_js[4096];
  CHECK(snprintf(web, sizeof(web), "%s/web", root) > 0);
  CHECK(snprintf(web_js, sizeof(web_js), "%s/js", web) > 0);
  CHECK_EQ_INT(mkdir(web, 0755), 0);
  CHECK_EQ_INT(mkdir(web_js, 0755), 0);
  write_file(web, "index.html",
             "<!doctype html><title>TMC native</title>\n");
  write_file(web_js, "app.js", "console.log('tmc');\n");
  CHECK_EQ_INT(setenv("TD_TMC_WEB_DIR", web, 1), 0);

  tmc_server srv;
  memset(&srv, 0, sizeof(srv));
  srv.pid = -1;
  CHECK_EQ_INT(tmc_start_server(apps, state, &srv), 0);
  if (srv.pid <= 0) {
    remove_tree(root);
    return 1;
  }

  expect(&srv, "GET", "/api/health", NULL, NULL, 200, "\"ok\":true");
  expect(&srv, "GET", "/", NULL, NULL, 200, "<title>TMC native</title>");
  expect(&srv, "GET", "/js/app.js", NULL, NULL, 200, "console.log('tmc')");
  expect(&srv, "GET", "/missing.js", NULL, NULL, 404, "NOT_FOUND");
  expect(&srv, "GET", "/../state/wallpapers.json", NULL, NULL, 404,
         "NOT_FOUND");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200, "\"count\":6");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200, "\"id\":\"a\"");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200, "\"id\":\"sub/nested\"");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200,
         "\"managedAppId\":\"tms\"");
  {
    char resp[16384];
    int status = 0;
    CHECK_EQ_INT(tmc_http(srv.port, "GET", "/api/apps", NULL, NULL, resp,
                          sizeof(resp), &status),
                 0);
    CHECK(strstr(resp, "Hidden") == NULL);
  }

  expect(&srv, "POST", "/api/launch", "X-Ignore: 1\r\n", "{\"id\":\"a\"}",
         202, "\"command\":\"/bin/echo\"");
  expect(&srv, "POST", "/api/launch", NULL, "{\"id\":\"a\"}", 202,
         "\"args\":[\"hi\"]");
  expect(&srv, "POST", "/api/launch", NULL, "{\"id\":\"managed\"}", 202,
         "\"managedAppId\":\"tms\"");
  expect(&srv, "POST", "/api/launch", NULL, "{\"id\":\"nope\"}", 404,
         "APP_NOT_FOUND");
  expect(&srv, "POST", "/api/launch", NULL, "{", 400, "INVALID_REQUEST");

  /* Launch executes the plan: the marker command must really run. */
  {
    char resp[16384];
    int status = 0;
    CHECK_EQ_INT(tmc_http(srv.port, "POST", "/api/launch", NULL,
                          "{\"id\":\"marker\"}", resp, sizeof(resp),
                          &status),
                 0);
    CHECK_EQ_INT(status, 202);
    char *pid_field = strstr(resp, "\"pid\":");
    int pid = 0;
    CHECK(pid_field != NULL && sscanf(pid_field, "\"pid\":%d", &pid) == 1);
    CHECK(pid > 0);
    char marker_path[4096];
    CHECK(snprintf(marker_path, sizeof(marker_path), "%s/marker", root) > 0);
    int appeared = 0;
    for (int i = 0; i < 60; i++) {
      if (access(marker_path, R_OK) == 0) {
        appeared = 1;
        break;
      }
      usleep(50000);
    }
    CHECK_EQ_INT(appeared, 1);
    FILE *mf = fopen(marker_path, "r");
    CHECK(mf != NULL);
    if (mf != NULL) {
      char got[32] = {0};
      CHECK(fgets(got, sizeof(got), mf) != NULL);
      fclose(mf);
      CHECK(strcmp(got, "ok\n") == 0);
    }
  }

  expect(&srv, "GET", "/api/services", NULL, NULL, 200, "\"count\":8");
  expect(&srv, "GET", "/api/services", NULL, NULL, 200, "\"id\":\"tmc\"");
  expect(&srv, "POST", "/api/services/stop", NULL, "{\"id\":\"tmc\"}", 200,
         "\"appId\":\"tmc\"");
  expect(&srv, "POST", "/api/services/stop", NULL, "{\"id\":\"nope\"}", 404,
         "APP_NOT_FOUND");

  /* Real stop: SIGTERM the launched script, then verify the pid is gone. */
  {
    char resp[16384];
    int status = 0;
    int pid = 0;
    CHECK_EQ_INT(tmc_http(srv.port, "POST", "/api/launch", NULL,
                          "{\"id\":\"tms\"}", resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 202);
    char *pid_field = strstr(resp, "\"pid\":");
    CHECK(pid_field != NULL && sscanf(pid_field, "\"pid\":%d", &pid) == 1);
    CHECK(pid > 0);
    char proc[64];
    CHECK(snprintf(proc, sizeof(proc), "/proc/%d", pid) > 0);
    struct stat st;
    int alive_seen = 0;
    for (int i = 0; i < 40; i++) {
      if (stat(proc, &st) == 0) {
        alive_seen = 1;
        break;
      }
      usleep(25000);
    }
    CHECK_EQ_INT(alive_seen, 1);

    char stop_body[128];
    CHECK(snprintf(stop_body, sizeof(stop_body),
                   "{\"id\":\"tms\",\"timeoutMs\":1500}") > 0);
    CHECK_EQ_INT(tmc_http(srv.port, "POST", "/api/services/stop", NULL,
                          stop_body, resp, sizeof(resp), &status),
                 0);
    if (status != 200) {
      fprintf(stderr, "stop tms status=%d body=%.300s\n", status, resp);
    }
    CHECK_EQ_INT(status, 200);
    CHECK(strstr(resp, "\"appId\":\"tms\"") != NULL);
    char pid_token[32];
    CHECK(snprintf(pid_token, sizeof(pid_token), "%d", pid) > 0);
    CHECK(strstr(resp, pid_token) != NULL);
    int gone = 0;
    for (int i = 0; i < 120; i++) {
      if (stat(proc, &st) != 0) {
        gone = 1;
        break;
      }
      usleep(25000);
    }
    CHECK_EQ_INT(gone, 1);
  }

  /* SIGKILL path: a script that ignores SIGTERM must still be stopped. */
  {
    char resp[16384];
    int status = 0;
    int pid = 0;
    CHECK_EQ_INT(tmc_http(srv.port, "POST", "/api/launch", NULL,
                          "{\"id\":\"tmv\"}", resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 202);
    char *pid_field = strstr(resp, "\"pid\":");
    CHECK(pid_field != NULL && sscanf(pid_field, "\"pid\":%d", &pid) == 1);
    CHECK(pid > 0);
    char proc[64];
    CHECK(snprintf(proc, sizeof(proc), "/proc/%d", pid) > 0);
    struct stat st;
    for (int i = 0; i < 40 && stat(proc, &st) != 0; i++) {
      usleep(25000);
    }
    char stop_body[128];
    CHECK(snprintf(stop_body, sizeof(stop_body),
                   "{\"id\":\"tmv\",\"timeoutMs\":200}") > 0);
    CHECK_EQ_INT(tmc_http(srv.port, "POST", "/api/services/stop", NULL,
                          stop_body, resp, sizeof(resp), &status),
                 0);
    CHECK_EQ_INT(status, 200);
    CHECK(strstr(resp, "\"killed\":1") != NULL);
    int gone = 0;
    for (int i = 0; i < 120; i++) {
      if (stat(proc, &st) != 0) {
        gone = 1;
        break;
      }
      usleep(25000);
    }
    CHECK_EQ_INT(gone, 1);
  }

  expect(&srv, "GET", "/api/blacklist", NULL, NULL, 200, "\"ids\":[]");
  expect(&srv, "POST", "/api/blacklist", NULL, "{\"ids\":[\"a\"]}", 201,
         "\"ok\":true");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200, "\"count\":5");
  expect(&srv, "POST", "/api/launch", NULL, "{\"id\":\"a\"}", 403,
         "BLACKLISTED");
  expect(&srv, "POST", "/api/blacklist", NULL, "{\"ids\":[]}", 201,
         "\"ok\":true");
  expect(&srv, "GET", "/api/apps", NULL, NULL, 200, "\"count\":6");

  expect(&srv, "GET", "/api/mirrors", NULL, NULL, 200, "\"default\":\"official\"");
  expect(&srv, "GET", "/api/mirrors", NULL, NULL, 200, "\"mirrors\":[");
  expect(&srv, "POST", "/api/mirrors/plan", NULL, "{\"preset\":\"huawei\"}",
         200, "mirrors.huaweicloud.com");
  expect(&srv, "POST", "/api/mirrors/plan", NULL, "{\"preset\":\"nope\"}", 404,
         "UNKNOWN_PRESET");

  expect(&srv, "GET", "/api/wallpapers", NULL, NULL, 200, "\"items\":[");
  expect(&srv, "GET", "/api/wallpapers", NULL, NULL, 200,
         "\"assignments\":[]");

  char assign1[512];
  CHECK(snprintf(assign1, sizeof(assign1),
                 "{\"assignments\":[{\"displayId\":\"DP-1\",\"id\":\"%s\","
                 "\"fit\":\"contain\"}]}",
                 ID_A) > 0);
  expect(&srv, "POST", "/api/wallpapers/desktop", NULL, assign1, 201,
         "\"revision\":1");
  expect(&srv, "GET", "/api/wallpapers", NULL, NULL, 200,
         "\"displayId\":\"DP-1\"");
  expect(&srv, "GET", "/api/wallpapers", NULL, NULL, 200,
         "\"fit\":\"contain\"");

  char assign2[512];
  CHECK(snprintf(assign2, sizeof(assign2),
                 "{\"assignments\":[{\"displayId\":\"HDMI-A-1\",\"id\":\"%s\"}]}",
                 ID_B) > 0);
  expect(&srv, "POST", "/api/wallpapers/desktop", NULL, assign2, 201,
         "\"revision\":2");

  char unknown[512];
  CHECK(snprintf(unknown, sizeof(unknown),
                 "{\"assignments\":[{\"displayId\":\"DP-1\",\"id\":"
                 "\"cccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
                 "cccccccccccc\"}]}") > 0);
  expect(&srv, "POST", "/api/wallpapers/desktop", NULL, unknown, 404,
         "WALLPAPER_NOT_FOUND");
  expect(&srv, "POST", "/api/wallpapers/desktop", NULL,
         "{\"assignments\":[{\"displayId\":\"bad id\",\"id\":\"x\"}]}", 400,
         "INVALID_CONFIG");

  expect(&srv, "POST", "/api/launch", "Host: evil.example\r\n",
         "{\"id\":\"a\"}", 403, "FORBIDDEN_HOST");
  expect(&srv, "GET", "/api/unknown", NULL, NULL, 404, "NOT_FOUND");

  tmc_stop_server(&srv);
  remove_tree(root);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-http: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-http: ok\n");
  return 0;
}