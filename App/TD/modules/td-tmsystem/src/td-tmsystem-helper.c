/* td-tmsystem-helper.c — privileged entry point for disk actions.
 *
 * The caller (TMSystem server) writes a line-oriented request on stdin:
 *
 *   action=mount
 *   device=/dev/sda1
 *   fs=ext4
 *   target=/var/lib/tmos/tmsystem/mounts/usb
 *   uid=1000
 *   gid=1000
 *
 * Values may contain spaces; one key per line, no blank lines, at most
 * TD_HELPER_LINES lines. Unknown keys, duplicate keys and out-of-range values
 * are rejected. The helper never trusts caller paths for the fstab or data
 * directory when it runs with privilege, and it validates the device against
 * its own `lsblk -P` inventory before building any argv.
 */
#include "td-tmsystem.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TD_HELPER_MAX_INPUT 8192
#define TD_HELPER_LINES 32
#define TD_HELPER_PATH_MAX 1024

#define TD_HELPER_FSTAB "/etc/fstab"
#define TD_HELPER_DATA_DIR "/var/lib/tmos/tmsystem/mounts"

typedef struct {
  char action[TD_TMSYS_NAME_MAX];
  char device[TD_HELPER_PATH_MAX];
  char root[TD_HELPER_PATH_MAX];
  char new_device[TD_HELPER_PATH_MAX];
  char fs[TD_TMSYS_FSTYPE_MAX];
  char label[TD_TMSYS_MODEL_MAX];
  char uuid[TD_TMSYS_NAME_MAX];
  char target[TD_HELPER_PATH_MAX];
  char tool_root[TD_HELPER_PATH_MAX];
  char fstab[TD_HELPER_PATH_MAX];
  char data_dir[TD_HELPER_PATH_MAX];
  unsigned uid;
  unsigned gid;
  int partno;
  int enabled;
  int have_uid;
  int have_gid;
  int have_part;
  int have_enabled;
  int have_tool_root;
  int have_fstab;
  int have_data_dir;
} helper_req;

static int copy_value(char *dst, size_t cap, const char *src) {
  size_t n = strlen(src);
  if (n >= cap) {
    return -1;
  }
  memcpy(dst, src, n + 1);
  return 0;
}

static int parse_uint(const char *s, unsigned long max, unsigned long *out) {
  if (s == NULL || *s == '\0') {
    return -1;
  }
  unsigned long value = 0;
  for (const char *p = s; *p != '\0'; p++) {
    if (!isdigit((unsigned char)*p)) {
      return -1;
    }
    unsigned digit = (unsigned)(*p - '0');
    if (value > (max - digit) / 10) {
      return -1;
    }
    value = value * 10 + digit;
  }
  *out = value;
  return 0;
}

static int valid_new_device(const char *whole, const char *new_device) {
  if (td_tmsys_device_path_valid(new_device) != TD_OK) {
    return 0;
  }
  size_t n = strlen(whole);
  if (strncmp(new_device, whole, n) != 0) {
    return 0;
  }
  const char *rest = new_device + n;
  if (*rest == 'p') {
    rest++;
  }
  if (*rest == '\0') {
    return 0;
  }
  for (const char *p = rest; *p != '\0'; p++) {
    if (!isdigit((unsigned char)*p)) {
      return 0;
    }
  }
  return 1;
}

