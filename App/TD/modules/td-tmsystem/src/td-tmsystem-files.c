/* td-tmsystem-files.c — files-root path jail, directory listing, file read.
 *
 * Mirrors Server App/TMSystem/server/files.js: no control characters or
 * backslashes, no `.`/`..` segments, 1024-byte relative paths, 255-byte
 * segments, `.tmsystem-tmp` reserved, and symlink escape protection by
 * realpathing the deepest existing ancestor before every operation.
 */
#include "td-tmsystem.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define TMSYS_ABS_MAX 4096

static void set_err(char *err, size_t cap, const char *fmt, ...) {
  if (err == NULL || cap == 0) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, cap, fmt, ap);
  va_end(ap);
}

static int path_inside(const char *real_root, const char *candidate) {
  size_t rlen = strlen(real_root);
  if (strcmp(real_root, "/") == 0) {
    return candidate[0] == '/';
  }
  if (strncmp(candidate, real_root, rlen) != 0) {
    return 0;
  }
  return candidate[rlen] == '\0' || candidate[rlen] == '/';
}

int td_tmsys_path_clean(const char *root, const char *user_path, char *out_rel,
                        size_t cap) {
  if (root == NULL || user_path == NULL || out_rel == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t root_len = strlen(root);
  size_t len = strlen(user_path);
  if (len > TD_TMSYS_PATH_MAX) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)user_path[i];
    if (c < 0x20 || c == 0x7f || c == '\\') {
      return TD_ERR_INVALID;
    }
  }
  const char *rel = user_path;
  if (user_path[0] == '/') {
    if (strcmp(root, "/") == 0) {
      rel = user_path + 1;
    } else if (strncmp(user_path, root, root_len) == 0 &&
               (user_path[root_len] == '\0' || user_path[root_len] == '/')) {
      rel = user_path + root_len;
    } else {
      return TD_ERR_INVALID;
    }
  }
  size_t used = 0;
  if (cap > 0) {
    out_rel[0] = '\0';
  }
  const char *p = rel;
  while (*p != '\0') {
    while (*p == '/') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *seg = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t n = (size_t)(p - seg);
    if (n == 0) {
      continue;
    }
    if (n > 255) {
      return TD_ERR_INVALID;
    }
    if ((n == 1 && seg[0] == '.') ||
        (n == 2 && seg[0] == '.' && seg[1] == '.')) {
      return TD_ERR_INVALID;
    }
    if (n == 13 && memcmp(seg, ".tmsystem-tmp", 13) == 0) {
      return TD_ERR_INVALID;
    }
    if (used != 0) {
      if (used + 1 >= cap) {
        return TD_ERR_INVALID;
      }
      out_rel[used++] = '/';
    }
    if (used + n >= cap) {
      return TD_ERR_INVALID;
    }
    memcpy(out_rel + used, seg, n);
    used += n;
  }
  out_rel[used] = '\0';
  return TD_OK;
}

