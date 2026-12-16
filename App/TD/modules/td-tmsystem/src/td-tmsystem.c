/* td-tmsystem.c — TMSystem firewall/startup/tmux models. */
#include "td-tmsystem.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int parse_port_number(const char *s, size_t len, unsigned *out) {
  if (len == 0 || len > 5) {
    return TD_ERR_INVALID;
  }
  unsigned long v = 0;
  for (size_t i = 0; i < len; i++) {
    if (!isdigit((unsigned char)s[i])) {
      return TD_ERR_INVALID;
    }
    v = v * 10 + (unsigned long)(s[i] - '0');
  }
  if (v < 1 || v > 65535) {
    return TD_ERR_INVALID;
  }
  *out = (unsigned)v;
  return TD_OK;
}

int td_tmsys_port_spec(const char *port, const char *proto, char *out,
                       size_t cap) {
  if (port == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  char pbuf[64];
  size_t n = strlen(port);
  if (n >= sizeof(pbuf)) {
    return TD_ERR_INVALID;
  }
  memcpy(pbuf, port, n + 1);
  char *value = trim_in_place(pbuf);

  char lbuf[16];
  const char *raw_proto = proto != NULL && proto[0] != '\0' ? proto : "tcp";
  size_t pl = strlen(raw_proto);
  if (pl >= sizeof(lbuf)) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i <= pl; i++) {
    lbuf[i] = (char)tolower((unsigned char)raw_proto[i]);
  }
  if (strcmp(lbuf, "tcp") != 0 && strcmp(lbuf, "udp") != 0) {
    return TD_ERR_INVALID;
  }

  const char *dash = strchr(value, '-');
  unsigned start = 0;
  unsigned end = 0;
  if (dash == NULL) {
    if (parse_port_number(value, strlen(value), &start) != TD_OK) {
      return TD_ERR_INVALID;
    }
    end = start;
  } else {
    if (parse_port_number(value, (size_t)(dash - value), &start) != TD_OK) {
      return TD_ERR_INVALID;
    }
    if (parse_port_number(dash + 1, strlen(dash + 1), &end) != TD_OK) {
      return TD_ERR_INVALID;
    }
    if (end < start) {
      return TD_ERR_INVALID;
    }
  }
  int m = snprintf(out, cap, "%s/%s", value, lbuf);
  if (m < 0 || (size_t)m >= cap) {
    return TD_ERR_NOMEM;
  }
  return TD_OK;
}

int td_tmsys_port_value_valid(const char *value) {
  if (value == NULL) {
    return TD_ERR_INVALID;
  }
  const char *slash = strchr(value, '/');
  if (slash == NULL) {
    return TD_ERR_INVALID;
  }
  const char *proto = slash + 1;
  if (strcmp(proto, "tcp") != 0 && strcmp(proto, "udp") != 0) {
    return TD_ERR_INVALID;
  }
  char pbuf[64];
  size_t n = (size_t)(slash - value);
  if (n == 0 || n >= sizeof(pbuf)) {
    return TD_ERR_INVALID;
  }
  memcpy(pbuf, value, n);
  pbuf[n] = '\0';
  char out[80];
  return td_tmsys_port_spec(pbuf, proto, out, sizeof(out));
}

const char *td_tmsys_service_port(const char *service) {
  if (service == NULL) {
    return "";
  }
  static const struct {
    const char *name;
    const char *ports;
  } map[] = {
      {"ssh", "22/tcp"},
      {"http", "80/tcp"},
      {"https", "443/tcp"},
      {"dns", "53/tcp+udp"},
      {"dhcpv6", "546/udp"},
      {"dhcpv6-client", "546/udp"},
      {"cockpit", "9090/tcp"},
      {"mdns", "5353/udp"},
  };
  for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
    if (strcmp(service, map[i].name) == 0) {
      return map[i].ports;
    }
  }
  return "";
}

