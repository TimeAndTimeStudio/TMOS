/* td-tmsystem.h — TMSystem (server console) native core models.
 *
 * Pure ports of the server validation/command construction:
 *   - firewall port specs (firewalld public zone)
 *   - startup entry validation (name/command limits)
 *   - tmux argv builders (`-L tmsystem` socket)
 */
#ifndef TD_TMSYSTEM_H
#define TD_TMSYSTEM_H

#include <stddef.h>

#include "td-error.h"

#define TD_TMSYS_MAX 512
#define TD_TMSYS_ARGV_MAX 24
#define TD_TMSYS_ARG_MAX 512

#define TD_TMSYS_DISK_MAX 32
#define TD_TMSYS_PART_MAX 16
#define TD_TMSYS_NAME_MAX 64
#define TD_TMSYS_MODEL_MAX 128
#define TD_TMSYS_MOUNT_MAX 256
#define TD_TMSYS_FSTYPE_MAX 32
#define TD_TMSYS_TRANSPORT_MAX 32

typedef struct {
  char name[TD_TMSYS_NAME_MAX];
  char uuid[TD_TMSYS_NAME_MAX];
  unsigned long long bytes;
  char mount[TD_TMSYS_MOUNT_MAX];
  char fstype[TD_TMSYS_FSTYPE_MAX];
  int is_swap;
} td_tmsys_partition;

typedef struct {
  char name[TD_TMSYS_NAME_MAX];
  char model[TD_TMSYS_MODEL_MAX];
  char transport[TD_TMSYS_TRANSPORT_MAX];
  unsigned long long bytes;
  int removable;
  int system; /* root/boot/usr/var/home or swap: hidden from the UI list */
  int partition_count;
  td_tmsys_partition partitions[TD_TMSYS_PART_MAX];
} td_tmsys_disk;

typedef struct {
  td_tmsys_disk disks[TD_TMSYS_DISK_MAX];
  int count;
  int hidden_system;
} td_tmsys_disks;

typedef struct {
  char argv[TD_TMSYS_ARGV_MAX][TD_TMSYS_ARG_MAX];
  size_t argc;
} td_tmsys_argv;

#define TD_TMSYS_PLAN_MAX 4

typedef struct {
  td_tmsys_argv cmds[TD_TMSYS_PLAN_MAX];
  size_t count;
} td_tmsys_plan;

typedef struct {
  const char *action;
  const char *device;      /* target disk or partition */
  const char *root;        /* whole disk, for delete-partition */
  const char *new_device;  /* optional new partition node, create-partition */
  const char *fs;          /* ext4 | fat32 | exfat | mount fs type */
  const char *label;
  const char *uuid;        /* partition filesystem UUID, auto-mount */
  const char *target;      /* mount target or existing mountpoint */
  unsigned uid;
  unsigned gid;
  int partno;
  int enabled;
} td_tmsys_disk_request;

/* `port[/range]` with protocol tcp|udp -> canonical "<port>/<proto>".
 * Ports/ranges must be 1..65535 with end >= start. */
int td_tmsys_port_spec(const char *port, const char *proto, char *out,
                       size_t cap);

/* Remove-rule form: `^\d+(-\d+)?/(tcp|udp)$` plus range checks. */
int td_tmsys_port_value_valid(const char *value);

/* Firewall service -> conventional port spec ("ssh" -> "22/tcp"), "" when
 * the service has no single spec. */
const char *td_tmsys_service_port(const char *service);

/* Startup entry limits: name 1..40 without control chars; command 1..2000
 * without CR/LF/NUL. */
int td_tmsys_entry_validate(const char *name, const char *command);

/* Parse `lsblk -P` output (one key="value" line per device, children linked by
 * PKNAME) into non-system disks with their partitions. System disks are those
 * whose subtree mounts /, /boot, /boot/efi, /var, /usr, /etc or [SWAP]; they
 * are counted in `hidden_system` and omitted. Virtual/optical devices
 * (loop/ram/zram/sr) are skipped. Returns TD_OK, TD_ERR_INVALID on a malformed
 * line, or TD_ERR_NOMEM when the device table overflows. */
