/* test-tmc-mirror.c — exec td-tmc model modes and check the DNF mirror output. */
#include "test.h"
#include "td-tmc-test-util.h"

static int count_substr(const char *text, const char *needle) {
  int count = 0;
  size_t n = strlen(needle);
  const char *p = text;
  while ((p = strstr(p, needle)) != NULL) {
    count++;
    p += n;
  }
  return count;
}

int main(void) {
  char out[16384];
  int status = -1;

  char *version[] = {"td-tmc", "--version", NULL};
  CHECK_EQ_INT(tmc_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmc 0.1.0") != NULL);

  char *presets[] = {"td-tmc", "--mirror", NULL};
  CHECK_EQ_INT(tmc_run(presets, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "mirrors=3") != NULL);
  CHECK(strstr(out, "default=official") != NULL);
  CHECK(strstr(out, "mirror id=huawei label=Huawei Cloud") != NULL);
  CHECK(strstr(out, "mirror id=freedif") != NULL);

  char *plan[] = {"td-tmc", "--mirror-plan", "official", NULL};
  CHECK_EQ_INT(tmc_run(plan, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "[fedora]") != NULL);
  CHECK(strstr(out, "[updates]") != NULL);
  CHECK(strstr(out, "name=Fedora $releasever - $basearch") != NULL);
  CHECK(strstr(out,
               "baseurl=https://dl.fedoraproject.org/pub/fedora/linux/releases/"
               "$releasever/Everything/$basearch/os/") != NULL);
  CHECK(strstr(out,
               "baseurl=https://mirrors.huaweicloud.com/repository/fedora/"
               "releases/$releasever/Everything/$basearch/os/") != NULL);
  CHECK(strstr(out,
               "baseurl=https://mirror.freedif.org/fedora/fedora/linux/updates/"
               "$releasever/Everything/$basearch/") != NULL);
  CHECK(strstr(out, "gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-"
                    "$releasever-primary") != NULL);
  CHECK_EQ_INT(count_substr(out, "baseurl="), 6);

  char *one[] = {"td-tmc", "--mirror-plan", "huawei", NULL};
  CHECK_EQ_INT(tmc_run(one, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK_EQ_INT(count_substr(out, "baseurl="), 2);
  CHECK(strstr(out, "mirrors.huaweicloud.com/repository/fedora/updates/"
                    "$releasever/Everything/$basearch/") != NULL);
  CHECK(strstr(out, "dl.fedoraproject.org") == NULL);

  char *bad[] = {"td-tmc", "--mirror-plan", "nope", NULL};
  CHECK_EQ_INT(tmc_run(bad, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *official_urls[] = {
      "td-tmc", "--classify",
      "https://dl.fedoraproject.org/pub/fedora/linux/releases/$releasever/"
      "Everything/$basearch/os/,"
      "https://mirrors.huaweicloud.com/repository/fedora/releases/$releasever/"
      "Everything/$basearch/os/,"
      "https://mirror.freedif.org/fedora/fedora/linux/releases/$releasever/"
      "Everything/$basearch/os/",
      NULL};
  CHECK_EQ_INT(tmc_run(official_urls, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "preset=official") != NULL);

  char *huawei_urls[] = {
      "td-tmc", "--classify",
      "https://mirrors.huaweicloud.com/repository/fedora/releases/$releasever/"
      "Everything/$basearch/os/",
      NULL};
  CHECK_EQ_INT(tmc_run(huawei_urls, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "preset=huawei") != NULL);

  char *none_urls[] = {
      "td-tmc", "--classify",
      "https://example.com/fedora/releases/$releasever/Everything/$basearch/os/",
      NULL};
  CHECK_EQ_INT(tmc_run(none_urls, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "preset=none") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-mirror: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-mirror: ok\n");
  return 0;
}