int td_tmsys_entry_validate(const char *name, const char *command) {
  if (name == NULL || command == NULL) {
    return TD_ERR_INVALID;
  }
  size_t nlen = strlen(name);
  if (nlen < 1 || nlen > 40) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < nlen; i++) {
    unsigned char c = (unsigned char)name[i];
    if (c < 0x20 || c == 0x7f) {
      return TD_ERR_INVALID;
    }
  }
  size_t clen = strlen(command);
  if (clen < 1 || clen > 2000) {
    return TD_ERR_INVALID;
  }
  if (strchr(command, '\n') != NULL || strchr(command, '\r') != NULL) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_tmsys_session_name_valid(const char *session) {
  if (session == NULL) {
    return 0;
  }
  size_t n = strlen(session);
  if (n < 1 || n > 64) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = session[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

static int arg_push(td_tmsys_argv *out, const char *arg) {
  if (out->argc >= TD_TMSYS_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(arg);
  if (n >= TD_TMSYS_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], arg, n + 1);
  out->argc++;
  return TD_OK;
}

int td_tmsys_tmux_attach(td_tmsys_argv *out, const char *session) {
  if (out == NULL || !td_tmsys_session_name_valid(session)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "-L");
  if (rc == TD_OK) {
    rc = arg_push(out, "tmsystem");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "attach");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-t");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, session);
  }
  return rc;
}

int td_tmsys_tmux_kill(td_tmsys_argv *out, const char *session) {
  if (out == NULL || !td_tmsys_session_name_valid(session)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "-L");
  if (rc == TD_OK) {
    rc = arg_push(out, "tmsystem");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "kill-session");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-t");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, session);
  }
  return rc;
}

int td_tmsys_tmux_has(td_tmsys_argv *out, const char *session) {
  if (out == NULL || !td_tmsys_session_name_valid(session)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "-L");
  if (rc == TD_OK) {
    rc = arg_push(out, "tmsystem");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "has-session");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-t");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, session);
  }
  return rc;
}

int td_tmsys_tmux_capture_args(td_tmsys_argv *out, const char *session) {
  if (out == NULL || !td_tmsys_session_name_valid(session)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "-L");
  if (rc == TD_OK) {
    rc = arg_push(out, "tmsystem");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "capture-pane");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-p");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-t");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, session);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-S");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-200");
  }
  return rc;
}

int td_tmsys_tmux_new(td_tmsys_argv *out, const char *session,
                      const char *cwd, const char *command) {
  if (out == NULL || !td_tmsys_session_name_valid(session) || cwd == NULL ||
      command == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "-L");
  if (rc == TD_OK) {
    rc = arg_push(out, "tmsystem");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-f");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "/run/user/tmsystem/tmux.conf");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "new-session");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-d");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-s");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, session);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-x");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "120");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-y");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "30");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-c");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, cwd);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, command);
  }
  return rc;
}
/* --- disks ------------------------------------------------------------ */

#define TD_TMSYS_DEV_MAX 128
#define TD_TMSYS_LINE_MAX 2048

typedef struct {
  char name[TD_TMSYS_NAME_MAX];
  char path[TD_TMSYS_MOUNT_MAX];
  char type[16];
  char pkname[TD_TMSYS_NAME_MAX];
  char fstype[TD_TMSYS_FSTYPE_MAX];
  char model[TD_TMSYS_MODEL_MAX];
  char transport[TD_TMSYS_TRANSPORT_MAX];
  char uuid[TD_TMSYS_NAME_MAX];
  char mount[TD_TMSYS_MOUNT_MAX];
  unsigned long long bytes;
  int removable;
  int system;
} tmsys_dev;

static const char *const tmsys_system_mounts[] = {
    "/", "/boot", "/boot/efi", "/var", "/usr", "/etc", "[SWAP]"};

static int mount_is_system(const char *mount) {
  const char *p = mount;
  while (*p != '\0') {
    const char *nl = strchr(p, '\n');
    size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
    for (size_t i = 0; i < sizeof(tmsys_system_mounts) /
                               sizeof(tmsys_system_mounts[0]);
         i++) {
      if (strlen(tmsys_system_mounts[i]) == len &&
          strncmp(p, tmsys_system_mounts[i], len) == 0) {
        return 1;
      }
    }
    if (nl == NULL) {
      break;
    }
    p = nl + 1;
  }
  return 0;
}