int td_tmsys_disks_parse(const char *lsblk, td_tmsys_disks *out);

/* `^/dev/[A-Za-z0-9_./+-]+$` with no `..` and a sane length. */
int td_tmsys_device_path_valid(const char *path);

/* mount|unmount|auto-mount-partition|format|rename|create-partition|
 * delete-partition|reset-disk (the TMF-parity action set). */
int td_tmsys_disk_action_valid(const char *action);

/* True when `device` matches a listed disk or partition path (the guard the
 * disk helper applies before running a privileged command). */
int td_tmsys_disk_allowed(const td_tmsys_disks *disks, const char *device);

/* `# TMSYSTEM-AUTOMOUNT=<uuid>` marker lookup in /etc/fstab content. */
int td_tmsys_fstab_automount(const char *fstab, const char *uuid);

/* Build the privileged helper command plan for a validated disk action.
 * Mirrors the original disk-helper:
 *   mount/unmount, format (mkfs.ext4 -F | mkfs.vfat -F 32 | mkfs.exfat),
 *   rename (e2label/fatlabel/exfatlabel), delete-partition (parted rm),
 *   create-partition (parted mkpart + optional mkfs of new_device),
 *   reset-disk (wipefs -a + parted mklabel gpt), auto-mount-partition
 *   (systemctl daemon-reload; fstab edit stays in the caller).
 * udevadm settle --timeout=10 follows every partitioning/format step.
 * Labels are trimmed to [A-Za-z0-9._ -] and per-fs limits (16/11/15).
 * Returns TD_OK/INVALID/NOMEM. */
int td_tmsys_disk_plan(td_tmsys_plan *out, const td_tmsys_disk_request *req);

/* Execute a plan with fork/execv, no shell. `tool_root` NULL or "" runs the
 * absolute tool paths as built; otherwise the tool basename is resolved under
 * `tool_root` (used by tests with recording fakes). Stops at the first
 * non-zero exit, writes a short message to `err`, and returns TD_OK/IO. */
int td_tmsys_disk_execute(const td_tmsys_plan *plan, const char *tool_root,
                          char *err, size_t errcap);

/* Same execution but with an explicit environment array (NULL terminates).
 * The privileged helper passes a fixed minimal environment instead of
 * inheriting the caller's. */
int td_tmsys_disk_execute_env(const td_tmsys_plan *plan, const char *tool_root,
                              char *const envp[], char *err, size_t errcap);

/* True only when every argv[0] in the plan is one of the fixed tool paths the
 * builder can emit. Rejects a plan that was tampered with before exec. */
int td_tmsys_plan_tools_valid(const td_tmsys_plan *plan);

/* Execute with hardening: every child sets PR_SET_NO_NEW_PRIVS (and clears
 * supplementary groups when euid == 0). When `tool_root` is set the child also
 * drops to the caller's real uid/gid before exec, so fake self-test tools
 * never inherit elevated ids. */
int td_tmsys_disk_execute_safe(const td_tmsys_plan *plan, const char *tool_root,
                               char *const envp[], char *err, size_t errcap);

/* Privilege-boundary gate used by the helper entry point.
 *   privileged caller (setuid/sudo: ruid != euid or SUDO_UID set): requires
 *     euid == 0 and rejects every tool_root override, so a user driving the
 *     root helper can never redirect it at writable fake tools;
 *   direct root (ruid == euid == 0, no SUDO_UID): trusted, any tool_root;
 *   unprivileged caller (ruid == euid != 0): tool_root is required, which is
 *     the self-test path and can never gain privileges. */
int td_tmsys_helper_allowed(int ruid, int euid, int sudo_mode,
                            const char *tool_root);

/* Harden a still-privileged helper child: PR_SET_NO_NEW_PRIVS, clear the
 * supplementary groups when euid == 0, and set umask 022. Tools stay root
 * (mount/parted/mkfs need it) but cannot gain more privilege through
 * setuid/setgid binaries or file capabilities. */
int td_tmsys_priv_restrict(char *err, size_t errcap);

/* Drop to uid/gid (supplementary groups, setgid, setuid) and verify both the
 * real and effective ids. Used by the self-test path so fake tools never run
 * with elevated ids. Returns TD_OK/IO. */
