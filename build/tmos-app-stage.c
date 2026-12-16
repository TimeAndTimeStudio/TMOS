#define _GNU_SOURCE
/* tmos-app-stage.c — stage the packed TM* app archives (C replacement for
 * build/stage-tmos-apps.cjs).
 *
 * Usage: tmos-app-stage APP_ROOT DEST_DIR
 *
 * Reads config/app-versions.json, copies each configured archive from
 * TMOS-data/output/apps (TMB lives under TMB/browser) into DEST_DIR, and writes
 * installed-apps.txt + app-versions.json.  No Node.js is used.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_APPS 32
#define VER_LEN 64

struct app_ver {
  char id[32];
  char version[VER_LEN];
};

static int parse_versions(const char *path, struct app_ver *out, int cap) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return -1;
  }
  char buf[8192];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  int count = 0;
  const char *p = buf;
  while ((p = strchr(p, '"')) != NULL && count < cap) {
    const char *key = p + 1;
    const char *key_end = strchr(key, '"');
    if (key_end == NULL) {
      break;
    }
    const char *colon = strchr(key_end, ':');
    if (colon == NULL) {
      break;
    }
    const char *q = strchr(colon, '"');
    if (q == NULL) {
      break;
    }
    const char *val = q + 1;
    const char *val_end = strchr(val, '"');
    if (val_end == NULL) {
      break;
    }
    size_t kl = (size_t)(key_end - key);
    size_t vl = (size_t)(val_end - val);
    if (kl < sizeof(out[count].id) && vl < VER_LEN && kl > 0 && vl > 0) {
      memcpy(out[count].id, key, kl);
      out[count].id[kl] = '\0';
      memcpy(out[count].version, val, vl);
      out[count].version[vl] = '\0';
      count++;
    }
    p = val_end + 1;
  }
  return count;
}

static int copy_file(const char *src, const char *dst) {
  int in = open(src, O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    return -1;
  }
  int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (out < 0) {
    close(in);
    return -1;
  }
  char buf[1 << 16];
  ssize_t r;
  int ok = 0;
  while ((r = read(in, buf, sizeof(buf))) > 0) {
    ssize_t off = 0;
    while (off < r) {
      ssize_t w = write(out, buf + off, (size_t)(r - off));
      if (w <= 0) {
        ok = -1;
        break;
      }
      off += w;
    }
    if (ok != 0) {
      break;
    }
  }
  if (r < 0) {
    ok = -1;
  }
  close(in);
  close(out);
  return ok;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: %s APP_ROOT DEST_DIR\n", argv[0]);
    return 2;
  }
  const char *app_root = argv[1];
  const char *dest = argv[2];
  const char *data_root = getenv("TMOS_DATA_ROOT");
  if (data_root == NULL || data_root[0] == '\0') {
    fprintf(stderr, "tmos-app-stage: TMOS_DATA_ROOT is not set\n");
    return 1;
  }
  char versions_path[4096];
  const char *versions_env = getenv("TMOS_APP_VERSIONS");
  if (versions_env != NULL && versions_env[0] != '\0') {
    snprintf(versions_path, sizeof(versions_path), "%s", versions_env);
  } else {
    snprintf(versions_path, sizeof(versions_path),
             "%s/../config/app-versions.json", app_root);
  }
  struct app_ver apps[MAX_APPS];
  int n = parse_versions(versions_path, apps, MAX_APPS);
  if (n <= 0) {
    fprintf(stderr, "tmos-app-stage: cannot read %s\n", versions_path);
    return 1;
  }
  if (mkdir(dest, 0755) != 0 && errno != EEXIST) {
    fprintf(stderr, "tmos-app-stage: cannot create %s: %s\n", dest, strerror(errno));
    return 1;
  }

  char manifest_path[4096];
  snprintf(manifest_path, sizeof(manifest_path), "%s/installed-apps.txt", dest);
  FILE *manifest = fopen(manifest_path, "w");
  if (manifest == NULL) {
    fprintf(stderr, "tmos-app-stage: cannot write %s\n", manifest_path);
    return 1;
  }
  fprintf(manifest, "TMOS GNOME applications\n\n");

  for (int i = 0; i < n; i++) {
    char src[4096];
    char filename[256];
    snprintf(filename, sizeof(filename), "%.31s-%.63s.tar.gz", apps[i].id,
             apps[i].version);
    if (strcmp(apps[i].id, "tmb") == 0) {
      snprintf(src, sizeof(src), "%s/output/apps/TMB/browser/%s", data_root,
               filename);
    } else {
      char upper[32];
      size_t k = 0;
      for (; apps[i].id[k] != '\0' && k + 1 < sizeof(upper); k++) {
        char c = apps[i].id[k];
        upper[k] = (char)((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
      }
      upper[k] = '\0';
      snprintf(src, sizeof(src), "%s/output/apps/%s/%s", data_root, upper,
               filename);
    }
    struct stat st;
    if (stat(src, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0) {
      fprintf(stderr, "tmos-app-stage: archive missing or empty: %s\n", src);
      fclose(manifest);
      return 1;
    }
    char dst[4096];
    snprintf(dst, sizeof(dst), "%s/%s", dest, filename);
    if (copy_file(src, dst) != 0) {
      fprintf(stderr, "tmos-app-stage: cannot copy %s: %s\n", src, strerror(errno));
      fclose(manifest);
      return 1;
    }
    char upper_name[32];
    size_t k = 0;
    for (; apps[i].id[k] != '\0' && k + 1 < sizeof(upper_name); k++) {
      char c = apps[i].id[k];
      upper_name[k] = (char)((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
    }
    upper_name[k] = '\0';
    fprintf(manifest, "%s %s %s\n", upper_name, apps[i].version, filename);
    printf("Staged %s %s from %s\n", upper_name, apps[i].version, src);
  }
  fclose(manifest);

  char dst_versions[4096];
  snprintf(dst_versions, sizeof(dst_versions), "%s/app-versions.json", dest);
  if (copy_file(versions_path, dst_versions) != 0) {
    fprintf(stderr, "tmos-app-stage: cannot copy versions file\n");
    return 1;
  }
  return 0;
}