static void copy_field(char *dst, size_t cap, const char *src, size_t len) {
  if (len >= cap) {
    len = cap - 1;
  }
  memcpy(dst, src, len);
  dst[len] = '\0';
}

/* Copy a quoted value, turning `\n` into a newline (lsblk escapes multiple
 * mountpoints that way) and dropping the escaping backslash elsewhere. */
static void parse_quoted(const char **pp, char *dst, size_t cap) {
  const char *p = *pp;
  size_t used = 0;
  while (*p != '\0' && *p != '"') {
    char c = *p++;
    if (c == '\\' && *p != '\0') {
      char e = *p++;
      c = (e == 'n') ? '\n' : e;
    }
    if (used + 1 < cap) {
      dst[used++] = c;
    }
  }
  dst[used] = '\0';
  if (*p == '"') {
    p++;
  }
  *pp = p;
}

static void parse_tokens(const char *line, tmsys_dev *d) {
  const char *p = line;
  while (*p != '\0') {
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    const char *key = p;
    while (*p != '\0' && *p != '=' && *p != ' ') {
      p++;
    }
    size_t keylen = (size_t)(p - key);
    if (*p != '=') {
      continue;
    }
    p++;
    char value[TD_TMSYS_LINE_MAX];
    if (*p == '"') {
      p++;
      parse_quoted(&p, value, sizeof(value));
    } else {
      const char *start = p;
      while (*p != '\0' && *p != ' ') {
        p++;
      }
      copy_field(value, sizeof(value), start, (size_t)(p - start));
    }
#define TMSYS_FIELD(name, field)                                            \
  if (keylen == sizeof(name) - 1 && strncmp(key, name, keylen) == 0) {      \
    copy_field(d->field, sizeof(d->field), value, strlen(value));           \
  }
    TMSYS_FIELD("NAME", name)
    else TMSYS_FIELD("PATH", path)
    else TMSYS_FIELD("TYPE", type)
    else TMSYS_FIELD("PKNAME", pkname)
    else TMSYS_FIELD("FSTYPE", fstype)
    else TMSYS_FIELD("MODEL", model)
    else TMSYS_FIELD("TRAN", transport)
    else TMSYS_FIELD("MOUNTPOINT", mount)
    else TMSYS_FIELD("UUID", uuid)
    else if ((keylen == 11 && strncmp(key, "MOUNTPOINTS", keylen) == 0)) {
      copy_field(d->mount, sizeof(d->mount), value, strlen(value));
    } else if (keylen == 4 && strncmp(key, "SIZE", keylen) == 0) {
      char *end = NULL;
      unsigned long long v = strtoull(value, &end, 10);
      if (end != value && *end == '\0') {
        d->bytes = v;
      }
    } else if (keylen == 2 && strncmp(key, "RM", keylen) == 0) {
      d->removable = strcmp(value, "1") == 0;
    }
#undef TMSYS_FIELD
  }
}

static int dev_is_virtual(const tmsys_dev *d) {
  static const char *const prefixes[] = {
      "/dev/loop", "/dev/ram", "/dev/zram", "/dev/sr"};
  for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
    size_t n = strlen(prefixes[i]);
    if (strncmp(d->path, prefixes[i], n) == 0) {
      return 1;
    }
  }
  return 0;
}

