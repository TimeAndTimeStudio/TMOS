/* td-tmf.c — TMF pure path/archive/disk models. */
#include "td-tmf.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_bounded(char *dst, size_t cap, const char *src) {
  if (cap == 0) {
    return;
  }
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static char *trim_in_place(char *s) {
  while (*s != '\0' && isspace((unsigned char)*s)) {
    s++;
  }
  size_t n = strlen(s);
  while (n > 0 && isspace((unsigned char)s[n - 1])) {
    s[--n] = '\0';
  }
  return s;
}

/* Collapse `.`/`..` and repeated slashes in an absolute path. */
static int normalize_abs(const char *in, char *out, size_t cap) {
  size_t stack[128];
  size_t depth = 0;
  size_t o = 0;
  if (in[0] != '/') {
    return TD_ERR_INVALID;
  }
  out[0] = '\0';
  const char *p = in;
  while (*p != '\0') {
    while (*p == '/') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *s = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t n = (size_t)(p - s);
    if (n == 1 && s[0] == '.') {
      continue;
    }
    if (n == 2 && s[0] == '.' && s[1] == '.') {
      if (depth > 0) {
        o = stack[--depth];
        out[o] = '\0';
      }
      continue;
    }
    if (o + 1 + n >= cap || depth >= sizeof(stack) / sizeof(stack[0])) {
      return TD_ERR_NOMEM;
    }
    stack[depth++] = o;
    out[o++] = '/';
    memcpy(out + o, s, n);
    o += n;
    out[o] = '\0';
  }
  if (o == 0) {
    copy_bounded(out, cap, "/");
  }
  return TD_OK;
}

static int path_within(const char *base, const char *path) {
  size_t bl = strlen(base);
  while (bl > 1 && base[bl - 1] == '/') {
    bl--;
  }
  if (bl == 1 && base[0] == '/') {
    return path[0] == '/';
  }
  if (strncmp(path, base, bl) != 0) {
    return 0;
  }
  if (path[bl] == '\0') {
    return 1;
  }
  return path[bl] == '/';
}