int td_tmsys_path_resolve(const char *root, const char *user_path,
                          int forbid_symlink_parent, int do_not_follow_target,
                          char *out_abs, size_t abscap, char *out_rel,
                          size_t relcap) {
  if (root == NULL || out_abs == NULL || out_rel == NULL) {
    return TD_ERR_INVALID;
  }
  char real_root[TMSYS_ABS_MAX];
  if (realpath(root, real_root) == NULL) {
    return TD_ERR_INVALID;
  }
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_clean(real_root, user_path != NULL ? user_path : "", rel,
                          sizeof(rel)) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  int n;
  if (rel[0] == '\0') {
    n = snprintf(abs, sizeof(abs), "%s", real_root);
  } else if (strcmp(real_root, "/") == 0) {
    n = snprintf(abs, sizeof(abs), "/%s", rel);
  } else {
    n = snprintf(abs, sizeof(abs), "%s/%s", real_root, rel);
  }
  if (n < 0 || (size_t)n >= sizeof(abs)) {
    return TD_ERR_INVALID;
  }
  if (strlen(abs) >= abscap || strlen(rel) >= relcap) {
    return TD_ERR_INVALID;
  }

  /* Walk up to the deepest existing ancestor, then realpath it. For
   * rename/delete we inspect the parent only, so a symlink may be renamed or
   * unlinked without ever resolving (and thus following) its target. */
  char cur[TMSYS_ABS_MAX];
  snprintf(cur, sizeof(cur), "%s", abs);
  if (do_not_follow_target && rel[0] != '\0') {
    char *slash = strrchr(cur, '/');
    if (slash == NULL) {
      return TD_ERR_INVALID;
    }
    if (slash == cur) {
      cur[1] = '\0';
    } else {
      *slash = '\0';
    }
  }
  for (;;) {
    struct stat st;
    if (lstat(cur, &st) == 0) {
      if (forbid_symlink_parent && S_ISLNK(st.st_mode) &&
          strcmp(cur, abs) != 0) {
        return TD_ERR_INVALID;
      }
      break;
    }
    if (errno != ENOENT) {
      return TD_ERR_IO;
    }
    if (strcmp(cur, real_root) == 0) {
      break;
    }
    char *slash = strrchr(cur, '/');
    if (slash == NULL) {
      return TD_ERR_INVALID;
    }
    if (slash == cur) {
      cur[1] = '\0';
    } else {
      *slash = '\0';
    }
  }
  char real_deepest[TMSYS_ABS_MAX];
  if (realpath(cur, real_deepest) == NULL) {
    return TD_ERR_INVALID;
  }
  if (!path_inside(real_root, real_deepest)) {
    return TD_ERR_INVALID;
  }
  snprintf(out_abs, abscap, "%s", abs);
  snprintf(out_rel, relcap, "%s", rel);
  return TD_OK;
}

void td_tmsys_listing_free(td_tmsys_listing *listing) {
  if (listing == NULL) {
    return;
  }
  free(listing->entries);
  listing->entries = NULL;
  listing->count = 0;
  listing->cap = 0;
  listing->truncated = 0;
}

static int listing_push(td_tmsys_listing *l, const td_tmsys_entry *e) {
  if (l->count == l->cap) {
    size_t next = l->cap == 0 ? 64 : l->cap * 2;
    td_tmsys_entry *grown = realloc(l->entries, next * sizeof(*grown));
    if (grown == NULL) {
      return TD_ERR_NOMEM;
    }
    l->entries = grown;
    l->cap = next;
  }
  l->entries[l->count++] = *e;
  return TD_OK;
}

static int entry_cmp(const void *pa, const void *pb) {
  const td_tmsys_entry *a = pa;
  const td_tmsys_entry *b = pb;
  int da = strcmp(a->type, "dir") == 0;
  int db = strcmp(b->type, "dir") == 0;
  if (da != db) {
    return da ? -1 : 1;
  }
  return strcasecmp(a->name, b->name);
}

static void type_of(mode_t mode, char *type, size_t cap) {
  if (S_ISDIR(mode)) {
    snprintf(type, cap, "dir");
  } else if (S_ISREG(mode)) {
    snprintf(type, cap, "file");
  } else if (S_ISLNK(mode)) {
    snprintf(type, cap, "symlink");
  } else {
    snprintf(type, cap, "other");
  }
}