int td_tmsys_disks_parse(const char *lsblk, td_tmsys_disks *out) {
  if (lsblk == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  tmsys_dev devs[TD_TMSYS_DEV_MAX];
  int ndev = 0;
  const char *p = lsblk;
  while (*p != '\0') {
    const char *end = strchr(p, '\n');
    size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
    if (len > 0) {
      char line[TD_TMSYS_LINE_MAX];
      if (len >= sizeof(line)) {
        return TD_ERR_INVALID;
      }
      memcpy(line, p, len);
      line[len] = '\0';
      if (ndev >= TD_TMSYS_DEV_MAX) {
        return TD_ERR_NOMEM;
      }
      memset(&devs[ndev], 0, sizeof(devs[ndev]));
      parse_tokens(line, &devs[ndev]);
      if (devs[ndev].path[0] == '\0') {
        return TD_ERR_INVALID;
      }
      ndev++;
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }

  for (int i = 0; i < ndev; i++) {
    if (devs[i].mount[0] != '\0' && mount_is_system(devs[i].mount)) {
      devs[i].system = 1;
    }
  }
  int changed = 1;
  while (changed) {
    changed = 0;
    for (int i = 0; i < ndev; i++) {
      if (!devs[i].system || devs[i].pkname[0] == '\0') {
        continue;
      }
      for (int j = 0; j < ndev; j++) {
        if (!devs[j].system && strcmp(devs[j].name, devs[i].pkname) == 0) {
          devs[j].system = 1;
          changed = 1;
        }
      }
    }
  }

  for (int i = 0; i < ndev; i++) {
    if (strcmp(devs[i].type, "disk") != 0) {
      continue;
    }
    if (devs[i].system) {
      out->hidden_system++;
      continue;
    }
    if (dev_is_virtual(&devs[i])) {
      continue;
    }
    if (out->count >= TD_TMSYS_DISK_MAX) {
      break;
    }
    td_tmsys_disk *disk = &out->disks[out->count++];
    memset(disk, 0, sizeof(*disk));
    copy_field(disk->name, sizeof(disk->name), devs[i].name,
               strlen(devs[i].name));
    copy_field(disk->model, sizeof(disk->model), devs[i].model,
               strlen(devs[i].model));
    copy_field(disk->transport, sizeof(disk->transport), devs[i].transport,
               strlen(devs[i].transport));
    disk->bytes = devs[i].bytes;
    disk->removable = devs[i].removable;
    for (int j = 0; j < ndev && disk->partition_count < TD_TMSYS_PART_MAX;
         j++) {
      if (strcmp(devs[j].type, "part") != 0) {
        continue;
      }
      if (strcmp(devs[j].pkname, disk->name) != 0) {
        continue;
      }
      td_tmsys_partition *part = &disk->partitions[disk->partition_count++];
      memset(part, 0, sizeof(*part));
      copy_field(part->name, sizeof(part->name), devs[j].name,
                 strlen(devs[j].name));
      copy_field(part->uuid, sizeof(part->uuid), devs[j].uuid,
                 strlen(devs[j].uuid));
      copy_field(part->mount, sizeof(part->mount), devs[j].mount,
                 strlen(devs[j].mount));
      copy_field(part->fstype, sizeof(part->fstype), devs[j].fstype,
                 strlen(devs[j].fstype));
      part->bytes = devs[j].bytes;
      part->is_swap = strstr(devs[j].mount, "[SWAP]") != NULL;
    }
  }
  return TD_OK;
}

int td_tmsys_device_path_valid(const char *path) {
  if (path == NULL || strncmp(path, "/dev/", 5) != 0 || strstr(path, "..")) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(path);
  if (n <= 5 || n >= TD_TMSYS_MOUNT_MAX) {
    return TD_ERR_INVALID;
  }
  for (const char *p = path + 5; *p != '\0'; p++) {
    if (!isalnum((unsigned char)*p) && *p != '_' && *p != '.' && *p != '/' &&
        *p != '+' && *p != '-') {
      return TD_ERR_INVALID;
    }
  }
  return TD_OK;
}

int td_tmsys_disk_action_valid(const char *action) {
  static const char *const actions[] = {
      "mount",          "unmount",  "auto-mount-partition",
      "format",         "rename",   "create-partition",
      "delete-partition", "reset-disk"};
  if (action == NULL) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); i++) {
    if (strcmp(action, actions[i]) == 0) {
      return TD_OK;
    }
  }
  return TD_ERR_INVALID;
}

