/* td-tmf-fs.c — TMF filesystem execution (list/create/rename/copy/remove).
 *
 * Mirrors App/TMF src/files/{list,manage}.js semantics in C:
 *   - only entries owned by the current uid may be renamed/copied/removed
 *     (symlinks are judged by their target);
 *   - symlinks are copied as links and never traversed by removal;
 *   - copy collisions pick "name (copy N).ext".
 */
#include "td-tmf.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define TMF_DEPTH_MAX 64

static int join_path(const char *dir, const char *name, char *out,
                     size_t cap) {
  size_t dl = strlen(dir);
  size_t nl = strlen(name);
  int slash = dl > 0 && dir[dl - 1] != '/';
  if (dl + (size_t)slash + nl + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, dir, dl);
  size_t o = dl;
  if (slash) {
    out[o++] = '/';
  }
  memcpy(out + o, name, nl + 1);
  return TD_OK;
}

static int owned_by_me(const char *path, const struct stat *st) {
  if (st->st_uid == geteuid()) {
    return 1;
  }
  if (S_ISLNK(st->st_mode)) {
    struct stat target;
    if (stat(path, &target) == 0 && target.st_uid == geteuid()) {
      return 1;
    }
  }
  return 0;
}

int td_tmf_name_valid(const char *name) {
  if (name == NULL) {
    return 0;
  }
  size_t n = strlen(name);
  if (n == 0 || n > 255) {
    return 0;
  }
  if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)name[i];
    if (c == '/' || c == '\\' || c < 0x20 || c == 0x7f) {
      return 0;
    }
  }
  return 1;
}

static int entry_cmp(const void *a, const void *b) {
  const td_tmf_entry *ea = a;
  const td_tmf_entry *eb = b;
  if (ea->is_dir != eb->is_dir) {
    return ea->is_dir ? -1 : 1;
  }
  int cmp = strcasecmp(ea->name, eb->name);
  if (cmp != 0) {
    return cmp;
  }
  return strcmp(ea->name, eb->name);
}

int td_tmf_list_dir(const char *path, td_tmf_entry *out, size_t cap,
                    size_t *count) {
  if (path == NULL || out == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  DIR *dir = opendir(path);
  if (dir == NULL) {
    return errno == ENOENT ? TD_ERR_NOTFOUND : TD_ERR_IO;
  }
  size_t n = 0;
  struct dirent *de;
  while ((de = readdir(dir)) != NULL) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    if (n == cap) {
      closedir(dir);
      return TD_ERR_NOMEM;
    }
    char full[PATH_MAX];
    if (join_path(path, de->d_name, full, sizeof(full)) != TD_OK) {
      continue;
    }
    struct stat lst;
    if (lstat(full, &lst) != 0) {
      continue;
    }
    td_tmf_entry *e = &out[n];
    memset(e, 0, sizeof(*e));
    size_t name_len = strlen(de->d_name);
    if (name_len >= sizeof(e->name)) {
      name_len = sizeof(e->name) - 1;
    }
    memcpy(e->name, de->d_name, name_len);
    e->name[name_len] = '\0';
    e->is_symlink = S_ISLNK(lst.st_mode) ? 1 : 0;
    e->is_dir = S_ISDIR(lst.st_mode) ? 1 : 0;
    if (e->is_symlink) {
      struct stat target;
      if (stat(full, &target) != 0) {
        e->broken = 1;
      } else {
        e->is_dir = S_ISDIR(target.st_mode) ? 1 : 0;
        e->size = S_ISREG(target.st_mode) ? (unsigned long long)target.st_size
                                          : 0;
      }
    } else if (S_ISREG(lst.st_mode)) {
      e->size = (unsigned long long)lst.st_size;
    }
    n++;
  }
  closedir(dir);
  qsort(out, n, sizeof(out[0]), entry_cmp);
  *count = n;
  return TD_OK;
}

