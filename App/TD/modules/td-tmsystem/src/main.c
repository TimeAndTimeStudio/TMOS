/* main.c — td-tmsystem entry point (phase M0.5: TMSystem models → native C).
 *
 * Modes:
 *   --version
 *   --port-spec PORT [PROTO]
 *   --port-value VALUE
 *   --service-port SERVICE
 *   --entry NAME COMMAND
 *   --session SESSION
 *   --tmux CMD [ARG...]   attach|kill|new SESSION [CWD CMD]
 *   --disks FILE [FSTAB]  parse lsblk -P fixtures -> visible disks
 *   --disk-action ACTION  mount|unmount|format|rename|...
 *   --disk-allowed FILE DEVICE
 *   --disk-plan ACTION DEVICE [fs=.. label=.. target=.. root=.. part=..]
 *   --disk-exec ACTION DEVICE [fs=.. tool_root=.. fstab=.. data_dir=..]
 *   --helper             privileged entry point, key=value request on stdin
 *   --helper-gate RUID EUID SUDO_MODE TOOL_ROOT
 *   --path-clean ROOT PATH
 *   --files-list ROOT PATH
 *   --files-read ROOT PATH
 *   --files-create ROOT PATH CONTENT
 *   --files-save ROOT PATH CONTENT
 *   --files-mkdir ROOT PATH
 *   --files-rename ROOT PATH NAME
 *   --files-delete ROOT PATH
 *   --files-upload ROOT DIR NAME FILE [overwrite]
 *   --startup-add DIR NAME COMMAND CWD
 *   --startup-list DIR
 *   --startup-remove DIR ID
 *   --startup-enable DIR ID 0|1
 *   --startup-output DIR ID [TOOL_ROOT]
 *   --startup-boot DIR FILES_ROOT [TOOL_ROOT]
 *   --startup-run DIR ID FILES_ROOT [TOOL_ROOT]
 *   --serve PORT DATA_DIR FILES_ROOT [TOOL_ROOT]
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmsystem.h"

static int cmd_port_spec(const char *port, const char *proto) {
  char out[128];
  int rc = td_tmsys_port_spec(port, proto, out, sizeof(out));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid port spec\n");
    return 3;
  }
  printf("spec=%s\n", out);
  return 0;
}

static int cmd_port_value(const char *value) {
  if (td_tmsys_port_value_valid(value) != TD_OK) {
    printf("valid=0\n");
    return 3;
  }
  printf("valid=1\n");
  return 0;
}

static int cmd_service_port(const char *service) {
  printf("ports=%s\n", td_tmsys_service_port(service));
  return 0;
}

static int cmd_entry(const char *name, const char *command) {
  if (td_tmsys_entry_validate(name, command) != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid entry\n");
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

static int cmd_session(const char *session) {
  printf("valid=%d\n", td_tmsys_session_name_valid(session));
  return td_tmsys_session_name_valid(session) ? 0 : 3;
}

static void print_args(const td_tmsys_argv *args) {
  printf("argv=%zu\n", args->argc);
  for (size_t i = 0; i < args->argc; i++) {
    printf("arg%zu=%s\n", i, args->argv[i]);
  }
}

static int cmd_tmux(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmsystem: --tmux needs attach|kill|new\n");
    return 3;
  }
  td_tmsys_argv args;
  memset(&args, 0, sizeof(args));
  int rc = TD_ERR_INVALID;
  if (strcmp(argv[2], "attach") == 0) {
    rc = td_tmsys_tmux_attach(&args, argv[3]);
  } else if (strcmp(argv[2], "kill") == 0) {
    rc = td_tmsys_tmux_kill(&args, argv[3]);
  } else if (strcmp(argv[2], "new") == 0 && argc >= 6) {
    rc = td_tmsys_tmux_new(&args, argv[3], argv[4], argv[5]);
  }
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmsystem: bad tmux request\n");
    return 3;
  }
  print_args(&args);
  return 0;
}

static int cmd_disks(const char *path, const char *fstab_path) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    fprintf(stderr, "td-tmsystem: cannot read %s\n", path);
    return 3;
  }
  static char buf[65536];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  int read_err = ferror(f);
  fclose(f);
  if (read_err) {
    fprintf(stderr, "td-tmsystem: cannot read %s\n", path);
    return 3;
  }
  buf[n] = '\0';
  char *fstab = NULL;
  static char fstab_buf[16384];
  if (fstab_path != NULL) {
    FILE *ff = fopen(fstab_path, "rb");
    if (ff != NULL) {
      size_t fn = fread(fstab_buf, 1, sizeof(fstab_buf) - 1, ff);
      fclose(ff);
      fstab_buf[fn] = '\0';
      fstab = fstab_buf;
    }
  }
  td_tmsys_disks disks;
  int rc = td_tmsys_disks_parse(buf, &disks);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid lsblk input\n");
    return 3;
  }
  printf("disks=%d\n", disks.count);
  printf("hidden=%d\n", disks.hidden_system);
  for (int i = 0; i < disks.count; i++) {
    const td_tmsys_disk *d = &disks.disks[i];
    printf("disk%d.name=%s\n", i, d->name);
    printf("disk%d.size=%llu\n", i, d->bytes);
    printf("disk%d.transport=%s\n", i, d->transport);
    printf("disk%d.model=%s\n", i, d->model);
    printf("disk%d.removable=%d\n", i, d->removable);
    printf("disk%d.partitions=%d\n", i, d->partition_count);
    for (int j = 0; j < d->partition_count; j++) {
      const td_tmsys_partition *p = &d->partitions[j];
      printf("part%d.%d.name=%s\n", i, j, p->name);
      printf("part%d.%d.size=%llu\n", i, j, p->bytes);
      printf("part%d.%d.fstype=%s\n", i, j, p->fstype);
      printf("part%d.%d.mount=%s\n", i, j, p->mount);
      printf("part%d.%d.swap=%d\n", i, j, p->is_swap);
      printf("part%d.%d.automount=%d\n", i, j,
             fstab != NULL
                 ? td_tmsys_fstab_automount(fstab, p->uuid)
                 : 0);
    }
  }
  return 0;
}

static int cmd_disk_action(const char *action) {
  printf("valid=%d\n", td_tmsys_disk_action_valid(action) == TD_OK ? 1 : 0);
  return td_tmsys_disk_action_valid(action) == TD_OK ? 0 : 3;
}

static int cmd_disk_allowed(const char *path, const char *device) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    fprintf(stderr, "td-tmsystem: cannot read %s\n", path);
    return 3;
  }
  static char buf[65536];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  td_tmsys_disks disks;
  if (td_tmsys_disks_parse(buf, &disks) != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid lsblk input\n");
    return 3;
  }
  printf("allowed=%d\n", td_tmsys_disk_allowed(&disks, device));
  return 0;
}

static int cmd_disk_plan(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmsystem: --disk-plan needs ACTION DEVICE\n");
    return 3;
  }
  td_tmsys_disk_request req;
  memset(&req, 0, sizeof(req));
  req.action = argv[2];
  req.device = argv[3];
  req.uid = 1000;
  req.gid = 1000;
  for (int i = 4; i < argc; i++) {
    const char *eq = strchr(argv[i], '=');
    if (eq == NULL) {
      fprintf(stderr, "td-tmsystem: --disk-plan expects key=value\n");
      return 3;
    }
    size_t klen = (size_t)(eq - argv[i]);
    const char *val = eq + 1;
#define TD_PLAN_KEY(name)                                                   \
  (klen == sizeof(name) - 1 && strncmp(argv[i], name, klen) == 0)
    if (TD_PLAN_KEY("fs")) {
      req.fs = val;
    } else if (TD_PLAN_KEY("label")) {
      req.label = val;
    } else if (TD_PLAN_KEY("target")) {
      req.target = val;
    } else if (TD_PLAN_KEY("root")) {
      req.root = val;
    } else if (TD_PLAN_KEY("new")) {
      req.new_device = val;
    } else if (TD_PLAN_KEY("uid")) {
      req.uid = (unsigned)strtoul(val, NULL, 10);
    } else if (TD_PLAN_KEY("gid")) {
      req.gid = (unsigned)strtoul(val, NULL, 10);
    } else if (TD_PLAN_KEY("part")) {
      req.partno = (int)strtol(val, NULL, 10);
    } else if (TD_PLAN_KEY("enabled")) {
      req.enabled = strcmp(val, "1") == 0;
    }
#undef TD_PLAN_KEY
  }
  td_tmsys_plan plan;
  if (td_tmsys_disk_plan(&plan, &req) != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid disk plan\n");
    return 3;
  }
  printf("cmds=%zu\n", plan.count);
  for (size_t i = 0; i < plan.count; i++) {
    printf("cmd%zu.argc=%zu\n", i, plan.cmds[i].argc);
    for (size_t j = 0; j < plan.cmds[i].argc; j++) {
      printf("cmd%zu.arg%zu=%s\n", i, j, plan.cmds[i].argv[j]);
    }
  }
  return 0;
}

static int cmd_disk_exec(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmsystem: --disk-exec needs ACTION DEVICE\n");
    return 3;
  }
  td_tmsys_disk_request req;
  memset(&req, 0, sizeof(req));
  req.action = argv[2];
  req.device = argv[3];
  req.uid = 1000;
  req.gid = 1000;
  const char *tool_root = NULL;
  const char *fstab = NULL;
  const char *data_dir = NULL;
  for (int i = 4; i < argc; i++) {
    const char *eq = strchr(argv[i], '=');
    if (eq == NULL) {
      fprintf(stderr, "td-tmsystem: --disk-exec expects key=value\n");
      return 3;
    }
    size_t klen = (size_t)(eq - argv[i]);
    const char *val = eq + 1;
#define TD_EXEC_KEY(name)                                                   \
  (klen == sizeof(name) - 1 && strncmp(argv[i], name, klen) == 0)
    if (TD_EXEC_KEY("fs")) {
      req.fs = val;
    } else if (TD_EXEC_KEY("label")) {
      req.label = val;
    } else if (TD_EXEC_KEY("target")) {
      req.target = val;
    } else if (TD_EXEC_KEY("root")) {
      req.root = val;
    } else if (TD_EXEC_KEY("new")) {
      req.new_device = val;
    } else if (TD_EXEC_KEY("uuid")) {
      req.uuid = val;
    } else if (TD_EXEC_KEY("uid")) {
      req.uid = (unsigned)strtoul(val, NULL, 10);
    } else if (TD_EXEC_KEY("gid")) {
      req.gid = (unsigned)strtoul(val, NULL, 10);
    } else if (TD_EXEC_KEY("part")) {
      req.partno = (int)strtol(val, NULL, 10);
    } else if (TD_EXEC_KEY("enabled")) {
      req.enabled = strcmp(val, "1") == 0;
    } else if (TD_EXEC_KEY("tool_root")) {
      tool_root = val;
    } else if (TD_EXEC_KEY("fstab")) {
      fstab = val;
    } else if (TD_EXEC_KEY("data_dir")) {
      data_dir = val;
    }
#undef TD_EXEC_KEY
  }

  char err[256];
  err[0] = '\0';
  if (strcmp(req.action, "auto-mount-partition") == 0) {
    if (fstab == NULL || req.uuid == NULL) {
      fprintf(stderr, "td-tmsystem: auto-mount needs fstab= and uuid=\n");
      return 3;
    }
    if (td_tmsys_fstab_update(fstab, data_dir, req.uuid, req.fs, req.target,
                              req.uid, req.gid, req.enabled, err,
                              sizeof(err)) != TD_OK) {
      fprintf(stderr, "td-tmsystem: fstab: %s\n", err);
      return 3;
    }
    printf("fstab=%s\n", req.enabled ? "enabled" : "disabled");
  }

  td_tmsys_plan plan;
  if (td_tmsys_disk_plan(&plan, &req) != TD_OK) {
    fprintf(stderr, "td-tmsystem: invalid disk plan\n");
    return 3;
  }
  printf("cmds=%zu\n", plan.count);
  if (td_tmsys_disk_execute(&plan, tool_root, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: exec: %s\n", err);
    return 3;
  }
  printf("exec=ok\n");
  return 0;
}

static int cmd_helper_gate(int argc, char **argv) {
  if (argc != 6) {
    fprintf(stderr, "td-tmsystem: --helper-gate needs RUID EUID SUDO_MODE "
                    "TOOL_ROOT\n");
    return 3;
  }
  int ruid = (int)strtol(argv[2], NULL, 10);
  int euid = (int)strtol(argv[3], NULL, 10);
  int sudo_mode = strcmp(argv[4], "1") == 0;
  int ok = td_tmsys_helper_allowed(ruid, euid, sudo_mode, argv[5]) == TD_OK;
  printf("allowed=%d\n", ok);
  return ok ? 0 : 3;
}


static int cmd_path_clean(const char *root, const char *path) {
  char rel[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_path_clean(root, path, rel, sizeof(rel)) != TD_OK) {
    printf("clean=0\n");
    return 3;
  }
  printf("clean=1\nrel=%s\n", rel);
  return 0;
}

static int cmd_files_list(const char *root, const char *path) {
  td_tmsys_listing listing;
  char err[128];
  if (td_tmsys_list_dir(root, path, &listing, err, sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("count=%zu\ntruncated=%d\n", listing.count, listing.truncated);
  for (size_t i = 0; i < listing.count; i++) {
    const td_tmsys_entry *e = &listing.entries[i];
    if (e->has_size) {
      printf("entry=%s|%s|%d|%llu|%lld\n", e->name, e->type, e->is_symlink,
             e->size, e->mtime);
    } else {
      printf("entry=%s|%s|%d|-\n", e->name, e->type, e->is_symlink);
    }
  }
  td_tmsys_listing_free(&listing);
  return 0;
}

static int cmd_files_read(const char *root, const char *path) {
  char *data = NULL;
  size_t len = 0;
  char err[128];
  if (td_tmsys_read_file(root, path, TD_TMSYS_FILE_MAX, &data, &len, err,
                         sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("size=%zu\n", len);
  fwrite(data, 1, len, stdout);
  free(data);
  return 0;
}


static int cmd_files_create(const char *root, const char *path,
                            const char *content) {
  char err[160];
  if (td_tmsys_create_file(root, path, content, strlen(content), err,
                           sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("created=%s\n", path);
  return 0;
}

static int cmd_files_save(const char *root, const char *path,
                          const char *content) {
  char err[160];
  if (td_tmsys_save_file(root, path, content, strlen(content), err,
                         sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("saved=%s\n", path);
  return 0;
}

static int cmd_files_mkdir(const char *root, const char *path) {
  char err[160];
  if (td_tmsys_mkdir(root, path, err, sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("mkdir=%s\n", path);
  return 0;
}

static int cmd_files_rename(const char *root, const char *path,
                            const char *name) {
  char err[160];
  char out[TD_TMSYS_PATH_MAX + 1];
  if (td_tmsys_rename_entry(root, path, name, out, sizeof(out), err,
                            sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("renamed=%s\n", out);
  return 0;
}

static int cmd_files_delete(const char *root, const char *path) {
  char err[160];
  if (td_tmsys_delete_entry(root, path, err, sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("deleted=%s\n", path);
  return 0;
}

static int cmd_files_upload(const char *root, const char *dir,
                            const char *name, const char *file,
                            const char *overwrite_text) {
  FILE *f = fopen(file, "rb");
  if (f == NULL) {
    printf("error=cannot open source\n");
    return 3;
  }
  size_t cap = 8 * 1024 * 1024 + 1;
  char *data = malloc(cap);
  if (data == NULL) {
    fclose(f);
    printf("error=out of memory\n");
    return 3;
  }
  size_t len = fread(data, 1, cap, f);
  int bad = ferror(f);
  fclose(f);
  if (bad) {
    free(data);
    printf("error=cannot read source\n");
    return 3;
  }
  int overwrite = overwrite_text != NULL && strcmp(overwrite_text, "1") == 0;
  char err[160];
  int rc = td_tmsys_write_upload(root, dir, name, data, len, overwrite, err,
                                 sizeof(err));
  free(data);
  if (rc != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("uploaded=%s/%s\n", dir, name);
  return 0;
}

static int cmd_startup_add(int argc, char **argv) {
  if (argc < 6) {
    fprintf(stderr, "td-tmsystem: --startup-add needs DIR NAME COMMAND CWD\n");
    return 3;
  }
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(argv[2], &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  char id[TD_TMSYS_STARTUP_ID];
  if (td_tmsys_startup_add(&startup, argv[3], argv[4], argv[5], id,
                           sizeof(id)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: invalid entry\n");
    return 3;
  }
  if (td_tmsys_startup_save(argv[2], &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  printf("id=%s\n", id);
  return 0;
}

static int cmd_startup_list(const char *dir) {
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(dir, &startup, err, sizeof(err)) != TD_OK) {
    printf("error=%s\n", err);
    return 3;
  }
  printf("count=%zu\n", startup.count);
  for (size_t i = 0; i < startup.count; i++) {
    const td_tmsys_startup_entry *e = &startup.entries[i];
    printf("entry=%s|%s|%s|%s|%d|%lld\n", e->id, e->name, e->command, e->cwd,
           e->enabled, e->created);
  }
  return 0;
}

static int cmd_startup_remove(const char *dir, const char *id) {
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  if (td_tmsys_startup_remove(&startup, id) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: entry not found\n");
    return 3;
  }
  if (td_tmsys_startup_save(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  printf("deleted=%s\n", id);
  return 0;
}

static int cmd_startup_enable(const char *dir, const char *id,
                              const char *value) {
  int enabled = strcmp(value, "1") == 0;
  if (strcmp(value, "0") != 0 && !enabled) {
    fprintf(stderr, "td-tmsystem: --startup-enable needs 0 or 1\n");
    return 3;
  }
  td_tmsys_startup startup;
  char err[160];
  if (td_tmsys_startup_load(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  if (td_tmsys_startup_set_enabled(&startup, id, enabled) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: entry not found\n");
    return 3;
  }
  if (td_tmsys_startup_save(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  printf("enabled=%d\n", enabled);
  return 0;
}

static int cmd_startup_run(int argc, char **argv) {
  if (argc < 5) {
    fprintf(stderr, "td-tmsystem: --startup-run needs DIR ID FILES_ROOT "
                    "[TOOL_ROOT]\n");
    return 3;
  }
  td_tmsys_startup startup;
  char err[256];
  if (td_tmsys_startup_load(argv[2], &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  const char *tool_root = argc > 5 ? argv[5] : NULL;
  if (td_tmsys_startup_run(&startup, argv[3], argv[4], tool_root, err,
                           sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: run: %s\n", err);
    return 3;
  }
  char session[TD_TMSYS_NAME_MAX];
  (void)td_tmsys_startup_session(argv[3], session, sizeof(session));
  printf("started=1\nsession=%s\n", session);
  return 0;
}

static int cmd_startup_output(const char *dir, const char *id,
                              const char *tool_root) {
  td_tmsys_startup startup;
  char err[256];
  if (td_tmsys_startup_load(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  char *text = NULL;
  size_t len = 0;
  if (td_tmsys_startup_output(&startup, id, tool_root, &text, &len, err,
                              sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: output: %s\n", err);
    return 3;
  }
  printf("running=1\noutput-begin\n");
  if (len != 0) {
    fwrite(text, 1, len, stdout);
  }
  printf("\noutput-end\n");
  free(text);
  return 0;
}

static int cmd_startup_boot(const char *dir, const char *files_root,
                            const char *tool_root) {
  td_tmsys_startup startup;
  char err[256];
  if (td_tmsys_startup_load(dir, &startup, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: startup: %s\n", err);
    return 3;
  }
  td_tmsys_boot_stats stats;
  if (td_tmsys_startup_boot_run(&startup, files_root, tool_root, &stats, err,
                                sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem: boot: %s\n", err);
    return 3;
  }
  printf("started=%zu skipped=%zu disabled=%zu failed=%zu\n", stats.started,
         stats.skipped, stats.disabled, stats.failed);
  return 0;
}

static int cmd_serve(const char *port_text, const char *data_dir,
                     const char *files_root, const char *tool_root) {
  long port = strtol(port_text, NULL, 10);
  if (port < 0 || port > 65535) {
    fprintf(stderr, "td-tmsystem: invalid port\n");
    return 3;
  }
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    perror("td-tmsystem: socket");
    return 3;
  }
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons((unsigned short)port);
  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 16) != 0) {
    perror("td-tmsystem: bind");
    close(fd);
    return 3;
  }
  socklen_t alen = sizeof(addr);
  if (getsockname(fd, (struct sockaddr *)&addr, &alen) == 0) {
    port = ntohs(addr.sin_port);
  }
  printf("port=%ld\n", port);
  fflush(stdout);
  int rc = td_tmsys_http_serve(fd, data_dir, files_root, tool_root);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmsystem %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--port-spec") == 0) {
    return cmd_port_spec(argv[2], argc > 3 ? argv[3] : NULL);
  }
  if (argc >= 3 && strcmp(argv[1], "--port-value") == 0) {
    return cmd_port_value(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--service-port") == 0) {
    return cmd_service_port(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--entry") == 0) {
    return cmd_entry(argv[2], argv[3]);
  }
  if (argc >= 3 && strcmp(argv[1], "--session") == 0) {
    return cmd_session(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--tmux") == 0) {
    return cmd_tmux(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--disks") == 0) {
    return cmd_disks(argv[2], argc > 3 ? argv[3] : NULL);
  }
  if (argc >= 3 && strcmp(argv[1], "--disk-action") == 0) {
    return cmd_disk_action(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--disk-allowed") == 0) {
    return cmd_disk_allowed(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--disk-plan") == 0) {
    return cmd_disk_plan(argc, argv);
  }
  if (argc >= 4 && strcmp(argv[1], "--disk-exec") == 0) {
    return cmd_disk_exec(argc, argv);
  }
  if (argc >= 2 && strcmp(argv[1], "--helper-gate") == 0) {
    return cmd_helper_gate(argc, argv);
  }
  if (argc >= 4 && strcmp(argv[1], "--path-clean") == 0) {
    return cmd_path_clean(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--files-list") == 0) {
    return cmd_files_list(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--files-read") == 0) {
    return cmd_files_read(argv[2], argv[3]);
  }
  if (argc >= 5 && strcmp(argv[1], "--files-create") == 0) {
    return cmd_files_create(argv[2], argv[3], argv[4]);
  }
  if (argc >= 5 && strcmp(argv[1], "--files-save") == 0) {
    return cmd_files_save(argv[2], argv[3], argv[4]);
  }
  if (argc >= 4 && strcmp(argv[1], "--files-mkdir") == 0) {
    return cmd_files_mkdir(argv[2], argv[3]);
  }
  if (argc >= 5 && strcmp(argv[1], "--files-rename") == 0) {
    return cmd_files_rename(argv[2], argv[3], argv[4]);
  }
  if (argc >= 4 && strcmp(argv[1], "--files-delete") == 0) {
    return cmd_files_delete(argv[2], argv[3]);
  }
  if (argc >= 6 && strcmp(argv[1], "--files-upload") == 0) {
    return cmd_files_upload(argv[2], argv[3], argv[4], argv[5],
                            argc > 6 ? argv[6] : NULL);
  }
  if (argc >= 3 && strcmp(argv[1], "--startup-add") == 0) {
    return cmd_startup_add(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--startup-list") == 0) {
    return cmd_startup_list(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--startup-remove") == 0) {
    return cmd_startup_remove(argv[2], argv[3]);
  }
  if (argc >= 5 && strcmp(argv[1], "--startup-enable") == 0) {
    return cmd_startup_enable(argv[2], argv[3], argv[4]);
  }
  if (argc >= 3 && strcmp(argv[1], "--startup-run") == 0) {
    return cmd_startup_run(argc, argv);
  }
  if (argc >= 4 && strcmp(argv[1], "--startup-output") == 0) {
    return cmd_startup_output(argv[2], argv[3], argc > 4 ? argv[4] : NULL);
  }
  if (argc >= 4 && strcmp(argv[1], "--startup-boot") == 0) {
    return cmd_startup_boot(argv[2], argv[3], argc > 4 ? argv[4] : NULL);
  }
  if (argc >= 5 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2], argv[3], argv[4], argc > 5 ? argv[5] : NULL);
  }
  if (argc >= 2 && strcmp(argv[1], "--helper") == 0) {
    if (argc != 2) {
      fprintf(stderr, "td-tmsystem: --helper takes no arguments\n");
      return 3;
    }
    return td_tmsys_helper_run();
  }
  printf("td-tmsystem %s: stub (models via --port-spec/--port-value/"
         "--service-port/--entry/--session/--tmux/--disks/--disk-action/"
         "--disk-allowed/--disk-plan/--disk-exec/--helper/--serve)\n",
         TD_MODULE_VERSION);
  return 0;
}