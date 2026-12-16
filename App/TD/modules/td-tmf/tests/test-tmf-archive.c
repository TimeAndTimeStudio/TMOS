/* test-tmf-archive.c — archive kind/folder/compression and member safety. */
#include "test.h"
#include "td-tmf-test-util.h"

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

int main(void) {
  char out[4096];
  int status = -1;

  struct {
    const char *path;
    const char *kind;
  } kinds[] = {
      {"img.zip", "kind=zip\n"},      {"IMG.ZIP", "kind=zip\n"},
      {"a.tar", "kind=tar\n"},        {"a.TAR.GZ", "kind=tar\n"},
      {"a.tgz", "kind=tar\n"},        {"a.tar.zst", "kind=tar\n"},
      {"a.rar", "kind=none\n"},       {"zipfile", "kind=none\n"},
  };
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    char *args[] = {"td-tmf", "--archive-kind", (char *)kinds[i].path, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, kinds[i].kind) != NULL);
  }

  struct {
    const char *path;
    const char *folder;
  } folders[] = {
      {"/a/b/file.tar.gz", "folder=file\n"},
      {"photo.zip", "folder=photo\n"},
      {"plain", "folder=plain\n"},
      {"/x/y/", "folder=y\n"},
  };
  for (size_t i = 0; i < sizeof(folders) / sizeof(folders[0]); i++) {
    char *args[] = {"td-tmf", "--archive-folder", (char *)folders[i].path,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, folders[i].folder) != NULL);
  }

  struct {
    const char *path;
    const char *args;
  } compression[] = {
      {"a.tar.gz", "args=-z\n"},   {"a.tgz", "args=-z\n"},
      {"a.tar.bz2", "args=-j\n"},  {"a.tbz2", "args=-j\n"},
      {"a.tar.xz", "args=-J\n"},   {"a.txz", "args=-J\n"},
      {"a.tar.zst", "args=--zstd\n"}, {"a.tzst", "args=--zstd\n"},
      {"a.zip", "args=\n"},
  };
  for (size_t i = 0; i < sizeof(compression) / sizeof(compression[0]); i++) {
    char *args[] = {"td-tmf", "--tar-compression",
                    (char *)compression[i].path, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK(strstr(out, compression[i].args) != NULL);
  }

  char tmpl[] = "/tmp/td-tmf-archive.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }

  struct {
    const char *name;
    const char *body;
    int want;
  } members[] = {
      {"ok.txt", "a.txt\nb/c\n", 0},
      {"dup.txt", "a.txt\na.txt\n", 3},
      {"trail.txt", "dir/\ndir\n", 3},
      {"escape.txt", "a\n../x\n", 3},
      {"abs.txt", "/etc/passwd\n", 3},
      {"drive.txt", "C:/x\n", 3},
      {"back.txt", "..\\\\x\n", 3},
      {"control.txt", "a\tb\n", 3},
      {"empty.txt", "", 3},
      {"blank.txt", "\n\n", 3},
      {"spaces.txt", "   \n", 3},
  };
  for (size_t i = 0; i < sizeof(members) / sizeof(members[0]); i++) {
    write_file(dir, members[i].name, members[i].body);
    char path[4096];
    CHECK(snprintf(path, sizeof(path), "%s/%s", dir, members[i].name) > 0);
    char *args[] = {"td-tmf", "--archive-members", path, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, members[i].want);
    if (members[i].want == 0) {
      CHECK(strstr(out, "ok=1\n") != NULL);
    }
    remove(path);
  }
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-archive: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-archive: ok\n");
  return 0;
}