static int mkdir_at(const char *parent, const char *name, char *out,
                    size_t cap) {
  if (!td_tmf_name_valid(name)) {
    return TD_ERR_INVALID;
  }
  struct stat pst;
  if (stat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(parent, &pst)) {
    return TD_ERR_INVALID;
  }
  char path[PATH_MAX];
  if (join_path(parent, name, path, sizeof(path)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  if (mkdir(path, 0777) != 0) {
    return errno == EEXIST ? TD_ERR_INVALID : TD_ERR_IO;
  }
  size_t n = strlen(path);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, path, n + 1);
  return TD_OK;
}

int td_tmf_mkdir(const char *parent, const char *name, char *out,
                 size_t cap) {
  return mkdir_at(parent, name, out, cap);
}

int td_tmf_touch(const char *parent, const char *name, char *out,
                 size_t cap) {
  if (!td_tmf_name_valid(name)) {
    return TD_ERR_INVALID;
  }
  struct stat pst;
  if (stat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(parent, &pst)) {
    return TD_ERR_INVALID;
  }
  char path[PATH_MAX];
  if (join_path(parent, name, path, sizeof(path)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
  if (fd < 0) {
    return errno == EEXIST ? TD_ERR_INVALID : TD_ERR_IO;
  }
  close(fd);
  size_t n = strlen(path);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, path, n + 1);
  return TD_OK;
}

int td_tmf_rename(const char *from, const char *to, char *out, size_t cap) {
  if (from == NULL || to == NULL || strcmp(from, to) == 0) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(from, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(from, &st)) {
    return TD_ERR_INVALID;
  }
  struct stat dst;
  if (lstat(to, &dst) == 0) {
    return TD_ERR_INVALID;
  }
  char parent[PATH_MAX];
  size_t tl = strlen(to);
  if (tl >= sizeof(parent)) {
    return TD_ERR_NOMEM;
  }
  memcpy(parent, to, tl + 1);
  char *slash = strrchr(parent, '/');
  if (slash == NULL) {
    return TD_ERR_INVALID;
  }
  if (slash == parent) {
    parent[1] = '\0';
  } else {
    *slash = '\0';
  }
  struct stat pst;
  if (stat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (rename(from, to) != 0) {
    return TD_ERR_IO;
  }
  size_t n = strlen(to);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, to, n + 1);
  return TD_OK;
}

static int copy_file(const char *src, const char *dst, const struct stat *st) {
  int in = open(src, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (in < 0) {
    return TD_ERR_IO;
  }
  int out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                 (mode_t)(st->st_mode & 0777));
  if (out < 0) {
    close(in);
    return errno == EEXIST ? TD_ERR_INVALID : TD_ERR_IO;
  }
  int rc = TD_OK;
  char buf[65536];
  for (;;) {
    ssize_t r = read(in, buf, sizeof(buf));
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      rc = TD_ERR_IO;
      break;
    }
    if (r == 0) {
      break;
    }
    ssize_t off = 0;
    while (off < r) {
      ssize_t w = write(out, buf + off, (size_t)(r - off));
      if (w < 0) {
        if (errno == EINTR) {
          continue;
        }
        rc = TD_ERR_IO;
        break;
      }
      off += w;
    }
    if (rc != TD_OK) {
      break;
    }
  }
  if (close(out) != 0 && rc == TD_OK) {
    rc = TD_ERR_IO;
  }
  close(in);
  if (rc != TD_OK) {
    unlink(dst);
  }
  return rc;
}

static int copy_entry(const char *src, const char *dst, int depth) {
  if (depth > TMF_DEPTH_MAX) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(src, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(src, &st)) {
    return TD_ERR_INVALID;
  }
  if (S_ISLNK(st.st_mode)) {
    char target[PATH_MAX];
    ssize_t n = readlink(src, target, sizeof(target) - 1);
    if (n < 0) {
      return TD_ERR_IO;
    }
    target[n] = '\0';
    return symlink(target, dst) == 0 ? TD_OK : TD_ERR_IO;
  }
  if (S_ISDIR(st.st_mode)) {
    if (mkdir(dst, (mode_t)(st.st_mode & 0777)) != 0) {
      return errno == EEXIST ? TD_ERR_INVALID : TD_ERR_IO;
    }
    DIR *dir = opendir(src);
    if (dir == NULL) {
      return TD_ERR_IO;
    }
    int rc = TD_OK;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
      if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
        continue;
      }
      char child_src[PATH_MAX];
      char child_dst[PATH_MAX];
      if (join_path(src, de->d_name, child_src, sizeof(child_src)) != TD_OK ||
          join_path(dst, de->d_name, child_dst, sizeof(child_dst)) != TD_OK) {
        rc = TD_ERR_NOMEM;
        break;
      }
      rc = copy_entry(child_src, child_dst, depth + 1);
      if (rc != TD_OK) {
        break;
      }
    }
    closedir(dir);
    return rc;
  }
  if (S_ISREG(st.st_mode)) {
    return copy_file(src, dst, &st);
  }
  return TD_ERR_INVALID;
}

static const char *base_name(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash == NULL ? path : slash + 1;
}