int td_tmsys_disk_allowed(const td_tmsys_disks *disks, const char *device) {
  if (disks == NULL || td_tmsys_device_path_valid(device) != TD_OK) {
    return 0;
  }
  for (int i = 0; i < disks->count; i++) {
    char shown[TD_TMSYS_MOUNT_MAX];
    snprintf(shown, sizeof(shown), "/dev/%s", disks->disks[i].name);
    if (strcmp(device, shown) == 0) {
      return 1;
    }
    for (int j = 0; j < disks->disks[i].partition_count; j++) {
      snprintf(shown, sizeof(shown), "/dev/%s",
               disks->disks[i].partitions[j].name);
      if (strcmp(device, shown) == 0) {
        return 1;
      }
    }
  }
  return 0;
}

int td_tmsys_fstab_automount(const char *fstab, const char *uuid) {
  if (fstab == NULL || uuid == NULL || uuid[0] == '\0') {
    return 0;
  }
  char marker[128];
  int n = snprintf(marker, sizeof(marker), "# TMSYSTEM-AUTOMOUNT=%s", uuid);
  if (n <= 0 || (size_t)n >= sizeof(marker)) {
    return 0;
  }
  const char *p = fstab;
  while ((p = strstr(p, marker)) != NULL) {
    const char *after = p + (size_t)n;
    if (*after == '\0' || *after == '\n' || *after == '\r' || *after == ' ' ||
        *after == '\t') {
      return 1;
    }
    p = after;
  }
  return 0;
}

/* --- privileged disk action plans ------------------------------------- */

#define TD_TMSYS_TOOL_MOUNT "/usr/bin/mount"
#define TD_TMSYS_TOOL_UMOUNT "/usr/bin/umount"
#define TD_TMSYS_TOOL_UDEVADM "/usr/bin/udevadm"
#define TD_TMSYS_TOOL_PARTED "/usr/sbin/parted"
#define TD_TMSYS_TOOL_WIPEFS "/usr/sbin/wipefs"
#define TD_TMSYS_TOOL_SYSTEMCTL "/usr/bin/systemctl"
#define TD_TMSYS_TOOL_MKFS_EXT4 "/usr/sbin/mkfs.ext4"
#define TD_TMSYS_TOOL_MKFS_VFAT "/usr/sbin/mkfs.vfat"
#define TD_TMSYS_TOOL_MKFS_EXFAT "/usr/sbin/mkfs.exfat"
#define TD_TMSYS_TOOL_E2LABEL "/usr/sbin/e2label"
#define TD_TMSYS_TOOL_FATLABEL "/usr/sbin/fatlabel"
#define TD_TMSYS_TOOL_EXFATLABEL "/usr/sbin/exfatlabel"

static int plan_start(td_tmsys_plan *out, const char *tool,
                      td_tmsys_argv **cmd) {
  if (out->count >= TD_TMSYS_PLAN_MAX) {
    return TD_ERR_NOMEM;
  }
  td_tmsys_argv *c = &out->cmds[out->count];
  memset(c, 0, sizeof(*c));
  int rc = arg_push(c, tool);
  if (rc != TD_OK) {
    return rc;
  }
  out->count++;
  *cmd = c;
  return TD_OK;
}

static int plan_settle(td_tmsys_plan *out) {
  td_tmsys_argv *c = NULL;
  int rc = plan_start(out, TD_TMSYS_TOOL_UDEVADM, &c);
  if (rc == TD_OK) {
    rc = arg_push(c, "settle");
  }
  if (rc == TD_OK) {
    rc = arg_push(c, "--timeout=10");
  }
  return rc;
}

static void sanitize_label(const char *label, unsigned max_len, char *out,
                           size_t cap) {
  out[0] = '\0';
  if (label == NULL) {
    return;
  }
  const char *start = label;
  while (*start == ' ' || *start == '\t') {
    start++;
  }
  size_t n = strlen(start);
  while (n > 0 && (start[n - 1] == ' ' || start[n - 1] == '\t')) {
    n--;
  }
  size_t used = 0;
  for (size_t i = 0; i < n && used < max_len && used + 1 < cap; i++) {
    unsigned char ch = (unsigned char)start[i];
    if (isalnum(ch) || ch == '.' || ch == '_' || ch == ' ' || ch == '-') {
      out[used++] = (char)ch;
    }
  }
  out[used] = '\0';
}

