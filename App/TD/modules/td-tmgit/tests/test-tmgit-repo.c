/* test-tmgit-repo.c — create/init/add/commit/HEAD listing via the git CLI. */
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

static void write_file(const char *path, const char *body) {
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(body, f);
    fclose(f);
  }
}

int main(void) {
  char tmpl[] = "/tmp/td-tmgit-repo.XXXXXX";
  char *root = mkdtemp(tmpl);
  CHECK(root != NULL);
  if (root == NULL) {
    return 1;
  }
  char repo[4096];
  CHECK(snprintf(repo, sizeof(repo), "%s/demo", root) > 0);

  char out[16384];
  int status = -1;

  char *is_empty[] = {"td-tmgit", "--repo-is", root, NULL};
  CHECK_EQ_INT(tmgit_run(is_empty, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "repo=0\n") != NULL);

  char *create[] = {"td-tmgit", "--repo-create", root, "demo", NULL};
  CHECK_EQ_INT(tmgit_run(create, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=") != NULL);
  CHECK(strstr(out, "/demo\n") != NULL);

  char *is_repo[] = {"td-tmgit", "--repo-is", repo, NULL};
  CHECK_EQ_INT(tmgit_run(is_repo, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "repo=1\n") != NULL);

  char *empty_files[] = {"td-tmgit", "--repo-files", repo, NULL};
  CHECK_EQ_INT(tmgit_run(empty_files, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "files=0\n") != NULL);

  char a[4096];
  char bdir[4096];
  char b[4096];
  CHECK(snprintf(a, sizeof(a), "%s/a.txt", repo) > 0);
  CHECK(snprintf(bdir, sizeof(bdir), "%s/dir", repo) > 0);
  CHECK(snprintf(b, sizeof(b), "%s/b.bin", bdir) > 0);
  write_file(a, "hello");
  CHECK_EQ_INT(mkdir(bdir, 0755), 0);
  write_file(b, "xyz");

  char *add[] = {"td-tmgit", "--repo-add", repo, NULL};
  CHECK_EQ_INT(tmgit_run(add, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "ok=1\n") != NULL);

  char *commit[] = {"td-tmgit", "--repo-commit", repo, "Add files", NULL};
  CHECK_EQ_INT(tmgit_run(commit, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "ok=1\n") != NULL);

  char *files[] = {"td-tmgit", "--repo-files", repo, NULL};
  CHECK_EQ_INT(tmgit_run(files, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "files=2\n") != NULL);
  CHECK(strstr(out, "file path=a.txt size=5 sha=") != NULL);
  CHECK(strstr(out, "file path=dir/b.bin size=3 sha=") != NULL);

  /* A second commit is allowed; a directory without .git is not a repo. */
  write_file(a, "hello2");
  CHECK_EQ_INT(tmgit_run(add, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  char *commit2[] = {"td-tmgit", "--repo-commit", repo, "Update", NULL};
  CHECK_EQ_INT(tmgit_run(commit2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK_EQ_INT(tmgit_run(files, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "file path=a.txt size=6 sha=") != NULL);

  char plain[4096];
  CHECK(snprintf(plain, sizeof(plain), "%s/plain", root) > 0);
  CHECK_EQ_INT(mkdir(plain, 0755), 0);
  char *commit_plain[] = {"td-tmgit", "--repo-commit", plain, "x", NULL};
  CHECK_EQ_INT(tmgit_run(commit_plain, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *bad_name[] = {"td-tmgit", "--repo-create", root, "bad name", NULL};
  CHECK_EQ_INT(tmgit_run(bad_name, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  remove_tree(root);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmgit-repo: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmgit-repo: ok\n");
  return 0;
}