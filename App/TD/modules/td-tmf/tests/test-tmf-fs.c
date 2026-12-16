/* test-tmf-fs.c — real filesystem execution: list/mkdir/touch/rename/copy/
 * remove through the td-tmf CLI, in a private temp tree. */
#include "test.h"
#include "td-tmf-test-util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int write_text(const char *path, const char *text) {
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    return -1;
  }
  size_t len = strlen(text);
  ssize_t w = write(fd, text, len);
  close(fd);
  return w == (ssize_t)len ? 0 : -1;
}

static int path_exists(const char *path) {
  struct stat st;
  return lstat(path, &st) == 0;
}

int main(void) {
  char root[] = "/tmp/td-tmf-fs-XXXXXX";
  if (mkdtemp(root) == NULL) {
    perror("mkdtemp");
    return 1;
  }
  char out[16384];
  int status = -1;

  char work[4096];
  char sub[4096];
  char beta[4096];
  char nested[4096];
  snprintf(work, sizeof(work), "%s/work", root);
  snprintf(sub, sizeof(sub), "%s/work/alpha", root);
  snprintf(beta, sizeof(beta), "%s/work/beta.txt", root);
  snprintf(nested, sizeof(nested), "%s/work/tree/sub", root);
  if (mkdir(work, 0700) != 0) {
    perror("mkdir work");
    return 1;
  }
  if (mkdir(sub, 0700) != 0) {
    perror("mkdir sub");
    return 1;
  }
  if (write_text(beta, "hello") != 0) {
    perror("write_text");
    return 1;
  }

  /* name validation */
  const char *bad_names[] = {"", ".", "..", "a/b", "a\\b", "a\tb"};
  for (size_t i = 0; i < sizeof(bad_names) / sizeof(bad_names[0]); i++) {
    char *args[] = {"td-tmf", "--name-valid", (char *)bad_names[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "valid=0\n") != NULL);
  }
  char *good[] = {"td-tmf", "--name-valid", "ok name.txt", NULL};
  CHECK_EQ_INT(tmf_run(good, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  /* list: directories first, case-insensitive, sizes for files */
  char *l1[] = {"td-tmf", "--list", work, NULL};
  CHECK_EQ_INT(tmf_run(l1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "count=2\n") != NULL);
  CHECK(strstr(out, "entry=dir|0|alpha\n") != NULL);
  CHECK(strstr(out, "entry=file|5|beta.txt\n") != NULL);
  CHECK(strstr(out, "entry=dir|0|alpha\nentry=file|5|beta.txt\n") != NULL);

  /* mkdir / duplicate rejection */
  char *m1[] = {"td-tmf", "--mkdir", work, "gamma", NULL};
  CHECK_EQ_INT(tmf_run(m1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=") != NULL && strstr(out, "/gamma\n") != NULL);
  CHECK_EQ_INT(tmf_run(m1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* touch / duplicate rejection (O_EXCL) */
  char *t1[] = {"td-tmf", "--touch", work, "empty.txt", NULL};
  CHECK_EQ_INT(tmf_run(t1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  char empty_path[4096];
  snprintf(empty_path, sizeof(empty_path), "%s/work/empty.txt", root);
  CHECK(path_exists(empty_path));
  CHECK_EQ_INT(tmf_run(t1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* rename and failure cases */
  char renamed[4096];
  snprintf(renamed, sizeof(renamed), "%s/work/renamed.txt", root);
  char *r1[] = {"td-tmf", "--rename", beta, renamed, NULL};
  CHECK_EQ_INT(tmf_run(r1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(path_exists(renamed) && !path_exists(beta));
  char *r2[] = {"td-tmf", "--rename", renamed, renamed, NULL};
  CHECK_EQ_INT(tmf_run(r2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *r3[] = {"td-tmf", "--rename", renamed, sub, NULL};
  CHECK_EQ_INT(tmf_run(r3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* copy collisions: "renamed (copy).txt" then "(copy 2)" */
  char *c1[] = {"td-tmf", "--copy", renamed, work, NULL};
  CHECK_EQ_INT(tmf_run(c1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=") != NULL && strstr(out, "(copy).txt\n") != NULL);
  CHECK_EQ_INT(tmf_run(c1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=") != NULL && strstr(out, "(copy 2).txt\n") != NULL);

  /* copy a nested tree through a symlink and a subfolder */
  char tree[4096];
  snprintf(tree, sizeof(tree), "%s/work/tree", root);
  if (mkdir(tree, 0700) != 0) {
    perror("mkdir tree");
    return 1;
  }
  mkdir(nested, 0700);
  char deep[4096];
  snprintf(deep, sizeof(deep), "%s/work/tree/sub/deep.txt", root);
  if (write_text(deep, "deep") != 0) {
    perror("write_text deep");
    return 1;
  }
  char link_path[4096];
  snprintf(link_path, sizeof(link_path), "%s/work/tree/link.txt", root);
  CHECK_EQ_INT(symlink("renamed.txt", link_path), 0);
  char *c2[] = {"td-tmf", "--copy", tree, sub, NULL};
  CHECK_EQ_INT(tmf_run(c2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  char copied_deep[4096];
  snprintf(copied_deep, sizeof(copied_deep), "%s/work/alpha/tree/sub/deep.txt",
           root);
  CHECK(path_exists(copied_deep));
  char copied_link[4096];
  snprintf(copied_link, sizeof(copied_link), "%s/work/alpha/tree/link.txt",
           root);
  struct stat lst;
  CHECK(lstat(copied_link, &lst) == 0 && S_ISLNK(lst.st_mode));

  /* listing a symlink target: follow for kind/size, broken link marked */
  char broken[4096];
  snprintf(broken, sizeof(broken), "%s/work/broken", root);
  CHECK_EQ_INT(symlink("missing-target", broken), 0);
  char *l2[] = {"td-tmf", "--list", work, NULL};
  CHECK_EQ_INT(tmf_run(l2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "entry=dir|0|alpha\n") != NULL);
  CHECK(strstr(out, "entry=broken|0|broken\n") != NULL);
  CHECK(strstr(out, "entry=dir|0|tree\n") != NULL);
  CHECK(strstr(out, "entry=file|5|renamed.txt\n") != NULL);

  /* remove: file, non-empty dir refusal, recursive dir, root refusal */
  char *d1[] = {"td-tmf", "--remove", empty_path, NULL};
  CHECK_EQ_INT(tmf_run(d1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(!path_exists(empty_path));
  char nested_dir[4096];
  snprintf(nested_dir, sizeof(nested_dir), "%s/work/tree", root);
  char *d2[] = {"td-tmf", "--remove", nested_dir, NULL};
  CHECK_EQ_INT(tmf_run(d2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *d3[] = {"td-tmf", "--remove", nested_dir, "recursive", NULL};
  CHECK_EQ_INT(tmf_run(d3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(!path_exists(nested_dir));
  char *d4[] = {"td-tmf", "--remove", "/", "recursive", NULL};
  CHECK_EQ_INT(tmf_run(d4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *d5[] = {"td-tmf", "--remove", "/definitely/not/here", NULL};
  CHECK_EQ_INT(tmf_run(d5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* cleanup */
  char *d6[] = {"td-tmf", "--remove", root, "recursive", NULL};
  CHECK_EQ_INT(tmf_run(d6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-fs: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-fs: ok\n");
  return 0;
}