static int plan_format(td_tmsys_plan *out, const char *device, const char *fs,
                       const char *label) {
  const char *tool = NULL;
  const char *base[2] = {NULL, NULL};
  int nbase = 0;
  const char *label_flag = NULL;
  unsigned max_label = 0;
  if (fs != NULL && strcmp(fs, "ext4") == 0) {
    tool = TD_TMSYS_TOOL_MKFS_EXT4;
    base[0] = "-F";
    nbase = 1;
    label_flag = "-L";
    max_label = 16;
  } else if (fs != NULL && strcmp(fs, "fat32") == 0) {
    tool = TD_TMSYS_TOOL_MKFS_VFAT;
    base[0] = "-F";
    base[1] = "32";
    nbase = 2;
    label_flag = "-n";
    max_label = 11;
  } else if (fs != NULL && strcmp(fs, "exfat") == 0) {
    tool = TD_TMSYS_TOOL_MKFS_EXFAT;
    label_flag = "-L";
    max_label = 15;
  } else {
    return TD_ERR_INVALID;
  }
  char clean[64];
  sanitize_label(label, max_label, clean, sizeof(clean));
  td_tmsys_argv *c = NULL;
  int rc = plan_start(out, tool, &c);
  for (int i = 0; rc == TD_OK && i < nbase; i++) {
    rc = arg_push(c, base[i]);
  }
  if (rc == TD_OK && clean[0] != '\0') {
    rc = arg_push(c, label_flag);
  }
  if (rc == TD_OK && clean[0] != '\0') {
    rc = arg_push(c, clean);
  }
  if (rc == TD_OK) {
    rc = arg_push(c, device);
  }
  return rc;
}

static int plan_rename(td_tmsys_plan *out, const char *device, const char *fs,
                       const char *label) {
  const char *tool = NULL;
  if (fs != NULL && (strcmp(fs, "ext2") == 0 || strcmp(fs, "ext3") == 0 ||
                     strcmp(fs, "ext4") == 0)) {
    tool = TD_TMSYS_TOOL_E2LABEL;
  } else if (fs != NULL && (strcmp(fs, "vfat") == 0 ||
                            strcmp(fs, "fat") == 0)) {
    tool = TD_TMSYS_TOOL_FATLABEL;
  } else if (fs != NULL && strcmp(fs, "exfat") == 0) {
    tool = TD_TMSYS_TOOL_EXFATLABEL;
  } else {
    return TD_ERR_INVALID;
  }
  unsigned max_label = (strcmp(tool, TD_TMSYS_TOOL_FATLABEL) == 0) ? 11 : 16;
  char clean[64];
  sanitize_label(label, max_label, clean, sizeof(clean));
  td_tmsys_argv *c = NULL;
  int rc = plan_start(out, tool, &c);
  if (rc == TD_OK) {
    rc = arg_push(c, device);
  }
  if (rc == TD_OK) {
    rc = arg_push(c, clean);
  }
  return rc;
}

