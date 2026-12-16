/* td-tmf.h — TMF (file manager) native core models.
 *
 * Pure ports of the server helpers:
 *   - path containment / absolute-path resolution
 *   - copy-name planning ("name (copy 2).ext")
 *   - archive kind / folder name / tar compression / member safety
 *   - filesystem classes for mounts and device/uuid/fstype validation
 *
 * No filesystem I/O happens here.
 */
#ifndef TD_TMF_H
#define TD_TMF_H

#include <stddef.h>

#include "td-error.h"

/* src/core/filesystem.js resolveWithin(base, target): normalize and reject
 * results outside `base` (component boundary). base must be absolute. */
int td_tmf_resolve_within(const char *base, const char *target, char *out,
                          size_t cap);

/* manage.js requirePath: trim, reject empty, then resolve against `cwd`
 * (absolute values are normalized as-is). */
int td_tmf_abs_path(const char *cwd, const char *value, char *out,
                    size_t cap);

/* splitCopyName: "note.txt", 1 -> "note (copy).txt";
 * 3 -> "note (copy 3).txt". */
int td_tmf_copy_name(const char *name, unsigned number, char *out,
                     size_t cap);

/* "zip" for .zip, "tar" for .tar/.tar.gz/.tgz/.tar.bz2/.tbz2/.tar.xz/.txz/
 * .tar.zst/.tzst, NULL otherwise. */
const char *td_tmf_archive_kind(const char *path);

/* Basename without the recognised archive suffix (falls back to basename). */
int td_tmf_archive_folder(const char *path, char *out, size_t cap);

/* tar compression flag: "", "-z", "-j", "-J", "--zstd". */
const char *td_tmf_tar_compression(const char *path);

/* Validate a newline-separated `tar -t`/`unzip -Z1` listing: non-empty, no
 * control bytes, no absolute/drive/`..` members, no duplicates after
 * stripping trailing slashes. */
int td_tmf_archive_members_valid(const char *listing);

/* One directory listing entry (name truncated at 255 bytes by the fs). */
typedef struct td_tmf_entry {
  char name[256];
  int is_dir;
  int is_symlink;
  int broken;
  unsigned long long size;
} td_tmf_entry;

/* Read `path`, skipping "." / ".." and entries that cannot be stat'ed.
 * Entries are sorted directories first, then case-insensitive by name.
 * Returns TD_OK with *count set, or a negative TD error. */
int td_tmf_list_dir(const char *path, td_tmf_entry *out, size_t cap,
                    size_t *count);

/* Single-component name: non-empty, not "."/"..", no '/' or '\\', no
 * control bytes, at most 255 bytes. */
int td_tmf_name_valid(const char *name);

/* Create a folder / empty file inside `parent` (must exist and be owned by
 * the current user). Fails if the target already exists. */
int td_tmf_mkdir(const char *parent, const char *name, char *out, size_t cap);
int td_tmf_touch(const char *parent, const char *name, char *out, size_t cap);

/* Rename/move; `to` must not exist and its parent must be a directory. */
int td_tmf_rename(const char *from, const char *to, char *out, size_t cap);

/* Copy file/folder/symlink into `to_dir`, picking "name (copy N).ext" when
 * the destination name is taken. Symlinks are copied as links. */
int td_tmf_copy(const char *from, const char *to_dir, char *out, size_t cap);

/* Delete a file, symlink, or (recursive) folder. Refuses non-owned entries,
 * refuses "/" and never follows symlinks. */
int td_tmf_remove(const char *path, int recursive);

/* list.js fileKind: "dir" for directories, else by lowercase extension:
 * "image"/"video"/"audio"/"text", otherwise "other". */
const char *td_tmf_file_kind(const char *name, int is_dir);

/* Recursive name search below `root` (case-insensitive substring). Symlinks
 * are matched by name but never traversed; `.`/`..` are skipped. Returns
 * TD_OK with *count hits and *truncated set when `limit` was reached. */
typedef struct td_tmf_hit {
  char path[4096];
  int is_dir;
  unsigned long long size;
} td_tmf_hit;

int td_tmf_search(const char *root, const char *query, size_t limit,
                  int max_depth, td_tmf_hit *out, size_t cap, size_t *count,
                  int *truncated);

/* Create an archive of `sources` (all directly inside dest_dir) using the
 * system zip/tar tools. `format` is "zip" or "tar.gz". The output is written
 * atomically (staging file + link) as <name><ext> inside dest_dir. */
int td_tmf_archive_create(char *const sources[], size_t n_sources,
                          const char *dest_dir, const char *name,
                          const char *format, char *out, size_t cap);

/* Extract a .zip or tar archive into a new folder <dest_dir>/<archive-folder>.
 * Members are validated before extraction and the staged tree rejects
 * symlinks/special files; the folder is only created after a clean staging. */
int td_tmf_archive_extract(const char *archive, const char *dest_dir,
                           char *out, size_t cap);

/* Udisks-adjacent filesystem classes (lower-case fstype). */
int td_tmf_fs_auto_mount(const char *fstype);
int td_tmf_fs_mount_uid_gid(const char *fstype);
int td_tmf_fs_root_ownership(const char *fstype);

/* disks.js device path: ^/dev/[A-Za-z0-9_./+-]+$ without "..".
 * fstab-helper: UUID ^[A-Fa-f0-9-]{8,64}$; fstype ^[A-Za-z0-9_-]{1,32}$. */
int td_tmf_device_path_valid(const char *path);
int td_tmf_uuid_valid(const char *uuid);
int td_tmf_fstype_valid(const char *fstype);

/* Loopback JSON API for the native file manager UI.  Every request path is
 * resolved inside `root` with td_tmf_resolve_within(), so the socket can never
 * address a file outside the configured workspace.
 * Returns the listening fd, or -1; `*bound` receives the ephemeral port. */
int td_tmf_http_open(const char *root, unsigned port, unsigned *bound);
/* Serve until SIGINT/SIGTERM. */
int td_tmf_http_run(int listen_fd, const char *root);

#endif /* TD_TMF_H */