int td_tmf_resolve_within(const char *base, const char *target, char *out,
                          size_t cap) {
  if (base == NULL || target == NULL || out == NULL || cap == 0 ||
      base[0] != '/') {
    return TD_ERR_INVALID;
  }
  char base_norm[2048];
  if (normalize_abs(base, base_norm, sizeof(base_norm)) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char joined[4096];
  int n;
  if (target[0] == '/') {
    n = snprintf(joined, sizeof(joined), "%s", target);
  } else {
    n = snprintf(joined, sizeof(joined), "%s/%s", base_norm, target);
  }
  if (n < 0 || (size_t)n >= sizeof(joined)) {
    return TD_ERR_INVALID;
  }
  char resolved[4096];
  int rc = normalize_abs(joined, resolved, sizeof(resolved));
  if (rc != TD_OK) {
    return rc;
  }
  if (!path_within(base_norm, resolved)) {
    return TD_ERR_INVALID;
  }
  if (strlen(resolved) >= cap) {
    return TD_ERR_NOMEM;
  }
  copy_bounded(out, cap, resolved);
  return TD_OK;
}

int td_tmf_abs_path(const char *cwd, const char *value, char *out,
                    size_t cap) {
  if (cwd == NULL || value == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  char buf[4096];
  size_t n = strlen(value);
  if (n >= sizeof(buf)) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, value, n + 1);
  char *trimmed = trim_in_place(buf);
  if (trimmed[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char joined[8192];
  int m;
  if (trimmed[0] == '/') {
    m = snprintf(joined, sizeof(joined), "%s", trimmed);
  } else {
    if (cwd[0] != '/') {
      return TD_ERR_INVALID;
    }
    m = snprintf(joined, sizeof(joined), "%s/%s", cwd, trimmed);
  }
  if (m < 0 || (size_t)m >= sizeof(joined)) {
    return TD_ERR_INVALID;
  }
  char resolved[8192];
  int rc = normalize_abs(joined, resolved, sizeof(resolved));
  if (rc != TD_OK) {
    return rc;
  }
  if (strlen(resolved) >= cap) {
    return TD_ERR_NOMEM;
  }
  copy_bounded(out, cap, resolved);
  return TD_OK;
}

static size_t ext_offset(const char *name) {
  size_t len = strlen(name);
  size_t dot = len;
  while (dot > 0 && name[dot - 1] != '.') {
    dot--;
  }
  if (dot == 0) {
    return len; /* no dot */
  }
  dot--; /* index of '.' */
  if (dot == 0) {
    return len; /* dotfile: no extension */
  }
  return dot;
}

int td_tmf_copy_name(const char *name, unsigned number, char *out,
                     size_t cap) {
  if (name == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t cut = ext_offset(name);
  const char *ext = name + cut;
  int m;
  if (number > 1) {
    m = snprintf(out, cap, "%.*s (copy %u)%s", (int)cut, name, number, ext);
  } else {
    m = snprintf(out, cap, "%.*s (copy)%s", (int)cut, name, ext);
  }
  if (m < 0 || (size_t)m >= cap) {
    return TD_ERR_NOMEM;
  }
  return TD_OK;
}

static int ends_with_ci(const char *s, const char *suffix) {
  size_t sl = strlen(s);
  size_t fl = strlen(suffix);
  if (fl > sl) {
    return 0;
  }
  for (size_t i = 0; i < fl; i++) {
    if (tolower((unsigned char)s[sl - fl + i]) != suffix[i]) {
      return 0;
    }
  }
  return 1;
}

static const char *tar_suffixes[] = {".tar",    ".tar.gz", ".tgz",
                                     ".tar.bz2", ".tbz2",  ".tar.xz",
                                     ".txz",     ".tar.zst", ".tzst"};

const char *td_tmf_archive_kind(const char *path) {
  if (path == NULL) {
    return NULL;
  }
  if (ends_with_ci(path, ".zip")) {
    return "zip";
  }
  for (size_t i = 0; i < sizeof(tar_suffixes) / sizeof(tar_suffixes[0]); i++) {
    if (ends_with_ci(path, tar_suffixes[i])) {
      return "tar";
    }
  }
  return NULL;
}

int td_tmf_archive_folder(const char *path, char *out, size_t cap) {
  if (path == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t path_len = strlen(path);
  while (path_len > 1 && path[path_len - 1] == '/') {
    path_len--;
  }
  char trimmed[4096];
  if (path_len >= sizeof(trimmed)) {
    return TD_ERR_NOMEM;
  }
  memcpy(trimmed, path, path_len);
  trimmed[path_len] = '\0';
  const char *base = strrchr(trimmed, '/');
  base = base != NULL ? base + 1 : trimmed;
  size_t base_len = strlen(base);
  size_t cut = base_len;
  const char *suffixes[10];
  size_t count = 0;
  suffixes[count++] = ".zip";
  for (size_t i = 0; i < sizeof(tar_suffixes) / sizeof(tar_suffixes[0]); i++) {
    suffixes[count++] = tar_suffixes[i];
  }
  for (size_t i = 0; i < count; i++) {
    if (ends_with_ci(base, suffixes[i])) {
      size_t sl = strlen(suffixes[i]);
      if (base_len - sl < cut) {
        cut = base_len - sl;
      }
    }
  }
  if (cut == 0) {
    cut = base_len;
  }
  if (cut >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, base, cut);
  out[cut] = '\0';
  return TD_OK;
}

const char *td_tmf_tar_compression(const char *path) {
  if (path == NULL) {
    return "";
  }
  if (ends_with_ci(path, ".tar.gz") || ends_with_ci(path, ".tgz")) {
    return "-z";
  }
  if (ends_with_ci(path, ".tar.bz2") || ends_with_ci(path, ".tbz2")) {
    return "-j";
  }
  if (ends_with_ci(path, ".tar.xz") || ends_with_ci(path, ".txz")) {
    return "-J";
  }
  if (ends_with_ci(path, ".tar.zst") || ends_with_ci(path, ".tzst")) {
    return "--zstd";
  }
  return "";
}

int td_tmf_archive_members_valid(const char *listing) {
  if (listing == NULL) {
    return TD_ERR_INVALID;
  }
  size_t len = strlen(listing);
  if (len == 0) {
    return TD_ERR_INVALID;
  }
  int has_content = 0;
  for (size_t i = 0; i < len; i++) {
    if (!isspace((unsigned char)listing[i])) {
      has_content = 1;
      break;
    }
  }
  if (!has_content) {
    return TD_ERR_INVALID;
  }
  char *names = malloc(len + 1);
  if (names == NULL) {
    return TD_ERR_NOMEM;
  }
  size_t *offsets = malloc(sizeof(size_t) * 1024);
  if (offsets == NULL) {
    free(names);
    return TD_ERR_NOMEM;
  }
  size_t count = 0;
  size_t name_used = 0;
  int ok = 1;
  const char *p = listing;
  while (*p != '\0' && ok) {
    const char *end = strchr(p, '\n');
    size_t n = end != NULL ? (size_t)(end - p) : strlen(p);
    if (n > 0 && p[n - 1] == '\r') {
      n--;
    }
    if (n > 0) {
      if (count >= 1024) {
        ok = 0;
        break;
      }
      for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x20 || c == 0x7f) {
          ok = 0;
          break;
        }
      }
      if (ok) {
        char *name = names + name_used;
        size_t k = 0;
        for (size_t i = 0; i < n; i++) {
          char c = p[i] == '\\' ? '/' : p[i];
          name[k++] = c;
        }
        name[k] = '\0';
        if (name[0] == '/' ||
            (k >= 2 && isalpha((unsigned char)name[0]) && name[1] == ':')) {
          ok = 0;
        }
        size_t seg_start = 0;
        for (size_t i = 0; i <= k && ok; i++) {
          if (i != k && name[i] != '/') {
            continue;
          }
          size_t seg_len = i - seg_start;
          if (seg_len == 2 && name[seg_start] == '.' &&
              name[seg_start + 1] == '.') {
            ok = 0;
          }
          seg_start = i + 1;
        }
        while (k > 0 && name[k - 1] == '/') {
          name[--k] = '\0';
        }
        for (size_t i = 0; i < count && ok; i++) {
          if (strcmp(names + offsets[i], name) == 0) {
            ok = 0;
          }
        }
        if (ok) {
          offsets[count++] = name_used;
          name_used += k + 1;
        }
      }
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  if (count == 0) {
    ok = 0;
  }
  free(offsets);
  free(names);
  return ok ? TD_OK : TD_ERR_INVALID;
}

static int fs_in(const char *fstype, const char *const *set, size_t n) {
  if (fstype == NULL) {
    return 0;
  }
  char lower[32];
  size_t len = strlen(fstype);
  if (len >= sizeof(lower)) {
    return 0;
  }
  for (size_t i = 0; i <= len; i++) {
    lower[i] = (char)tolower((unsigned char)fstype[i]);
  }
  for (size_t i = 0; i < n; i++) {
    if (strcmp(lower, set[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

int td_tmf_fs_auto_mount(const char *fstype) {
  static const char *const set[] = {"ext2",  "ext3", "ext4", "btrfs",
                                    "xfs",   "f2fs", "vfat", "fat",
                                    "exfat", "ntfs", "ntfs3"};
  return fs_in(fstype, set, sizeof(set) / sizeof(set[0]));
}

int td_tmf_fs_mount_uid_gid(const char *fstype) {
  static const char *const set[] = {"vfat", "fat", "exfat", "ntfs", "ntfs3"};
  return fs_in(fstype, set, sizeof(set) / sizeof(set[0]));
}

int td_tmf_fs_root_ownership(const char *fstype) {
  static const char *const set[] = {"ext2", "ext3", "ext4",
                                    "btrfs", "xfs", "f2fs"};
  return fs_in(fstype, set, sizeof(set) / sizeof(set[0]));
}

int td_tmf_device_path_valid(const char *path) {
  if (path == NULL || strncmp(path, "/dev/", 5) != 0) {
    return 0;
  }
  size_t len = strlen(path);
  if (len <= 5) {
    return 0;
  }
  for (size_t i = 5; i < len; i++) {
    char c = path[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '.' || c == '/' ||
          c == '+' || c == '-')) {
      return 0;
    }
  }
  if (strstr(path, "..") != NULL) {
    return 0;
  }
  return 1;
}

int td_tmf_uuid_valid(const char *uuid) {
  if (uuid == NULL) {
    return 0;
  }
  size_t len = strlen(uuid);
  if (len < 8 || len > 64) {
    return 0;
  }
  for (size_t i = 0; i < len; i++) {
    char c = uuid[i];
    if (!(isxdigit((unsigned char)c) || c == '-')) {
      return 0;
    }
  }
  return 1;
}

int td_tmf_fstype_valid(const char *fstype) {
  if (fstype == NULL) {
    return 0;
  }
  size_t len = strlen(fstype);
  if (len < 1 || len > 32) {
    return 0;
  }
  for (size_t i = 0; i < len; i++) {
    char c = fstype[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}