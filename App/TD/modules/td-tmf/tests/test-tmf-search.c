/* test-tmf-search.c — recursive name search + file kind classification. */
#include "test.h"
#include "td-tmf-test-util.h"

#include <fcntl.h>
#include <stdio.h>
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

int main(void) {
  char root[] = "/tmp/td-tmf-search-XXXXXX";
  if (mkdtemp(root) == NULL) {
    perror("mkdtemp");
    return 1;
  }
  char out[32768];
  int status = -1;

  char alpha[4096], beta[4096], sub[4096], deep[4096], gamma[4096];
  char xfile[4096], zeta[4096], linkdir[4096];
  snprintf(alpha, sizeof(alpha), "%s/alpha.txt", root);
  snprintf(beta, sizeof(beta), "%s/beta.md", root);
  snprintf(sub, sizeof(sub), "%s/sub", root);
  snprintf(deep, sizeof(deep), "%s/sub/deep", root);
  snprintf(gamma, sizeof(gamma), "%s/sub/gamma.txt", root);
  snprintf(xfile, sizeof(xfile), "%s/sub/deep/x.txt", root);
  snprintf(zeta, sizeof(zeta), "%s/zeta", root);
  snprintf(linkdir, sizeof(linkdir), "%s/linkdir", root);

  if (mkdir(sub, 0700) != 0 || mkdir(deep, 0700) != 0 ||
      mkdir(zeta, 0700) != 0 || write_text(alpha, "a") != 0 ||
      write_text(beta, "bb") != 0 || write_text(gamma, "ggg") != 0 ||
      write_text(xfile, "xxxx") != 0) {
    perror("fixture");
    return 1;
  }
  if (symlink("sub", linkdir) != 0) {
    perror("symlink");
    return 1;
  }

  /* case-insensitive substring search, symlinks not traversed */
  char *s1[] = {"td-tmf", "--search", root, "TXT", NULL};
  CHECK_EQ_INT(tmf_run(s1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "count=3\n") != NULL);
  CHECK(strstr(out, "truncated=0\n") != NULL);
  char hit_gamma[8192], hit_x[8192], hit_alpha[8192];
  snprintf(hit_gamma, sizeof(hit_gamma), "hit=file|3|%s\n", gamma);
  snprintf(hit_x, sizeof(hit_x), "hit=file|4|%s\n", xfile);
  snprintf(hit_alpha, sizeof(hit_alpha), "hit=file|1|%s\n", alpha);
  CHECK(strstr(out, hit_gamma) != NULL);
  CHECK(strstr(out, hit_x) != NULL);
  CHECK(strstr(out, hit_alpha) != NULL);
  /* order: alpha.txt (root), sub/gamma.txt, sub/deep/x.txt */
  const char *gpos = strstr(out, hit_gamma);
  const char *xpos = strstr(out, hit_x);
  const char *apos = strstr(out, hit_alpha);
  CHECK(gpos != NULL && xpos != NULL && apos != NULL);
  if (gpos != NULL && xpos != NULL && apos != NULL) {
    CHECK(apos < gpos && gpos < xpos);
  }

  /* relative path participates in matching (sub/deep, gamma.txt, x.txt) */
  char *s2[] = {"td-tmf", "--search", root, "sub/", NULL};
  CHECK_EQ_INT(tmf_run(s2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "count=3\n") != NULL);

  /* limit + truncation */
  char *s3[] = {"td-tmf", "--search", root, "txt", "1", NULL};
  CHECK_EQ_INT(tmf_run(s3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "count=1\n") != NULL);
  CHECK(strstr(out, "truncated=1\n") != NULL);
  CHECK(strstr(out, hit_alpha) != NULL);

  /* no match and empty query */
  char *s4[] = {"td-tmf", "--search", root, "nope", NULL};
  CHECK_EQ_INT(tmf_run(s4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "count=0\n") != NULL);
  CHECK(strstr(out, "truncated=0\n") != NULL);
  char *s5[] = {"td-tmf", "--search", root, "   ", NULL};
  CHECK_EQ_INT(tmf_run(s5, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "count=0\n") != NULL);

  /* missing root */
  char *s6[] = {"td-tmf", "--search", "/definitely/not/here", "x", NULL};
  CHECK_EQ_INT(tmf_run(s6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* file kind classification (extension lists from list.js) */
  struct {
    const char *name;
    const char *flag;
    const char *want;
  } kinds[] = {
      {"photo.PNG", NULL, "kind=image\n"},
      {"clip.mkv", NULL, "kind=video\n"},
      {"song.Flac", NULL, "kind=audio\n"},
      {"notes.MD", NULL, "kind=text\n"},
      {"blob.bin", NULL, "kind=other\n"},
      {".bashrc", NULL, "kind=other\n"},
      {"archive.tar.gz", NULL, "kind=other\n"},
      {"photo.png", "dir", "kind=dir\n"},
  };
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    char *args[] = {"td-tmf", "--file-kind", (char *)kinds[i].name,
                    (char *)kinds[i].flag, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, kinds[i].want) != NULL);
  }

  char *cleanup[] = {"td-tmf", "--remove", root, "recursive", NULL};
  CHECK_EQ_INT(tmf_run(cleanup, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-search: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-search: ok\n");
  return 0;
}