int td_tmsys_list_dir(const char *root, const char *user_path,
                      td_tmsys_listing *out, char *err, size_t errcap) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 0, 0, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(abs, &st) != 0) {
    set_err(err, errcap, errno == EACCES ? "permission denied" : "not found");
    return errno == EACCES ? TD_ERR_IO : TD_ERR_INVALID;
  }
  if (!S_ISDIR(st.st_mode)) {
    set_err(err, errcap, "not a directory");
    return TD_ERR_INVALID;
  }
  DIR *dir = opendir(abs);
  if (dir == NULL) {
    set_err(err, errcap, "cannot read directory");
    return TD_ERR_IO;
  }
  struct dirent *de;
  int rc = TD_OK;
  while ((de = readdir(dir)) != NULL) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0 ||
        strcmp(de->d_name, ".tmsystem-tmp") == 0) {
      continue;
    }
    if (strlen(de->d_name) >= TD_TMSYS_FS_NAME_MAX) {
      continue;
    }
    if (out->count >= TD_TMSYS_LIST_LIMIT) {
      out->truncated = 1;
      continue;
    }
    char child[TMSYS_ABS_MAX];
    int n = snprintf(child, sizeof(child), "%s/%s", abs, de->d_name);
    if (n < 0 || (size_t)n >= sizeof(child)) {
      continue;
    }
    td_tmsys_entry entry;
    memset(&entry, 0, sizeof(entry));
    snprintf(entry.name, sizeof(entry.name), "%s", de->d_name);
    struct stat lst;
    if (lstat(child, &lst) != 0) {
      continue;
    }
    entry.mtime = (long long)lst.st_mtime;
    entry.has_size = 0;
    type_of(lst.st_mode, entry.type, sizeof(entry.type));
    if (S_ISLNK(lst.st_mode)) {
      entry.is_symlink = 1;
      struct stat tst;
      if (stat(child, &tst) == 0) {
        if (S_ISDIR(tst.st_mode)) {
          snprintf(entry.type, sizeof(entry.type), "dir");
        } else if (S_ISREG(tst.st_mode)) {
          snprintf(entry.type, sizeof(entry.type), "file");
          entry.has_size = 1;
          entry.size = (unsigned long long)tst.st_size;
        }
      }
    } else if (S_ISREG(lst.st_mode)) {
      entry.has_size = 1;
      entry.size = (unsigned long long)lst.st_size;
    }
    if (listing_push(out, &entry) != TD_OK) {
      rc = TD_ERR_NOMEM;
      break;
    }
  }
  closedir(dir);
  if (rc != TD_OK) {
    td_tmsys_listing_free(out);
    set_err(err, errcap, "out of memory");
    return rc;
  }
  if (out->count > 1) {
    qsort(out->entries, out->count, sizeof(out->entries[0]), entry_cmp);
  }
  return TD_OK;
}

int td_tmsys_read_file(const char *root, const char *user_path,
                       size_t max_bytes, char **data, size_t *len, char *err,
                       size_t errcap) {
  if (data == NULL || len == NULL) {
    return TD_ERR_INVALID;
  }
  *data = NULL;
  *len = 0;
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 0, 0, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(abs, &st) != 0) {
    set_err(err, errcap, errno == EACCES ? "permission denied" : "not found");
    return errno == EACCES ? TD_ERR_IO : TD_ERR_INVALID;
  }
  if (S_ISDIR(st.st_mode)) {
    set_err(err, errcap, "path is a directory");
    return TD_ERR_INVALID;
  }
  if (!S_ISREG(st.st_mode)) {
    set_err(err, errcap, "not a regular file");
    return TD_ERR_INVALID;
  }
  if (st.st_size < 0) {
    return TD_ERR_INVALID;
  }
  unsigned long long size = (unsigned long long)st.st_size;
  if (size > max_bytes) {
    set_err(err, errcap, "file is larger than the read limit");
    return TD_ERR_INVALID;
  }
  int fd = open(abs, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    set_err(err, errcap, "cannot open file");
    return TD_ERR_IO;
  }
  char *buf = malloc((size_t)size + 1);
  if (buf == NULL) {
    close(fd);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t used = 0;
  while (used < (size_t)size) {
    ssize_t r = read(fd, buf + used, (size_t)size - used);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      close(fd);
      free(buf);
      set_err(err, errcap, "read failed");
      return TD_ERR_IO;
    }
    if (r == 0) {
      break;
    }
    used += (size_t)r;
  }
  close(fd);
  buf[used] = '\0';
  *data = buf;
  *len = used;
  return TD_OK;
}

/* --- entry operations ---------------------------------------------- */

int td_tmsys_entry_name_valid(const char *name) {
  if (name == NULL || name[0] == '\0' || strlen(name) > 255) {
    return 0;
  }
  if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 ||
      strcmp(name, ".tmsystem-tmp") == 0) {
    return 0;
  }
  for (const unsigned char *p = (const unsigned char *)name; *p != '\0'; p++) {
    if (*p < 0x20 || *p == 0x7f || *p == '/' || *p == '\\') {
      return 0;
    }
  }
  return 1;
}

static int mkdir_parents_below(const char *abs) {
  char dir[TMSYS_ABS_MAX];
  snprintf(dir, sizeof(dir), "%s", abs);
  char *slash = strrchr(dir, '/');
  if (slash == NULL || slash == dir) {
    return TD_OK;
  }
  *slash = '\0';
  for (size_t i = 1; i <= strlen(dir); i++) {
    if (dir[i] != '/' && dir[i] != '\0') {
      continue;
    }
    char c = dir[i];
    dir[i] = '\0';
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
      return TD_ERR_IO;
    }
    dir[i] = c;
  }
  return TD_OK;
}