static int read_request(helper_req *req, char *err, size_t errcap) {
  char input[TD_HELPER_MAX_INPUT + 1];
  size_t used = 0;
  for (;;) {
    if (used >= TD_HELPER_MAX_INPUT) {
      snprintf(err, errcap, "request too large");
      return TD_ERR_INVALID;
    }
    ssize_t r = read(STDIN_FILENO, input + used, TD_HELPER_MAX_INPUT - used);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      snprintf(err, errcap, "request read: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (r == 0) {
      break;
    }
    used += (size_t)r;
  }
  input[used] = '\0';

  memset(req, 0, sizeof(*req));
  int lines = 0;
  const char *p = input;
  while (*p != '\0') {
    const char *nl = strchr(p, '\n');
    size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
    while (len > 0 && p[len - 1] == '\r') {
      len--;
    }
    if (len == 0) {
      snprintf(err, errcap, "blank line in request");
      return TD_ERR_INVALID;
    }
    if (++lines > TD_HELPER_LINES) {
      snprintf(err, errcap, "too many request lines");
      return TD_ERR_INVALID;
    }
    const char *eq = memchr(p, '=', len);
    if (eq == NULL) {
      snprintf(err, errcap, "request line is not key=value");
      return TD_ERR_INVALID;
    }
    size_t klen = (size_t)(eq - p);
    char value[TD_HELPER_PATH_MAX];
    size_t vlen = len - klen - 1;
    if (vlen >= sizeof(value) || klen == 0) {
      snprintf(err, errcap, "request value too long");
      return TD_ERR_INVALID;
    }
    memcpy(value, eq + 1, vlen);
    value[vlen] = '\0';

    if (klen == sizeof("action") - 1 && memcmp(p, "action", klen) == 0) {
      if (req->action[0] != '\0' ||
          copy_value(req->action, sizeof(req->action), value) != 0) {
        snprintf(err, errcap, "bad action");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("fs") - 1 && memcmp(p, "fs", klen) == 0) {
      if (req->fs[0] != '\0' ||
          copy_value(req->fs, sizeof(req->fs), value) != 0) {
        snprintf(err, errcap, "bad fs");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("device") - 1 && memcmp(p, "device", klen) == 0) {
      if (req->device[0] != '\0' ||
          copy_value(req->device, sizeof(req->device), value) != 0) {
        snprintf(err, errcap, "bad device");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("root") - 1 && memcmp(p, "root", klen) == 0) {
      if (req->root[0] != '\0' ||
          copy_value(req->root, sizeof(req->root), value) != 0) {
        snprintf(err, errcap, "bad root");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("new") - 1 && memcmp(p, "new", klen) == 0) {
      if (req->new_device[0] != '\0' ||
          copy_value(req->new_device, sizeof(req->new_device), value) != 0) {
        snprintf(err, errcap, "bad new step");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("label") - 1 && memcmp(p, "label", klen) == 0) {
      if (req->label[0] != '\0' ||
          copy_value(req->label, sizeof(req->label), value) != 0) {
        snprintf(err, errcap, "bad label");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("uuid") - 1 && memcmp(p, "uuid", klen) == 0) {
      if (req->uuid[0] != '\0' ||
          copy_value(req->uuid, sizeof(req->uuid), value) != 0) {
        snprintf(err, errcap, "bad uuid");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("target") - 1 &&
               memcmp(p, "target", klen) == 0) {
      if (req->target[0] != '\0' ||
          copy_value(req->target, sizeof(req->target), value) != 0) {
        snprintf(err, errcap, "bad target");
        return TD_ERR_INVALID;
      }
    } else if (klen == sizeof("tool_root") - 1 &&
               memcmp(p, "tool_root", klen) == 0) {
      if (req->have_tool_root ||
          copy_value(req->tool_root, sizeof(req->tool_root), value) != 0) {
        snprintf(err, errcap, "bad tool_root");
        return TD_ERR_INVALID;
      }
      req->have_tool_root = 1;
    } else if (klen == sizeof("fstab") - 1 && memcmp(p, "fstab", klen) == 0) {
      if (req->have_fstab ||
          copy_value(req->fstab, sizeof(req->fstab), value) != 0) {
        snprintf(err, errcap, "bad fstab");
        return TD_ERR_INVALID;
      }
      req->have_fstab = 1;
    } else if (klen == sizeof("data_dir") - 1 &&
               memcmp(p, "data_dir", klen) == 0) {
      if (req->have_data_dir ||
          copy_value(req->data_dir, sizeof(req->data_dir), value) != 0) {
        snprintf(err, errcap, "bad data_dir");
        return TD_ERR_INVALID;
      }
      req->have_data_dir = 1;
    } else if (klen == sizeof("uid") - 1 && memcmp(p, "uid", klen) == 0) {
      unsigned long v = 0;
      if (req->have_uid || parse_uint(value, 0x7fffffffUL, &v) != 0) {
        snprintf(err, errcap, "bad uid");
        return TD_ERR_INVALID;
      }
      req->uid = (unsigned)v;
      req->have_uid = 1;
    } else if (klen == sizeof("gid") - 1 && memcmp(p, "gid", klen) == 0) {
      unsigned long v = 0;
      if (req->have_gid || parse_uint(value, 0x7fffffffUL, &v) != 0) {
        snprintf(err, errcap, "bad gid");
        return TD_ERR_INVALID;
      }
      req->gid = (unsigned)v;
      req->have_gid = 1;
    } else if (klen == sizeof("part") - 1 && memcmp(p, "part", klen) == 0) {
      unsigned long v = 0;
      if (req->have_part || parse_uint(value, 128, &v) != 0 || v < 1) {
        snprintf(err, errcap, "bad part");
        return TD_ERR_INVALID;
      }
      req->partno = (int)v;
      req->have_part = 1;
    } else if (klen == sizeof("enabled") - 1 &&
               memcmp(p, "enabled", klen) == 0) {
      if (req->have_enabled ||
          (strcmp(value, "0") != 0 && strcmp(value, "1") != 0)) {
        snprintf(err, errcap, "bad enabled");
        return TD_ERR_INVALID;
      }
      req->enabled = strcmp(value, "1") == 0;
      req->have_enabled = 1;
    } else {
      snprintf(err, errcap, "unknown request key");
      return TD_ERR_INVALID;
    }

    if (nl == NULL) {
      break;
    }
    p = nl + 1;
  }
  if (req->action[0] == '\0' || req->device[0] == '\0') {
    snprintf(err, errcap, "action and device are required");
    return TD_ERR_INVALID;
  }
  if (req->have_uid != req->have_gid) {
    snprintf(err, errcap, "uid and gid must be supplied together");
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

static int check_inventory(const helper_req *req, char *err, size_t errcap) {
  const char *tool_root = req->have_tool_root ? req->tool_root : NULL;
  char *text = NULL;
  size_t len = 0;
  int rc = td_tmsys_lsblk_capture(tool_root, &text, &len, err, errcap);
  if (rc != TD_OK) {
    return rc;
  }
  td_tmsys_disks disks;
  rc = td_tmsys_disks_parse(text, &disks);
  free(text);
  if (rc != TD_OK) {
    snprintf(err, errcap, "cannot parse lsblk inventory");
    return TD_ERR_INVALID;
  }
  if (td_tmsys_disk_allowed(&disks, req->device) != 1) {
    snprintf(err, errcap, "device is not a usable disk");
    return TD_ERR_INVALID;
  }
  if (req->root[0] != '\0' &&
      td_tmsys_disk_allowed(&disks, req->root) != 1) {
    snprintf(err, errcap, "root disk is not a usable disk");
    return TD_ERR_INVALID;
  }
  if (req->new_device[0] != '\0' &&
      !valid_new_device(req->device, req->new_device)) {
    snprintf(err, errcap, "new device is not a partition of the target");
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_tmsys_helper_run(void) {
  char err[256];
  err[0] = '\0';
  helper_req req;
  if (read_request(&req, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: %s\n", err);
    return 3;
  }

  int sudo_mode =
      geteuid() == 0 && (getuid() != 0 || getenv("SUDO_UID") != NULL);
  const char *tool_root = req.have_tool_root ? req.tool_root : "";
  if (td_tmsys_helper_allowed((int)getuid(), (int)geteuid(), sudo_mode,
                              tool_root) != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: invocation mode not allowed\n");
    return 3;
  }
  int privileged = geteuid() == 0 && !req.have_tool_root;

  if (privileged) {
    if (req.have_tool_root || req.have_fstab || req.have_data_dir) {
      fprintf(stderr, "td-tmsystem-helper: path overrides are not allowed\n");
      return 3;
    }
    if (!req.have_uid) {
      fprintf(stderr, "td-tmsystem-helper: uid= and gid= are required\n");
      return 3;
    }
    if (sudo_mode) {
      /* A user drives this request through sudo/setuid, so the uid/gid are
       * pinned to sudo's record of the caller and cannot be spoofed. */
      unsigned long caller_uid = 0;
      unsigned long caller_gid = 0;
      const char *suid = getenv("SUDO_UID");
      const char *sgid = getenv("SUDO_GID");
      if (suid == NULL || sgid == NULL ||
          parse_uint(suid, 0x7fffffffUL, &caller_uid) != 0 ||
          parse_uint(sgid, 0x7fffffffUL, &caller_gid) != 0) {
        fprintf(stderr, "td-tmsystem-helper: cannot identify the caller\n");
        return 3;
      }
      if (req.uid != (unsigned)caller_uid ||
          req.gid != (unsigned)caller_gid) {
        fprintf(stderr,
                "td-tmsystem-helper: uid/gid do not match the caller\n");
        return 3;
      }
    }
    if (copy_value(req.fstab, sizeof(req.fstab), TD_HELPER_FSTAB) != 0 ||
        copy_value(req.data_dir, sizeof(req.data_dir), TD_HELPER_DATA_DIR) !=
            0) {
      fprintf(stderr, "td-tmsystem-helper: fixed paths are too long\n");
      return 3;
    }
    req.have_fstab = 1;
    req.have_data_dir = 1;
  } else {
    /* Self-test path: fake tools only, but the request must still be sane. */
    if (!req.have_uid) {
      req.uid = (unsigned)getuid();
      req.gid = (unsigned)getgid();
      req.have_uid = 1;
      req.have_gid = 1;
    }
    if (strcmp(req.action, "auto-mount-partition") == 0) {
      if (!req.have_fstab) {
        fprintf(stderr, "td-tmsystem-helper: self-test needs fstab=\n");
        return 3;
      }
      if (!req.have_data_dir) {
        fprintf(stderr, "td-tmsystem-helper: self-test needs data_dir=\n");
        return 3;
      }
    }
  }

  if (check_inventory(&req, err, sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: %s\n", err);
    return 3;
  }

  td_tmsys_disk_request plan_req;
  memset(&plan_req, 0, sizeof(plan_req));
  plan_req.action = req.action;
  plan_req.device = req.device;
  plan_req.root = req.root[0] != '\0' ? req.root : NULL;
  plan_req.new_device = req.new_device[0] != '\0' ? req.new_device : NULL;
  plan_req.fs = req.fs[0] != '\0' ? req.fs : NULL;
  plan_req.label = req.label[0] != '\0' ? req.label : NULL;
  plan_req.uuid = req.uuid[0] != '\0' ? req.uuid : NULL;
  plan_req.target = req.target[0] != '\0' ? req.target : NULL;
  plan_req.uid = req.uid;
  plan_req.gid = req.gid;
  plan_req.partno = req.partno;
  plan_req.enabled = req.enabled;

  if (strcmp(req.action, "auto-mount-partition") == 0) {
    if (req.uuid[0] == '\0') {
      fprintf(stderr, "td-tmsystem-helper: auto-mount needs uuid=\n");
      return 3;
    }
    if (td_tmsys_fstab_update(req.fstab, req.data_dir, req.uuid, req.fs,
                              req.target, req.uid, req.gid, req.enabled, err,
                              sizeof(err)) != TD_OK) {
      fprintf(stderr, "td-tmsystem-helper: fstab: %s\n", err);
      return 3;
    }
    printf("fstab=%s\n", req.enabled ? "enabled" : "disabled");
  }

  td_tmsys_plan plan;
  if (td_tmsys_disk_plan(&plan, &plan_req) != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: invalid disk plan\n");
    return 3;
  }
  if (td_tmsys_plan_tools_valid(&plan) != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: plan contains an unknown tool\n");
    return 3;
  }

  static char *const envp[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                               "LC_ALL=C", "LANG=C", "HOME=/", NULL};
  printf("ok=1\naction=%s\ncmds=%zu\n", req.action, plan.count);
  int rc = td_tmsys_disk_execute_safe(
      &plan, req.have_tool_root ? req.tool_root : NULL, envp, err,
      sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmsystem-helper: exec: %s\n", err);
    return 4;
  }
  printf("exec=ok\n");
  return 0;
}
