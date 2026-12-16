/* test-tmg-build.c — TME CLI discovery and `<tme> build` execution. */
#include "test.h"
#include "td-tmg-test-util.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static int mkpath(const char *path) {
  char buf[4096];
  int n = snprintf(buf, sizeof(buf), "%s", path);
  if (n < 0 || (size_t)n >= sizeof(buf) || buf[0] != '/') {
    return -1;
  }
  for (char *p = buf + 1; *p != '\0'; p++) {
    if (*p != '/') {
      continue;
    }
    *p = '\0';
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
      return -1;
    }
    *p = '/';
  }
  if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
    return -1;
  }
  return 0;
}

static int path_join(char *out, size_t cap, const char *a, const char *b) {
  size_t al = strlen(a);
  size_t bl = strlen(b);
  if (al + bl + 1 > cap) {
    return -1;
  }
  memcpy(out, a, al);
  memcpy(out + al, b, bl + 1);
  return 0;
}

static int write_script(const char *path, const char *body, mode_t mode) {
  FILE *f = fopen(path, "wb");
  if (f == NULL) {
    return -1;
  }
  int ok = fputs(body, f) >= 0 && fclose(f) == 0;
  if (!ok) {
    return -1;
  }
  return chmod(path, mode);
}

static int rm_tree(const char *path) {
  DIR *d = opendir(path);
  if (d == NULL) {
    return unlink(path) == 0 ? 0 : -1;
  }
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
      continue;
    }
    char child[4096];
    int n = snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
    if (n < 0 || (size_t)n >= sizeof(child)) {
      closedir(d);
      return -1;
    }
    if (rm_tree(child) != 0) {
      closedir(d);
      return -1;
    }
  }
  closedir(d);
  return rmdir(path);
}

