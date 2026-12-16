/* td-tmf-archive.c — archive create/extract using the system zip/tar tools.
 *
 * Mirrors App/TMF src/files/manage.js createArchive/extractArchive:
 *   - only entries owned by the current user, directly inside the destination;
 *   - output is atomic (staging file + link(2), so an existing file wins);
 *   - member names are validated and extraction stages into a private folder,
 *     rejecting symlinks/special files before the output folder appears.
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
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TMF_ARCHIVE_MAX_SOURCES 1000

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

static const char *base_name(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash == NULL ? path : slash + 1;
}

/* Run argv with cwd and capture stdout (stderr is discarded). Returns TD_OK
 * only on exit status 0. Output is NUL-terminated and truncated at cap. */
static int run_capture(const char *cwd, char *const argv[], char *out,
                       size_t cap) {
  int fds[2];
  if (pipe(fds) != 0) {
    return TD_ERR_IO;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return TD_ERR_IO;
  }
  if (pid == 0) {
    close(fds[0]);
    if (cwd != NULL && chdir(cwd) != 0) {
      _exit(126);
    }
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    if (dup2(fds[1], STDOUT_FILENO) < 0) {
      _exit(127);
    }
    close(fds[1]);
    setenv("LC_ALL", "C", 1);
    alarm(60);
    execvp(argv[0], argv);
    _exit(127);
  }
  close(fds[1]);
  size_t used = 0;
  if (cap > 0) {
    out[0] = '\0';
  }
  for (;;) {
    char chunk[8192];
    ssize_t r = read(fds[0], chunk, sizeof(chunk));
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (r == 0) {
      break;
    }
    if (used + (size_t)r < cap) {
      memcpy(out + used, chunk, (size_t)r);
      used += (size_t)r;
      out[used] = '\0';
    }
  }
  close(fds[0]);
  int st = 0;
  while (waitpid(pid, &st, 0) < 0) {
    if (errno != EINTR) {
      return TD_ERR_IO;
    }
  }
  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int remove_tree(const char *path) {
  struct stat st;
  if (lstat(path, &st) != 0) {
    return TD_OK;
  }
  if (S_ISDIR(st.st_mode)) {
    DIR *dir = opendir(path);
    if (dir != NULL) {
      struct dirent *de;
      while ((de = readdir(dir)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
          continue;
        }
        char child[PATH_MAX];
        if (join_path(path, de->d_name, child, sizeof(child)) == TD_OK) {
          remove_tree(child);
        }
      }
      closedir(dir);
    }
    rmdir(path);
  } else {
    unlink(path);
  }
  return TD_OK;
}

static int name_ok_for_archive(const char *name) {
  if (name == NULL) {
    return 0;
  }
  size_t n = strlen(name);
  if (n == 0 || n > 200 || strcmp(name, ".") == 0 ||
      strcmp(name, "..") == 0) {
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

/* Reject symlinks/special files anywhere under a source before archiving. */
static int scan_source(const char *path, int depth) {
  if (depth > 64) {
    return TD_ERR_INVALID;
  }
  struct stat st;
  if (lstat(path, &st) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(path, &st)) {
    return TD_ERR_INVALID;
  }
  if (S_ISLNK(st.st_mode)) {
    return TD_ERR_INVALID;
  }
  if (S_ISDIR(st.st_mode)) {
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
      const unsigned char *c = (const unsigned char *)de->d_name;
      for (; *c != '\0'; c++) {
        if (*c < 0x20 || *c == 0x7f) {
          rc = TD_ERR_INVALID;
          break;
        }
      }
      if (rc != TD_OK) {
        break;
      }
      char child[PATH_MAX];
      if (join_path(path, de->d_name, child, sizeof(child)) != TD_OK) {
        rc = TD_ERR_NOMEM;
        break;
      }
      rc = scan_source(child, depth + 1);
      if (rc != TD_OK) {
        break;
      }
    }
    closedir(dir);
    return rc;
  }
  return S_ISREG(st.st_mode) ? TD_OK : TD_ERR_INVALID;
}

static int make_staging(const char *dest_dir, const char *prefix, char *out,
                        size_t cap) {
  char tmpl[PATH_MAX];
  if (join_path(dest_dir, prefix, tmpl, sizeof(tmpl)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  size_t tl = strlen(tmpl);
  if (tl + 7 > sizeof(tmpl)) {
    return TD_ERR_NOMEM;
  }
  memcpy(tmpl + tl, "XXXXXX", 7);
  if (mkdtemp(tmpl) == NULL) {
    return TD_ERR_IO;
  }
  size_t n = strlen(tmpl);
  if (n + 1 > cap) {
    remove_tree(tmpl);
    return TD_ERR_NOMEM;
  }
  memcpy(out, tmpl, n + 1);
  return TD_OK;
}

int td_tmf_archive_create(char *const sources[], size_t n_sources,
                          const char *dest_dir, const char *name,
                          const char *format, char *out, size_t cap) {
  if (sources == NULL || n_sources < 1 ||
      n_sources > TMF_ARCHIVE_MAX_SOURCES || dest_dir == NULL ||
      format == NULL || !name_ok_for_archive(name)) {
    return TD_ERR_INVALID;
  }
  struct stat dst;
  if (stat(dest_dir, &dst) != 0 || !S_ISDIR(dst.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(dest_dir, &dst)) {
    return TD_ERR_INVALID;
  }
  const char *ext = NULL;
  char *argv[8 + TMF_ARCHIVE_MAX_SOURCES];
  if (strcmp(format, "zip") == 0) {
    ext = ".zip";
  } else if (strcmp(format, "tar.gz") == 0) {
    ext = ".tar.gz";
  } else {
    return TD_ERR_INVALID;
  }
  size_t name_len = strlen(name);
  char output_name[256];
  if (name_len + strlen(ext) + 1 > sizeof(output_name)) {
    return TD_ERR_INVALID;
  }
  memcpy(output_name, name, name_len);
  memcpy(output_name + name_len, ext, strlen(ext) + 1);
  char output_path[PATH_MAX];
  if (join_path(dest_dir, output_name, output_path, sizeof(output_path)) !=
      TD_OK) {
    return TD_ERR_NOMEM;
  }
  struct stat existing;
  if (lstat(output_path, &existing) == 0) {
    return TD_ERR_INVALID;
  }

  for (size_t i = 0; i < n_sources; i++) {
    if (sources[i] == NULL) {
      return TD_ERR_INVALID;
    }
    char parent[PATH_MAX];
    size_t sl = strlen(sources[i]);
    if (sl >= sizeof(parent)) {
      return TD_ERR_NOMEM;
    }
    memcpy(parent, sources[i], sl + 1);
    char *slash = strrchr(parent, '/');
    if (slash == NULL) {
      return TD_ERR_INVALID;
    }
    if (slash == parent) {
      parent[1] = '\0';
    } else {
      *slash = '\0';
    }
    if (strcmp(parent, dest_dir) != 0) {
      return TD_ERR_INVALID;
    }
    /* Duplicate basenames would make zip/tar fight over the same entry. */
    for (size_t j = 0; j < i; j++) {
      if (strcmp(base_name(sources[i]), base_name(sources[j])) == 0) {
        return TD_ERR_INVALID;
      }
    }
    int rc = scan_source(sources[i], 0);
    if (rc != TD_OK) {
      return rc;
    }
  }

  char staging[PATH_MAX];
  if (make_staging(dest_dir, ".tmf-archive-", staging, sizeof(staging)) !=
      TD_OK) {
    return TD_ERR_IO;
  }
  char temp_path[PATH_MAX];
  char temp_name[32];
  memcpy(temp_name, "output", 7);
  memcpy(temp_name + 6, ext, strlen(ext) + 1);
  int rc = join_path(staging, temp_name, temp_path, sizeof(temp_path));
  if (rc != TD_OK) {
    remove_tree(staging);
    return rc;
  }
  size_t a = 0;
  if (strcmp(format, "zip") == 0) {
    argv[a++] = "zip";
    argv[a++] = "-r";
  } else {
    argv[a++] = "tar";
    argv[a++] = "-z";
    argv[a++] = "-cf";
  }
  argv[a++] = temp_path;
  argv[a++] = "--";
  for (size_t i = 0; i < n_sources; i++) {
    argv[a++] = (char *)base_name(sources[i]);
  }
  argv[a] = NULL;
  rc = run_capture(dest_dir, argv, NULL, 0);
  if (rc == TD_OK) {
    struct stat tmp;
    if (lstat(temp_path, &tmp) != 0 || !S_ISREG(tmp.st_mode) ||
        tmp.st_size == 0) {
      rc = TD_ERR_IO;
    } else if (link(temp_path, output_path) != 0) {
      rc = errno == EEXIST ? TD_ERR_INVALID : TD_ERR_IO;
    }
  }
  remove_tree(staging);
  if (rc != TD_OK) {
    return rc;
  }
  size_t n = strlen(output_path);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, output_path, n + 1);
  return TD_OK;
}

/* Walk the freshly extracted tree; never accept links or special files. */
static int validate_staged_tree(const char *dir, int depth) {
  if (depth > 64) {
    return TD_ERR_INVALID;
  }
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_ERR_IO;
  }
  int rc = TD_OK;
  struct dirent *de;
  while ((de = readdir(d)) != NULL) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    char child[PATH_MAX];
    if (join_path(dir, de->d_name, child, sizeof(child)) != TD_OK) {
      rc = TD_ERR_NOMEM;
      break;
    }
    struct stat st;
    if (lstat(child, &st) != 0) {
      rc = TD_ERR_IO;
      break;
    }
    if (S_ISLNK(st.st_mode) || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) {
      rc = TD_ERR_INVALID;
      break;
    }
    if (S_ISDIR(st.st_mode)) {
      rc = validate_staged_tree(child, depth + 1);
      if (rc != TD_OK) {
        break;
      }
    }
  }
  closedir(d);
  return rc;
}

/* Reject zip members carrying a link/special Unix mode before extraction,
 * so unzip cannot write through a crafted symlink. */
static int zip_members_safe(const char *archive) {
  static char listing[8 * 1024 * 1024];
  char *argv[] = {"unzip", "-Z", "-v", (char *)archive, NULL};
  if (run_capture(NULL, argv, listing, sizeof(listing)) != TD_OK) {
    return TD_ERR_IO;
  }
  const char *needle = "Unix file attributes (";
  const char *p = listing;
  while ((p = strstr(p, needle)) != NULL) {
    p += strlen(needle);
    unsigned mode = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '7' && digits < 8) {
      mode = (mode << 3) | (unsigned)(*p - '0');
      p++;
      digits++;
    }
    if (digits == 0) {
      return TD_ERR_INVALID;
    }
    unsigned type = mode & 0170000u;
    if (type != 0 && type != 0100000u && type != 0040000u) {
      return TD_ERR_INVALID;
    }
  }
  return TD_OK;
}

/* Reject tar members whose verbose type flag is not a regular file or dir. */
static int tar_members_safe(const char *archive, const char *compression) {
  static char listing[1024 * 1024];
  char *argv[6];
  size_t a = 0;
  argv[a++] = "tar";
  if (compression[0] != '\0') {
    argv[a++] = (char *)compression;
  }
  argv[a++] = "-tvf";
  argv[a++] = (char *)archive;
  argv[a] = NULL;
  if (run_capture(NULL, argv, listing, sizeof(listing)) != TD_OK) {
    return TD_ERR_IO;
  }
  const char *p = listing;
  while (*p != '\0') {
    char type = *p;
    if (type != '-' && type != 'd') {
      return TD_ERR_INVALID;
    }
    const char *nl = strchr(p, '\n');
    if (nl == NULL) {
      break;
    }
    p = nl + 1;
  }
  return TD_OK;
}

int td_tmf_archive_extract(const char *archive, const char *dest_dir,
                           char *out, size_t cap) {
  if (archive == NULL || dest_dir == NULL) {
    return TD_ERR_INVALID;
  }
  struct stat ast;
  if (lstat(archive, &ast) != 0) {
    return TD_ERR_NOTFOUND;
  }
  if (!S_ISREG(ast.st_mode) || S_ISLNK(ast.st_mode)) {
    return TD_ERR_INVALID;
  }
  if (!owned_by_me(archive, &ast)) {
    return TD_ERR_INVALID;
  }
  struct stat dst;
  if (stat(dest_dir, &dst) != 0 || !S_ISDIR(dst.st_mode)) {
    return TD_ERR_NOTFOUND;
  }
  if (!owned_by_me(dest_dir, &dst)) {
    return TD_ERR_INVALID;
  }
  const char *kind = td_tmf_archive_kind(archive);
  if (kind == NULL) {
    return TD_ERR_INVALID;
  }
  char folder[256];
  if (td_tmf_archive_folder(archive, folder, sizeof(folder)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  char output_dir[PATH_MAX];
  if (join_path(dest_dir, folder, output_dir, sizeof(output_dir)) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  struct stat existing;
  if (lstat(output_dir, &existing) == 0) {
    return TD_ERR_INVALID;
  }

  char staging[PATH_MAX];
  if (make_staging(dest_dir, ".tmf-extract-", staging, sizeof(staging)) !=
      TD_OK) {
    return TD_ERR_IO;
  }

  int rc;
  if (strcmp(kind, "zip") == 0) {
    rc = zip_members_safe(archive);
    if (rc == TD_OK) {
      char listing[1024 * 1024];
      char *argv[] = {"unzip", "-Z1", (char *)archive, NULL};
      rc = run_capture(NULL, argv, listing, sizeof(listing));
      if (rc == TD_OK) {
        rc = td_tmf_archive_members_valid(listing);
      }
    }
    if (rc == TD_OK) {
      char *argv[] = {"unzip", "-n", (char *)archive, "-d", staging, NULL};
      rc = run_capture(NULL, argv, NULL, 0);
    }
  } else {
    const char *compression = td_tmf_tar_compression(archive);
    rc = tar_members_safe(archive, compression);
    if (rc == TD_OK) {
      char listing[1024 * 1024];
      char *argv[6];
      size_t a = 0;
      argv[a++] = "tar";
      if (compression[0] != '\0') {
        argv[a++] = (char *)compression;
      }
      argv[a++] = "-tf";
      argv[a++] = (char *)archive;
      argv[a] = NULL;
      rc = run_capture(NULL, argv, listing, sizeof(listing));
      if (rc == TD_OK) {
        rc = td_tmf_archive_members_valid(listing);
      }
    }
    if (rc == TD_OK) {
      char *argv[8];
      size_t a = 0;
      argv[a++] = "tar";
      if (compression[0] != '\0') {
        argv[a++] = (char *)compression;
      }
      argv[a++] = "-xf";
      argv[a++] = (char *)archive;
      argv[a++] = "-C";
      argv[a++] = staging;
      argv[a++] = "--no-same-owner";
      argv[a++] = "--no-same-permissions";
      argv[a] = NULL;
      rc = run_capture(NULL, argv, NULL, 0);
    }
  }
  if (rc == TD_OK) {
    rc = validate_staged_tree(staging, 0);
  }
  int any = 0;
  if (rc == TD_OK) {
    DIR *d = opendir(staging);
    if (d == NULL) {
      rc = TD_ERR_IO;
    } else {
      struct dirent *de;
      while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0) {
          any = 1;
          break;
        }
      }
      closedir(d);
    }
    if (rc == TD_OK && !any) {
      rc = TD_ERR_INVALID;
    }
  }
  int created = 0;
  if (rc == TD_OK) {
    if (mkdir(output_dir, 0777) != 0) {
      rc = TD_ERR_IO;
    } else {
      created = 1;
      DIR *d = opendir(staging);
      if (d == NULL) {
        rc = TD_ERR_IO;
      } else {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
          if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
          }
          char from[PATH_MAX];
          char to[PATH_MAX];
          if (join_path(staging, de->d_name, from, sizeof(from)) != TD_OK ||
              join_path(output_dir, de->d_name, to, sizeof(to)) != TD_OK ||
              rename(from, to) != 0) {
            rc = TD_ERR_IO;
            break;
          }
        }
        closedir(d);
      }
    }
  }
  remove_tree(staging);
  if (rc != TD_OK) {
    if (created) {
      remove_tree(output_dir);
    }
    return rc;
  }
  size_t n = strlen(output_dir);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, output_dir, n + 1);
  return TD_OK;
}