int td_tmf_copy(const char *from, const char *to_dir, char *out,
                size_t cap) {
  if (from == NULL || to_dir == NULL || from[0] == '\0' ||
      to_dir[0] == '\0') {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(from, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(from, &st)) {
    return TD_ERR_INVALID;
  }
  struct stat dst_dir;
  if (stat(to_dir, &dst_dir) != 0 || !S_ISDIR(dst_dir.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(to_dir, &dst_dir)) {
    return TD_ERR_INVALID;
  }
  const char *base = base_name(from);
  char candidate[PATH_MAX];
  if (join_path(to_dir, base, candidate, sizeof(candidate)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  struct stat existing;
  if (lstat(candidate, &existing) == 0) {
    int placed = 0;
    for (unsigned n = 1; n <= 9999 && !placed; n++) {
      char name[1024];
      if (td_tmf_copy_name(base, n, name, sizeof(name)) != TD_OK) {
        return TD_ERR_NOMEM;
      }
      if (join_path(to_dir, name, candidate, sizeof(candidate)) != TD_OK) {
        return TD_ERR_NOMEM;
      }
      if (lstat(candidate, &existing) != 0) {
        placed = 1;
      }
    }
    if (!placed) {
      return TD_ERR_BUSY;
    }
  }
  int rc = copy_entry(from, candidate, 0);
  if (rc != TD_OK) {
    return rc;
  }
  size_t n = strlen(candidate);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, candidate, n + 1);
  return TD_OK;
}

static int remove_entry(const char *path, int recursive, int depth) {
  if (depth > TMF_DEPTH_MAX) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(path, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(path, &st)) {
    return TD_ERR_INVALID;
  }
  if (S_ISDIR(st.st_mode)) {
    if (!recursive) {
      return rmdir(path) == 0 ? TD_OK : TD_ERR_IO;
    }
    DIR *dir = opendir(path);
    if (dir == NULL) {
      return TD_ERR_IO;
    }
    int rc = TD_OK;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
      if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
        continue;
      }
      char child[PATH_MAX];
      if (join_path(path, de->d_name, child, sizeof(child)) != TD_OK) {
        rc = TD_ERR_NOMEM;
        break;
      }
      rc = remove_entry(child, 1, depth + 1);
      if (rc != TD_OK) {
        break;
      }
    }
    closedir(dir);
    if (rc != TD_OK) {
      return rc;
    }
    return rmdir(path) == 0 ? TD_OK : TD_ERR_IO;
  }
  return unlink(path) == 0 ? TD_OK : TD_ERR_IO;
}

int td_tmf_remove(const char *path, int recursive) {
  if (path == NULL || path[0] == '\0' || strcmp(path, "/") == 0) {
    return TD_ERR_INVALID;
  }
  return remove_entry(path, recursive != 0, 0);
}

static int ext_in(const char *ext, const char *const *set, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (strcmp(ext, set[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

const char *td_tmf_file_kind(const char *name, int is_dir) {
  static const char *const image[] = {".png", ".jpg",  ".jpeg", ".gif",
                                      ".webp", ".bmp", ".svg",  ".avif",
                                      ".ico", ".nef"};
  static const char *const video[] = {".mp4", ".webm", ".mkv", ".mov",
                                      ".avi", ".m4v",  ".ogv", ".ts",
                                      ".mts", ".m2ts"};
  static const char *const audio[] = {".mp3", ".ogg",  ".wav",  ".flac",
                                      ".m4a", ".aac",  ".opus", ".wma",
                                      ".aiff", ".mid", ".midi"};
  static const char *const text[] = {
      ".txt",  ".md",   ".markdown", ".json", ".js",     ".mjs",   ".cjs",
      ".ts",   ".tsx",  ".jsx",      ".css",  ".scss",   ".less",  ".html",
      ".htm",  ".xml",  ".yml",      ".yaml", ".toml",   ".ini",   ".conf",
      ".cfg",  ".env",  ".sh",       ".bash", ".zsh",    ".fish",  ".py",
      ".rb",   ".go",   ".rs",       ".java", ".kt",     ".c",     ".h",
      ".cpp",  ".hpp",  ".cc",       ".cs",   ".php",    ".pl",    ".lua",
      ".r",    ".sql",  ".log",      ".csv",  ".tsv",    ".properties",
      ".gitignore", ".gitattributes", ".editorconfig", ".dockerfile",
      ".vim",  ".el",   ".clj",      ".hs",   ".ml",     ".swift", ".scala",
      ".dart", ".ex",   ".exs",      ".erl",  ".hrl",    ".zig",   ".nim",
      ".v",    ".tex",  ".rst",      ".adoc", ".org",    ".nix",   ".makefile",
      ".cmake", ".gradle", ".bat",   ".ps1",  ".diff",   ".patch", ".lock"};
  if (is_dir) {
    return "dir";
  }
  if (name == NULL) {
    return "other";
  }
  const char *base = strrchr(name, '/');
  base = base == NULL ? name : base + 1;
  const char *dot = strrchr(base, '.');
  if (dot == NULL || dot == base) {
    return "other";
  }
  char ext[16];
  size_t el = strlen(dot);
  if (el >= sizeof(ext)) {
    return "other";
  }
  for (size_t i = 0; i <= el; i++) {
    ext[i] = (char)tolower((unsigned char)dot[i]);
  }
  if (ext_in(ext, image, sizeof(image) / sizeof(image[0]))) {
    return "image";
  }
  if (ext_in(ext, video, sizeof(video) / sizeof(video[0]))) {
    return "video";
  }
  if (ext_in(ext, audio, sizeof(audio) / sizeof(audio[0]))) {
    return "audio";
  }
  if (ext_in(ext, text, sizeof(text) / sizeof(text[0]))) {
    return "text";
  }
  return "other";
}

static int contains_ci(const char *haystack, const char *needle) {
  size_t nl = strlen(needle);
  if (nl == 0) {
    return 0;
  }
  for (const char *p = haystack; *p != '\0'; p++) {
    size_t i = 0;
    while (i < nl && p[i] != '\0' &&
           tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
      i++;
    }
    if (i == nl) {
      return 1;
    }
  }
  return 0;
}

static int search_dir(const char *dir, size_t prefix, const char *needle,
                      size_t limit, int depth, int max_depth, td_tmf_hit *out,
                      size_t cap, size_t *count, int *truncated,
                      int *stop) {
  td_tmf_entry *entries = malloc(4096 * sizeof(*entries));
  if (entries == NULL) {
    return TD_ERR_NOMEM;
  }
  size_t n = 0;
  int rc = td_tmf_list_dir(dir, entries, 4096, &n);
  if (rc != TD_OK) {
    free(entries);
    return rc == TD_ERR_NOTFOUND || rc == TD_ERR_IO ? TD_OK : rc;
  }
  for (size_t i = 0; i < n; i++) {
    char full[PATH_MAX];
    if (join_path(dir, entries[i].name, full, sizeof(full)) != TD_OK) {
      continue;
    }
    const char *rel = full + prefix;
    while (*rel == '/') {
      rel++;
    }
    if ((contains_ci(entries[i].name, needle) || contains_ci(rel, needle)) &&
        *count < cap) {
      td_tmf_hit *hit = &out[*count];
      size_t fl = strlen(full);
      if (fl >= sizeof(hit->path)) {
        fl = sizeof(hit->path) - 1;
      }
      memcpy(hit->path, full, fl);
      hit->path[fl] = '\0';
      hit->is_dir = entries[i].is_dir;
      hit->size = entries[i].size;
      (*count)++;
      if (limit > 0 && *count >= limit) {
        *truncated = 1;
        *stop = 1;
        break;
      }
    }
  }
  /* Recurse only after matching this directory's own entries, so files in a
   * folder are reported before files found in its subfolders (matches the
   * reference search's queueing order). */
  if (!*stop) {
    for (size_t i = 0; i < n; i++) {
      if (!entries[i].is_dir || entries[i].is_symlink ||
          depth >= max_depth) {
        continue;
      }
      char full[PATH_MAX];
      if (join_path(dir, entries[i].name, full, sizeof(full)) != TD_OK) {
        continue;
      }
      rc = search_dir(full, prefix, needle, limit, depth + 1, max_depth, out,
                      cap, count, truncated, stop);
      if (rc != TD_OK || *stop) {
        break;
      }
    }
  }
  free(entries);
  return rc;
}

int td_tmf_search(const char *root, const char *query, size_t limit,
                  int max_depth, td_tmf_hit *out, size_t cap, size_t *count,
                  int *truncated) {
  if (root == NULL || query == NULL || out == NULL || count == NULL ||
      truncated == NULL) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(root, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!S_ISDIR(st.st_mode)) {
    return TD_ERR_INVALID;
  }
  const char *start = query;
  while (*start != '\0' && isspace((unsigned char)*start)) {
    start++;
  }
  const char *end = start + strlen(start);
  while (end > start && isspace((unsigned char)end[-1])) {
    end--;
  }
  size_t qlen = (size_t)(end - start);
  *count = 0;
  *truncated = 0;
  if (qlen == 0) {
    return TD_OK;
  }
  char needle[1024];
  if (qlen >= sizeof(needle)) {
    qlen = sizeof(needle) - 1;
  }
  memcpy(needle, start, qlen);
  needle[qlen] = '\0';
  if (max_depth < 0) {
    max_depth = 64;
  }
  int stop = 0;
  size_t prefix = strlen(root);
  int rc = search_dir(root, prefix, needle, limit, 0, max_depth, out, cap,
                      count, truncated, &stop);
  if (rc != TD_OK) {
    return rc;
  }
  if (limit > 0 && *count >= limit) {
    *truncated = 1;
  }
  return TD_OK;
}