int main(void) {
  char root[] = "/tmp/td-tmg-build-XXXXXX";
  if (mkdtemp(root) == NULL) {
    perror("mkdtemp");
    return 1;
  }
  char out[16384];
  int status = -1;

  char proj[4096], tme_bin[4096], tme[4096];
  if (path_join(proj, sizeof(proj), root, "/game") != 0 ||
      path_join(tme_bin, sizeof(tme_bin), proj, "/TME/tme/bin") != 0 ||
      path_join(tme, sizeof(tme), tme_bin, "/tme") != 0) {
    return 1;
  }
  if (mkpath(tme_bin) != 0 ||
      write_script(tme,
                   "#!/bin/sh\n"
                   "echo \"cwd=$(pwd)\"\n"
                   "echo \"built $*\"\n"
                   "echo \"warn: unit\" >&2\n"
                   "exit 0\n",
                   0755) != 0) {
    perror("fixture");
    return 1;
  }

  /* Discovery prefers TME/tme/bin/tme. */
  char *find[] = {"td-tmg", "--tme-find", proj, NULL};
  CHECK_EQ_INT(tmg_run(find, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "cli=") != NULL);
  CHECK(strstr(out, "/TME/tme/bin/tme\n") != NULL);

  /* A successful build runs in the project directory with `build`. */
  char *build[] = {"td-tmg", "--build-run", proj, NULL};
  CHECK_EQ_INT(tmg_run(build, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "success=1\n") != NULL);
  CHECK(strstr(out, "exit=0\n") != NULL);
  CHECK(strstr(out, "stdout-truncated=0\n") != NULL);
  char cwd_line[4200];
  snprintf(cwd_line, sizeof(cwd_line), "cwd=%s\n", proj);
  CHECK(strstr(out, cwd_line) != NULL);
  CHECK(strstr(out, "built build\n") != NULL);
  CHECK(strstr(out, "stderr-begin\nwarn: unit\nstderr-end\n") != NULL);

  /* Second candidate: <project>/tme/bin/tme. */
  char proj2[4096], bin2[4096], tme2[4096];
  if (path_join(proj2, sizeof(proj2), root, "/game2") != 0 ||
      path_join(bin2, sizeof(bin2), proj2, "/tme/bin") != 0 ||
      path_join(tme2, sizeof(tme2), bin2, "/tme") != 0) {
    return 1;
  }
  if (mkpath(bin2) != 0 ||
      write_script(tme2, "#!/bin/sh\necho second\n", 0755) != 0) {
    perror("fixture2");
    return 1;
  }
  char *find2[] = {"td-tmg", "--tme-find", proj2, NULL};
  CHECK_EQ_INT(tmg_run(find2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "/tme/bin/tme\n") != NULL && strstr(out, "/TME/") == NULL);
  char *build2[] = {"td-tmg", "--build-run", proj2, NULL};
  CHECK_EQ_INT(tmg_run(build2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "second\n") != NULL);

  /* No CLI: exit 4 and the reference error text. */
  char proj3[4096];
  if (path_join(proj3, sizeof(proj3), root, "/empty") != 0) {
    return 1;
  }
  if (mkpath(proj3) != 0) {
    perror("fixture3");
    return 1;
  }
  char *build3[] = {"td-tmg", "--build-run", proj3, NULL};
  CHECK_EQ_INT(tmg_run(build3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 4);
  char *find3[] = {"td-tmg", "--tme-find", proj3, NULL};
  CHECK_EQ_INT(tmg_run(find3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 4);

  /* A failing CLI is a completed run with success=0 and its exit code. */
  char proj4[4096], bin4[4096], tme4[4096];
  if (path_join(proj4, sizeof(proj4), root, "/failing") != 0 ||
      path_join(bin4, sizeof(bin4), proj4, "/TME/tme/bin") != 0 ||
      path_join(tme4, sizeof(tme4), bin4, "/tme") != 0) {
    return 1;
  }
  if (mkpath(bin4) != 0 ||
      write_script(tme4,
                   "#!/bin/sh\necho bad >&2\nexit 7\n", 0755) != 0) {
    perror("fixture4");
    return 1;
  }
  char *build4[] = {"td-tmg", "--build-run", proj4, NULL};
  CHECK_EQ_INT(tmg_run(build4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 5);
  CHECK(strstr(out, "success=0\n") != NULL);
  CHECK(strstr(out, "exit=7\n") != NULL);
  CHECK(strstr(out, "bad\n") != NULL);

  /* A non-executable CLI cannot be started: invalid, not a failed build. */
  char proj5[4096], bin5[4096], tme5[4096];
  if (path_join(proj5, sizeof(proj5), root, "/noexec") != 0 ||
      path_join(bin5, sizeof(bin5), proj5, "/TME/tme/bin") != 0 ||
      path_join(tme5, sizeof(tme5), bin5, "/tme") != 0) {
    return 1;
  }
  if (mkpath(bin5) != 0 ||
      write_script(tme5, "#!/bin/sh\nexit 0\n", 0644) != 0) {
    perror("fixture5");
    return 1;
  }
  char *find5[] = {"td-tmg", "--tme-find", proj5, NULL};
  CHECK_EQ_INT(tmg_run(find5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0); /* exists, even if it cannot run */
  char *build5[] = {"td-tmg", "--build-run", proj5, NULL};
  CHECK_EQ_INT(tmg_run(build5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Bad project paths are invalid. */
  char missing[4096];
  if (path_join(missing, sizeof(missing), root, "/does-not-exist") != 0) {
    return 1;
  }
  char *build6[] = {"td-tmg", "--build-run", missing, NULL};
  CHECK_EQ_INT(tmg_run(build6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *build7[] = {"td-tmg", "--build-run", "relative/path", NULL};
  CHECK_EQ_INT(tmg_run(build7, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *find7[] = {"td-tmg", "--tme-find", "relative/path", NULL};
  CHECK_EQ_INT(tmg_run(find7, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Chatty stdout+stderr: both pipes drain concurrently, capture truncates. */
  char proj6[4096], bin6[4096], tme6[4096];
  if (path_join(proj6, sizeof(proj6), root, "/chatty") != 0 ||
      path_join(bin6, sizeof(bin6), proj6, "/TME/tme/bin") != 0 ||
      path_join(tme6, sizeof(tme6), bin6, "/tme") != 0) {
    return 1;
  }
  if (mkpath(bin6) != 0 ||
      write_script(tme6,
                   "#!/bin/sh\n"
                   "i=0\n"
                   "while [ \"$i\" -lt 3000 ]; do\n"
                   "  printf '%079d\\n' \"$i\"\n"
                   "  printf '%079d\\n' \"$i\" >&2\n"
                   "  i=$((i + 1))\n"
                   "done\n"
                   "exit 0\n",
                   0755) != 0) {
    perror("fixture6");
    return 1;
  }
  char *build8[] = {"td-tmg", "--build-run", proj6, NULL};
  CHECK_EQ_INT(tmg_run(build8, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "success=1\n") != NULL);
  CHECK(strstr(out, "stdout-bytes=240000\n") != NULL);
  CHECK(strstr(out, "stderr-bytes=240000\n") != NULL);
  CHECK(strstr(out, "stdout-truncated=1\n") != NULL);
  CHECK(strstr(out, "stderr-truncated=1\n") != NULL);

  CHECK_EQ_INT(rm_tree(root), 0);
  return 0;
}