static int atomic_write(const char *abs, const void *data, size_t len,
                        int must_not_exist, char *err, size_t errcap) {
  char tmp[TMSYS_ABS_MAX];
  int n = snprintf(tmp, sizeof(tmp), "%s.td-%ld.tmp", abs, (long)getpid());
  if (n < 0 || (size_t)n >= sizeof(tmp)) {
    set_err(err, errcap, "path is too long");
    return TD_ERR_INVALID;
  }
  int flags = O_WRONLY | O_CREAT | O_CLOEXEC | O_TRUNC;
  if (must_not_exist) {
    flags = O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC;
  }
  int fd = open(tmp, flags, 0600);
  if (fd < 0) {
    set_err(err, errcap, "cannot create file");
    return TD_ERR_IO;
  }
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, (const char *)data + done, len - done);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      close(fd);
      unlink(tmp);
      set_err(err, errcap, "write failed");
      return TD_ERR_IO;
    }
    done += (size_t)w;
  }
  if (fsync(fd) != 0) {
    close(fd);
    unlink(tmp);
    set_err(err, errcap, "sync failed");
    return TD_ERR_IO;
  }
  close(fd);
  if (rename(tmp, abs) != 0) {
    unlink(tmp);
    set_err(err, errcap, "cannot place file");
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_create_file(const char *root, const char *user_path,
                         const void *data, size_t len, char *err,
                         size_t errcap) {
  if (user_path == NULL || user_path[0] == '\0') {
    set_err(err, errcap, "path is empty");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 0, 1, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(abs, &st) == 0) {
    set_err(err, errcap, "already exists");
    return TD_ERR_INVALID;
  }
  if (errno != ENOENT) {
    set_err(err, errcap, "cannot inspect target");
    return TD_ERR_IO;
  }
  if (mkdir_parents_below(abs) != TD_OK) {
    set_err(err, errcap, "cannot create parent directory");
    return TD_ERR_IO;
  }
  return atomic_write(abs, data, len, 1, err, errcap);
}

int td_tmsys_save_file(const char *root, const char *user_path,
                       const void *data, size_t len, char *err,
                       size_t errcap) {
  if (user_path == NULL || user_path[0] == '\0') {
    set_err(err, errcap, "path is empty");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 1, 0, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(abs, &st) == 0 && S_ISDIR(st.st_mode)) {
    set_err(err, errcap, "path is a directory");
    return TD_ERR_INVALID;
  }
  return atomic_write(abs, data, len, 0, err, errcap);
}

int td_tmsys_mkdir(const char *root, const char *user_path, char *err,
                   size_t errcap) {
  if (user_path == NULL || user_path[0] == '\0') {
    set_err(err, errcap, "path is empty");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 0, 1, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(abs, &st) == 0) {
    set_err(err, errcap, "already exists");
    return TD_ERR_INVALID;
  }
  if (errno != ENOENT) {
    set_err(err, errcap, "cannot inspect target");
    return TD_ERR_IO;
  }
  if (mkdir_parents_below(abs) != TD_OK || mkdir(abs, 0755) != 0) {
    set_err(err, errcap, "cannot create directory");
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_write_upload(const char *root, const char *dir_rel,
                          const char *name, const void *data, size_t len,
                          int overwrite, char *err, size_t errcap) {
  if (!td_tmsys_entry_name_valid(name)) {
    set_err(err, errcap, "invalid file name");
    return TD_ERR_INVALID;
  }
  char abs_dir[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, dir_rel != NULL ? dir_rel : "", 1, 0,
                            abs_dir, sizeof(abs_dir), rel, sizeof(rel)) !=
      TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (stat(abs_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
    set_err(err, errcap, "not a directory");
    return TD_ERR_NOTFOUND;
  }
  char abs[TMSYS_ABS_MAX];
  int n = snprintf(abs, sizeof(abs), "%s/%s", abs_dir, name);
  if (n < 0 || (size_t)n >= sizeof(abs)) {
    set_err(err, errcap, "path is too long");
    return TD_ERR_INVALID;
  }
  if (!overwrite && lstat(abs, &st) == 0) {
    set_err(err, errcap, "already exists");
    return TD_ERR_INVALID;
  }
  return atomic_write(abs, data, len, 0, err, errcap);
}

static int remove_tree(const char *abs, int depth) {
  if (depth > 128) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(abs, &st) != 0) {
    return errno == ENOENT ? TD_OK : TD_ERR_IO;
  }
  if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) {
    return unlink(abs) == 0 ? TD_OK : TD_ERR_IO;
  }
  DIR *dir = opendir(abs);
  if (dir == NULL) {
    return TD_ERR_IO;
  }
  int rc = TD_OK;
  struct dirent *de;
  while ((de = readdir(dir)) != NULL) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    char child[TMSYS_ABS_MAX];
    int n = snprintf(child, sizeof(child), "%s/%s", abs, de->d_name);
    if (n < 0 || (size_t)n >= sizeof(child)) {
      rc = TD_ERR_INVALID;
      break;
    }
    int r = remove_tree(child, depth + 1);
    if (r != TD_OK) {
      rc = r;
      break;
    }
  }
  closedir(dir);
  if (rc != TD_OK) {
    return rc;
  }
  return rmdir(abs) == 0 ? TD_OK : TD_ERR_IO;
}

int td_tmsys_delete_entry(const char *root, const char *user_path, char *err,
                          size_t errcap) {
  if (user_path == NULL || user_path[0] == '\0') {
    set_err(err, errcap, "cannot delete the root directory");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 1, 1, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(abs, &st) != 0) {
    set_err(err, errcap, errno == ENOENT ? "not found" : "cannot inspect entry");
    return errno == ENOENT ? TD_ERR_NOTFOUND : TD_ERR_IO;
  }
  if (remove_tree(abs, 0) != TD_OK) {
    set_err(err, errcap, "delete failed");
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_rename_entry(const char *root, const char *user_path,
                          const char *new_name, char *out_rel, size_t relcap,
                          char *err, size_t errcap) {
  if (user_path == NULL || user_path[0] == '\0') {
    set_err(err, errcap, "cannot rename the root directory");
    return TD_ERR_INVALID;
  }
  if (!td_tmsys_entry_name_valid(new_name)) {
    set_err(err, errcap, "invalid entry name");
    return TD_ERR_INVALID;
  }
  char abs[TMSYS_ABS_MAX];
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_resolve(root, user_path, 1, 1, abs, sizeof(abs), rel,
                            sizeof(rel)) != TD_OK) {
    set_err(err, errcap, "path escapes the files root");
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(abs, &st) != 0) {
    set_err(err, errcap, "not found");
    return TD_ERR_NOTFOUND;
  }
  char *slash = strrchr(abs, '/');
  if (slash == NULL) {
    set_err(err, errcap, "cannot resolve parent");
    return TD_ERR_INVALID;
  }
  size_t parent_len = (size_t)(slash - abs);
  char target[TMSYS_ABS_MAX];
  int n = snprintf(target, sizeof(target), "%.*s/%s", (int)parent_len, abs,
                   new_name);
  if (n < 0 || (size_t)n >= sizeof(target)) {
    set_err(err, errcap, "path is too long");
    return TD_ERR_INVALID;
  }
  if (lstat(target, &st) == 0) {
    set_err(err, errcap, "already exists");
    return TD_ERR_INVALID;
  }
  if (errno != ENOENT) {
    set_err(err, errcap, "cannot inspect target");
    return TD_ERR_IO;
  }
  if (rename(abs, target) != 0) {
    set_err(err, errcap, "rename failed");
    return TD_ERR_IO;
  }
  char parent_rel[TD_TMSYS_PATH_MAX + 1];
  snprintf(parent_rel, sizeof(parent_rel), "%s", rel);
  char *rslash = strrchr(parent_rel, '/');
  if (rslash != NULL) {
    *rslash = '\0';
  } else {
    parent_rel[0] = '\0';
  }
  if (out_rel != NULL && relcap > 0) {
    n = parent_rel[0] == '\0'
            ? snprintf(out_rel, relcap, "%s", new_name)
            : snprintf(out_rel, relcap, "%s/%s", parent_rel, new_name);
    if (n < 0 || (size_t)n >= relcap) {
      set_err(err, errcap, "path is too long");
      return TD_ERR_INVALID;
    }
  }
  return TD_OK;
}