int td_tmsys_priv_drop(unsigned uid, unsigned gid, char *err, size_t errcap);

/* Run lsblk -P with a fixed argv/environment and capture stdout (helper uses
 * its own inventory instead of trusting a caller-supplied file). `tool_root`
 * resolves `lsblk` under a fake directory only in self-test mode. */
int td_tmsys_lsblk_capture(const char *tool_root, char **out, size_t *len,
                           char *err, size_t errcap);

/* `--helper` entry point. Reads a line-oriented `key=value` request from
 * stdin, validates every field, rebuilds the plan, checks the device against
 * the helper's own lsblk inventory, and executes with a fixed environment.
 * Privileged mode only accepts uid/gid equal to SUDO_UID/SUDO_GID (or the real
 * ids when run as root directly) and pins fstab/data-dir to the system paths.
 * Returns an exit code: 0 ok, 3 rejected request, 4 tool failure. */
int td_tmsys_helper_run(void);

/* Rewrite /etc/fstab for auto-mount-partition. `enable` adds
 * `UUID=<uuid> <mountpoint> auto defaults,nofail,x-systemd.device-timeout=10s
 * [uid=,gid=,umask=0022] 0 0 # TMSYSTEM-AUTOMOUNT=<uuid>`; disable removes
 * tagged lines. Existing untagged UUID lines are left alone and cause
 * TD_ERR_INVALID, as do symlink/non-regular fstab files and mountpoints
 * outside `data_dir`. Writes via a same-directory temp file + rename and
 * preserves mode/owner. */
int td_tmsys_fstab_update(const char *fstab_path, const char *data_dir,
                          const char *uuid, const char *fs,
                          const char *mountpoint, unsigned uid, unsigned gid,
                          int enable, char *err, size_t errcap);

/* tmux argv builders. `session` must match ^[A-Za-z0-9_-]{1,64}$.
 * new-session: -L tmsystem -f CONF new-session -d -s S -x 120 -y 30 -c CWD CMD
 * attach:      -L tmsystem attach -t S
 * kill:        -L tmsystem kill-session -t S
 * returns TD_OK/INVALID/NOMEM. */
int td_tmsys_tmux_attach(td_tmsys_argv *out, const char *session);
int td_tmsys_tmux_kill(td_tmsys_argv *out, const char *session);
int td_tmsys_tmux_new(td_tmsys_argv *out, const char *session,
                      const char *cwd, const char *command);
int td_tmsys_tmux_has(td_tmsys_argv *out, const char *session);
int td_tmsys_tmux_capture_args(td_tmsys_argv *out, const char *session);
int td_tmsys_session_name_valid(const char *session);

/* --- files jail + listing ------------------------------------------ */

#define TD_TMSYS_PATH_MAX 1024
#define TD_TMSYS_FS_NAME_MAX 256
#define TD_TMSYS_LIST_LIMIT 5000
#define TD_TMSYS_FILE_MAX (2 * 1024 * 1024)

typedef struct {
  char name[TD_TMSYS_FS_NAME_MAX];
  char type[8]; /* dir | file | symlink | other */
  int is_symlink;
  int has_size;
  unsigned long long size;
  long long mtime;
} td_tmsys_entry;

typedef struct {
  td_tmsys_entry *entries;
  size_t count;
  size_t cap;
  int truncated;
} td_tmsys_listing;

/* Validate a UI path against the files root: no control characters or
 * backslashes, <= 1024 bytes, no `.`/`..` segments, 255-byte segments, no
 * `.tmsystem-tmp`. Absolute paths are accepted only when they start with the
 * real root. Writes the normalised relative path ("" for the root). */
int td_tmsys_path_clean(const char *root, const char *user_path, char *out_rel,
                        size_t cap);

/* Resolve `user_path` under `root` and assert the deepest existing ancestor
 * stays inside the real root. `do_not_follow_target` keeps the final component
 * unresolved (rename/delete tools); `forbid_symlink_parent` rejects a symlink
 * between the root and the target. Returns TD_OK/INVALID/IO. */
