/* test-tmf-archive-exec.c — archive create/extract through the system zip/tar
 * tools, including collision and malicious-member refusal. */
#include "test.h"
#include "td-tmf-test-util.h"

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

static int read_is(const char *path, const char *want) {
  char buf[256];
  int fd = open(path, O_RDONLY);
  if (fd < 0) {
    return 0;
  }
  ssize_t r = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (r < 0) {
    return 0;
  }
  buf[r] = '\0';
  return strcmp(buf, want) == 0;
}

static int exists(const char *path) {
  struct stat st;
  return lstat(path, &st) == 0;
}

int main(void) {
  char root[] = "/tmp/td-tmf-arch-XXXXXX";
  if (mkdtemp(root) == NULL) {
    perror("mkdtemp");
    return 1;
  }
  char out[16384];
  int status = -1;

  char src[4096], sub[4096], dest[4096], dest2[4096], dest3[4096];
  char dest4[4096], a_txt[4096], b_md[4096];
  snprintf(src, sizeof(src), "%s/src", root);
  snprintf(sub, sizeof(sub), "%s/src/sub", root);
  snprintf(dest, sizeof(dest), "%s/dest", root);
  snprintf(dest2, sizeof(dest2), "%s/dest2", root);
  snprintf(dest3, sizeof(dest3), "%s/dest3", root);
  snprintf(dest4, sizeof(dest4), "%s/dest4", root);
  snprintf(a_txt, sizeof(a_txt), "%s/src/a.txt", root);
  snprintf(b_md, sizeof(b_md), "%s/src/sub/b.md", root);
  if (mkdir(src, 0700) != 0 || mkdir(sub, 0700) != 0 ||
      mkdir(dest, 0700) != 0 || mkdir(dest2, 0700) != 0 ||
      mkdir(dest3, 0700) != 0 || mkdir(dest4, 0700) != 0 ||
      write_text(a_txt, "hello") != 0 || write_text(b_md, "xyz") != 0) {
    perror("fixture");
    return 1;
  }

  /* zip: create + extract */
  {
    char *args[] = {"td-tmf", "--archive-create", src, "pack", "zip", a_txt,
                    sub, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char zpath[4096];
    snprintf(zpath, sizeof(zpath), "path=%s/src/pack.zip\n", root);
    CHECK(strstr(out, zpath) != NULL);
  }
  char zip_path[4096];
  snprintf(zip_path, sizeof(zip_path), "%s/src/pack.zip", root);
  CHECK(exists(zip_path));

  {
    char *args[] = {"td-tmf", "--archive-extract", zip_path, dest, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }
  char z_a[4096], z_b[4096], z_dir[4096];
  snprintf(z_dir, sizeof(z_dir), "%s/dest/pack", root);
  snprintf(z_a, sizeof(z_a), "%s/dest/pack/a.txt", root);
  snprintf(z_b, sizeof(z_b), "%s/dest/pack/sub/b.md", root);
  CHECK(exists(z_dir));
  CHECK(read_is(z_a, "hello"));
  CHECK(read_is(z_b, "xyz"));

  /* existing output folder is refused */
  {
    char *args[] = {"td-tmf", "--archive-extract", zip_path, dest, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  /* tar.gz: create + extract a subfolder */
  {
    char *args[] = {"td-tmf", "--archive-create", src, "pack2", "tar.gz", sub,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }
  char tgz_path[4096];
  snprintf(tgz_path, sizeof(tgz_path), "%s/src/pack2.tar.gz", root);
  CHECK(exists(tgz_path));
  {
    char *args[] = {"td-tmf", "--archive-extract", tgz_path, dest2, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }
  char tz_b[4096];
  snprintf(tz_b, sizeof(tz_b), "%s/dest2/pack2/sub/b.md", root);
  CHECK(read_is(tz_b, "xyz"));

  /* refusal cases: existing output, duplicate source, outside source,
   * bad name, unknown format */
  {
    char *args[] = {"td-tmf", "--archive-create", src, "pack", "zip", a_txt,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  {
    char *args[] = {"td-tmf", "--archive-create", src, "dup", "zip", a_txt,
                    a_txt, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  {
    char *outside = dest;
    char *args[] = {"td-tmf", "--archive-create", src, "out", "zip", outside,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  {
    char *args[] = {"td-tmf", "--archive-create", src, "x/y", "zip", a_txt,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  {
    char *args[] = {"td-tmf", "--archive-create", src, "rar", "rar", a_txt,
                    NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  /* malicious tar member "../evil.txt" is rejected before extraction */
  {
    char evil_tar[4096];
    snprintf(evil_tar, sizeof(evil_tar), "%s/src/evil.tar", root);
    char cmd[16384];
    snprintf(cmd, sizeof(cmd),
             "tar -cf '%s' -C '%s' --transform='s|^a.txt$|../evil.txt|' "
             "a.txt",
             evil_tar, src);
    CHECK_EQ_INT(system(cmd), 0);
    char *args[] = {"td-tmf", "--archive-extract", evil_tar, dest3, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  char evil_out[4096], evil_parent[4096];
  snprintf(evil_out, sizeof(evil_out), "%s/dest3/evil.txt", root);
  snprintf(evil_parent, sizeof(evil_parent), "%s/evil.txt", root);
  CHECK(!exists(evil_out));
  CHECK(!exists(evil_parent));

  /* zip with a symlink member is rejected before extraction */
  {
    char link_src[4096], link_zip[4096];
    snprintf(link_src, sizeof(link_src), "%s/src/link", root);
    snprintf(link_zip, sizeof(link_zip), "%s/src/link.zip", root);
    CHECK_EQ_INT(symlink("a.txt", link_src), 0);
    /* archiving a symlink is refused by the creator */
    {
      char *args[] = {"td-tmf", "--archive-create", src, "sym", "zip",
                      link_src, NULL};
      CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
      CHECK_EQ_INT(status, 3);
    }
    char cmd[16384];
    snprintf(cmd, sizeof(cmd), "zip -y -j -q '%s' '%s'", link_zip, link_src);
    CHECK_EQ_INT(system(cmd), 0);
    char *args[] = {"td-tmf", "--archive-extract", link_zip, dest4, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    unlink(link_src);
  }
  char link_out[4096];
  snprintf(link_out, sizeof(link_out), "%s/dest4/link", root);
  CHECK(!exists(link_out));

  char *cleanup[] = {"td-tmf", "--remove", root, "recursive", NULL};
  CHECK_EQ_INT(tmf_run(cleanup, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-archive-exec: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-archive-exec: ok\n");
  return 0;
}