int td_tmsys_disk_plan(td_tmsys_plan *out, const td_tmsys_disk_request *req) {
  if (out == NULL || req == NULL || req->action == NULL ||
      td_tmsys_disk_action_valid(req->action) != TD_OK ||
      td_tmsys_device_path_valid(req->device) != TD_OK) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  const char *action = req->action;
  int rc = TD_OK;

  if (strcmp(action, "mount") == 0) {
    if (req->fs == NULL || req->fs[0] == '\0' || req->target == NULL ||
        req->target[0] != '/') {
      return TD_ERR_INVALID;
    }
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_MOUNT, &c);
    int uid_gid = strcmp(req->fs, "vfat") == 0 ||
                  strcmp(req->fs, "fat") == 0 ||
                  strcmp(req->fs, "exfat") == 0 ||
                  strcmp(req->fs, "ntfs") == 0 ||
                  strcmp(req->fs, "ntfs3") == 0;
    char opts[128];
    if (rc == TD_OK && uid_gid) {
      int n = snprintf(opts, sizeof(opts), "uid=%u,gid=%u,umask=0022",
                       req->uid, req->gid);
      if (n < 0 || (size_t)n >= sizeof(opts)) {
        return TD_ERR_INVALID;
      }
      rc = arg_push(c, "-o");
      if (rc == TD_OK) {
        rc = arg_push(c, opts);
      }
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->device);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->target);
    }
  } else if (strcmp(action, "unmount") == 0) {
    const char *what = (req->target != NULL && req->target[0] != '\0')
                           ? req->target
                           : req->device;
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_UMOUNT, &c);
    if (rc == TD_OK) {
      rc = arg_push(c, what);
    }
  } else if (strcmp(action, "auto-mount-partition") == 0) {
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_SYSTEMCTL, &c);
    if (rc == TD_OK) {
      rc = arg_push(c, "daemon-reload");
    }
  } else if (strcmp(action, "format") == 0) {
    rc = plan_format(out, req->device, req->fs, req->label);
    if (rc == TD_OK) {
      rc = plan_settle(out);
    }
  } else if (strcmp(action, "rename") == 0) {
    rc = plan_rename(out, req->device, req->fs, req->label);
    if (rc == TD_OK) {
      rc = plan_settle(out);
    }
  } else if (strcmp(action, "delete-partition") == 0) {
    if (req->root == NULL || td_tmsys_device_path_valid(req->root) != TD_OK ||
        req->partno < 1 || req->partno > 128) {
      return TD_ERR_INVALID;
    }
    char partno[8];
    int n = snprintf(partno, sizeof(partno), "%d", req->partno);
    if (n <= 0 || (size_t)n >= sizeof(partno)) {
      return TD_ERR_INVALID;
    }
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_PARTED, &c);
    if (rc == TD_OK) {
      rc = arg_push(c, "-s");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->root);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "rm");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, partno);
    }
    if (rc == TD_OK) {
      rc = plan_settle(out);
    }
  } else if (strcmp(action, "create-partition") == 0) {
    const char *parted_fs = NULL;
    if (req->fs != NULL && strcmp(req->fs, "fat32") == 0) {
      parted_fs = "fat32";
    } else if (req->fs != NULL &&
               (strcmp(req->fs, "ext4") == 0 ||
                strcmp(req->fs, "exfat") == 0)) {
      parted_fs = "ext4";
    } else {
      return TD_ERR_INVALID;
    }
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_PARTED, &c);
    if (rc == TD_OK) {
      rc = arg_push(c, "-s");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "-a");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "optimal");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->device);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "mkpart");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "primary");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, parted_fs);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "0%");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "100%");
    }
    if (rc == TD_OK) {
      rc = plan_settle(out);
    }
    if (rc == TD_OK && req->new_device != NULL &&
        req->new_device[0] != '\0') {
      if (td_tmsys_device_path_valid(req->new_device) != TD_OK) {
        return TD_ERR_INVALID;
      }
      rc = plan_format(out, req->new_device, req->fs, req->label);
      if (rc == TD_OK) {
        rc = plan_settle(out);
      }
    }
  } else if (strcmp(action, "reset-disk") == 0) {
    td_tmsys_argv *c = NULL;
    rc = plan_start(out, TD_TMSYS_TOOL_WIPEFS, &c);
    if (rc == TD_OK) {
      rc = arg_push(c, "-a");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->device);
    }
    if (rc == TD_OK) {
      rc = plan_start(out, TD_TMSYS_TOOL_PARTED, &c);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "-s");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, req->device);
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "mklabel");
    }
    if (rc == TD_OK) {
      rc = arg_push(c, "gpt");
    }
    if (rc == TD_OK) {
      rc = plan_settle(out);
    }
  } else {
    return TD_ERR_INVALID;
  }

  if (rc != TD_OK) {
    memset(out, 0, sizeof(*out));
  }
  return rc;
}