int td_tmsys_path_resolve(const char *root, const char *user_path,
                          int forbid_symlink_parent, int do_not_follow_target,
                          char *out_abs, size_t abscap, char *out_rel,
                          size_t relcap);

/* List a directory: dirs first, then case-insensitive name order, 5000-entry
 * cap, `.tmsystem-tmp` hidden. Symlinks to files/dirs report the target type
 * but keep is_symlink. Caller frees with td_tmsys_listing_free. */
int td_tmsys_list_dir(const char *root, const char *user_path,
                      td_tmsys_listing *out, char *err, size_t errcap);
void td_tmsys_listing_free(td_tmsys_listing *listing);

/* Read a regular file (never a directory/device) with a byte cap. */
int td_tmsys_read_file(const char *root, const char *user_path, size_t max_bytes,
                       char **data, size_t *len, char *err, size_t errcap);

/* Entry-name rules from files.js: 1..255 bytes, no control characters or
 * separators, not `.`/`..`, not `.tmsystem-tmp`. */
int td_tmsys_entry_name_valid(const char *name);

/* Create a file (`create`, fails if it exists), overwrite an existing path
 * (`save`), or make a directory (`mkdir`). Paths are jailed like listing.
 * `create`/`mkdir` create missing parents below the root. */
int td_tmsys_create_file(const char *root, const char *user_path,
                         const void *data, size_t len, char *err, size_t errcap);
int td_tmsys_save_file(const char *root, const char *user_path, const void *data,
                       size_t len, char *err, size_t errcap);
int td_tmsys_mkdir(const char *root, const char *user_path, char *err,
                   size_t errcap);

/* Rename/delete never follow the final component (a symlink is moved/removed
 * as a link). Rename refuses the root, invalid new names and existing
 * targets; delete refuses the root and removes directories recursively. */
int td_tmsys_rename_entry(const char *root, const char *user_path,
                          const char *new_name, char *out_rel, size_t relcap,
                          char *err, size_t errcap);
int td_tmsys_delete_entry(const char *root, const char *user_path, char *err,
                          size_t errcap);

/* Write an uploaded file into `dir_rel` under the root. The name must pass
 * td_tmsys_entry_name_valid; the data is staged beside the target and
 * rename(2)d into place, so a failure never leaves a partial file. With
 * `overwrite` false an existing target returns TD_ERR_INVALID with
 * "already exists". */
int td_tmsys_write_upload(const char *root, const char *dir_rel,
                          const char *name, const void *data, size_t len,
                          int overwrite, char *err, size_t errcap);

/* --- startup entries ------------------------------------------------ */

#define TD_TMSYS_STARTUP_MAX 64
#define TD_TMSYS_STARTUP_ID 16
#define TD_TMSYS_STARTUP_FILE "startup.json"

typedef struct {
  char id[TD_TMSYS_STARTUP_ID];
  char name[TD_TMSYS_NAME_MAX];
  char command[TD_TMSYS_ARG_MAX * 4];
  char cwd[TD_TMSYS_PATH_MAX];
  int enabled;
  long long created;
} td_tmsys_startup_entry;

typedef struct {
  td_tmsys_startup_entry entries[TD_TMSYS_STARTUP_MAX];
  size_t count;
} td_tmsys_startup;

/* Add a trimmed entry (name/command validated by td_tmsys_entry_validate) and
 * return its 8-hex id. Cwd is stored as supplied ("" = files root). */
int td_tmsys_startup_add(td_tmsys_startup *s, const char *name,
                         const char *command, const char *cwd, char *id_out,
                         size_t idcap);

/* Remove by id; returns TD_OK or TD_ERR_INVALID when not found. */
int td_tmsys_startup_remove(td_tmsys_startup *s, const char *id);

/* Set the boot-enabled flag; TD_OK or TD_ERR_INVALID when `id` is absent. */
int td_tmsys_startup_set_enabled(td_tmsys_startup *s, const char *id,
                                 int enabled);

/* Index of `id`, or -1. */
int td_tmsys_startup_find(const td_tmsys_startup *s, const char *id);

/* Store as version-1 JSON (`{"version":1,"entries":[...]}`). */
int td_tmsys_startup_serialize(const td_tmsys_startup *s, char **out,
                               size_t *len, char *err, size_t errcap);
int td_tmsys_startup_parse(const char *json, td_tmsys_startup *s, char *err,
                           size_t errcap);

/* Load/save `<dir>/startup.json` (ENOENT = empty store, atomic 0600 write). */
int td_tmsys_startup_load(const char *data_dir, td_tmsys_startup *s, char *err,
                          size_t errcap);
int td_tmsys_startup_save(const char *data_dir, const td_tmsys_startup *s,
                          char *err, size_t errcap);

/* `tm-st-<id>` into buf; TD_OK/INVALID. */
int td_tmsys_startup_session(const char *id, char *buf, size_t cap);

/* Run an entry in tmux (`-L tmsystem new-session -d -s tm-st-ID ... CWD CMD`),
 * resolving cwd inside `files_root`. `tool_root` resolves a fake `tmux` for
 * tests/guest; real runs require /usr/bin/tmux to be executable. */
int td_tmsys_startup_run(const td_tmsys_startup *s, const char *id,
                         const char *files_root, const char *tool_root,
                         char *err, size_t errcap);

/* `tmux -L tmsystem capture-pane -p -t tm-st-ID -S -200` for a live entry.
 * TD_ERR_INVALID when the entry is absent or not running, TD_ERR_IO when the
 * capture fails. `*out` is NUL-terminated and must be freed by the caller. */
int td_tmsys_startup_output(const td_tmsys_startup *s, const char *id,
                            const char *tool_root, char **out, size_t *len,
                            char *err, size_t errcap);

typedef struct {
  size_t started;
  size_t skipped;  /* already running */
  size_t disabled;
  size_t failed;
} td_tmsys_boot_stats;

/* Boot-time pass over the store (startup.js runStartupEntries): disabled
 * entries are skipped, live sessions are left alone, failures do not abort
 * the remaining entries. */
int td_tmsys_startup_boot_run(const td_tmsys_startup *s,
                              const char *files_root, const char *tool_root,
                              td_tmsys_boot_stats *stats, char *err,
                              size_t errcap);

/* Execute one argv (argv[0] is the tool) with no shell and the hardened child
 * rules; `tool_root` resolves the basename for fake-tool tests. */
int td_tmsys_tmux_run(const td_tmsys_argv *args, const char *tool_root,
                      char *err, size_t errcap);

/* Live-session probe: `tmux -L tmsystem has-session -t SESSION`. Any failure
 * (no server, tmux missing) means "not running", matching the JS wrapper.
 * Returns TD_OK with *running set, or TD_ERR_INVALID for a bad session name. */
int td_tmsys_tmux_session_running(const char *session, const char *tool_root,
                                  int *running, char *err, size_t errcap);

/* Capture a command's stdout, bounded (256 KiB), with the same hardened child
 * rules and fixed environment as td_tmsys_tmux_run. */
int td_tmsys_tmux_capture(const td_tmsys_argv *args, const char *tool_root,
                          char **out, size_t *len, char *err, size_t errcap);

/* --- loopback HTTP API ---------------------------------------------- */

/* Routes (all loopback only, Host/Origin checked):
 *   GET  /api/health
 *   GET  /api/startup
 *   POST /api/startup                 {"name","command","cwd"}
 *   PATCH /api/startup/<id>           {"enabled":true|false}
 *   DELETE /api/startup/<id>
 *   POST /api/startup/<id>/run        (409 when already running)
 *   POST /api/startup/<id>/stop
 *   GET  /api/startup/<id>/output
 *   GET  /api/files?path=REL
 *   GET  /api/files/content?path=REL
 *   POST /api/files/create            {"path","content"}
 *   POST /api/files/save              {"path","content"}
 *   POST /api/files/mkdir             {"path"}
 *   POST /api/files/rename            {"path","newName"}
 *   DELETE /api/files?path=REL
 *   POST /api/files/upload?path=DIR[&overwrite=1]  multipart/form-data
 * Serves until SIGTERM/SIGINT. fd must already be bound+listening. */
int td_tmsys_http_serve(int listen_fd, const char *data_dir,
                        const char *files_root, const char *tool_root);

#endif /* TD_TMSYSTEM_H */