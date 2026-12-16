/* td-tml.c — TML instance/Java/Modrinth/device-flow models. */
#include "td-tml.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

int td_tml_instance_id_valid(const char *id) {
  if (id == NULL) {
    return 0;
  }
  size_t n = strlen(id);
  if (n < 1 || n > 64) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = id[i];
    if (!(islower((unsigned char)c) || isdigit((unsigned char)c) ||
          c == '_' || c == '-')) {
      return 0;
    }
  }
  return islower((unsigned char)id[0]) || isdigit((unsigned char)id[0]);
}

int td_tml_instance_name(const char *name, char *out, size_t cap) {
  if (name == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  const char *p = name;
  while (*p != '\0' && isspace((unsigned char)*p)) {
    p++;
  }
  size_t n = strlen(p);
  while (n > 0 && isspace((unsigned char)p[n - 1])) {
    n--;
  }
  if (n < 1 || n > TD_TML_NAME_MAX) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)p[i];
    if (c < 0x20 || c == 0x7f) {
      return TD_ERR_INVALID;
    }
  }
  if (n >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, p, n);
  out[n] = '\0';
  return TD_OK;
}

static int memory_parts(const char *value, unsigned long long *number,
                        char *unit) {
  if (value == NULL || value[0] == '\0') {
    return 0;
  }
  size_t n = strlen(value);
  if (n < 2 || n > 10) {
    return 0;
  }
  char u = (char)toupper((unsigned char)value[n - 1]);
  if (u != 'K' && u != 'M' && u != 'G' && u != 'T') {
    return 0;
  }
  if (value[0] < '1' || value[0] > '9') {
    return 0;
  }
  unsigned long long v = 0;
  for (size_t i = 0; i < n - 1; i++) {
    if (!isdigit((unsigned char)value[i])) {
      return 0;
    }
    v = v * 10 + (unsigned long long)(value[i] - '0');
  }
  *number = v;
  *unit = u;
  return 1;
}

int td_tml_memory_parse(const char *value, unsigned long long *bytes) {
  unsigned long long number = 0;
  char unit = 0;
  if (bytes == NULL || !memory_parts(value, &number, &unit)) {
    return TD_ERR_INVALID;
  }
  unsigned long long mult = 1;
  switch (unit) {
    case 'K': mult = 1024ull; break;
    case 'M': mult = 1024ull * 1024ull; break;
    case 'G': mult = 1024ull * 1024ull * 1024ull; break;
    case 'T': mult = 1024ull * 1024ull * 1024ull * 1024ull; break;
    default: break;
  }
  *bytes = number * mult;
  return TD_OK;
}

int td_tml_memory_normalize(const char *value, char *out, size_t cap) {
  if (value == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(value);
  if (n == 0 || n >= cap) {
    return TD_ERR_INVALID;
  }
  unsigned long long bytes = 0;
  if (td_tml_memory_parse(value, &bytes) != TD_OK) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < n; i++) {
    out[i] = (char)toupper((unsigned char)value[i]);
  }
  out[n] = '\0';
  return TD_OK;
}

int td_tml_memory_pair_valid(const char *min, const char *max) {
  unsigned long long a = 0;
  unsigned long long b = 0;
  if (td_tml_memory_parse(min, &a) != TD_OK ||
      td_tml_memory_parse(max, &b) != TD_OK) {
    return 0;
  }
  return a <= b;
}

int td_tml_instance_meta_valid(const char *type, const char *loader,
                               const char *java, int port, int eula) {
  if (type == NULL || (strcmp(type, "client") != 0 &&
                       strcmp(type, "server") != 0)) {
    return 0;
  }
  if (loader == NULL || strcmp(loader, "fabric") != 0) {
    return 0;
  }
  if (java == NULL || strcmp(java, "minecraft-bundled") != 0) {
    return 0;
  }
  if (port < 1 || port > 65535) {
    return 0;
  }
  if (eula != 0 && eula != 1) {
    return 0;
  }
  return 1;
}

int td_tml_extra_args_valid(size_t count, const char *const *args) {
  if (count > TD_TML_EXTRA_ARGS_MAX || (args == NULL && count > 0)) {
    return 0;
  }
  for (size_t i = 0; i < count; i++) {
    const char *arg = args[i];
    if (arg == NULL) {
      return 0;
    }
    size_t n = strlen(arg);
    if (n == 0 || n > TD_TML_ARG_MAX) {
      return 0;
    }
    const char *p = arg;
    while (*p != '\0' && isspace((unsigned char)*p)) {
      p++;
    }
    if (*p == '\0') {
      return 0;
    }
    for (size_t k = 0; k < n; k++) {
      unsigned char c = (unsigned char)arg[k];
      if (c < 0x20 || c == 0x7f) {
        return 0;
      }
    }
  }
  return 1;
}

int td_tml_java_name_valid(const char *name) {
  if (name == NULL) {
    return 0;
  }
  size_t n = strlen(name);
  if (n < 1 || n > 64) {
    return 0;
  }
  if (!(islower((unsigned char)name[0]) || isdigit((unsigned char)name[0]))) {
    return 0;
  }
  for (size_t i = 1; i < n; i++) {
    char c = name[i];
    if (!(islower((unsigned char)c) || isdigit((unsigned char)c) ||
          c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

int td_tml_java_major(const char *name) {
  if (name == NULL || !isdigit((unsigned char)name[0])) {
    return 0;
  }
  int major = 0;
  for (const char *p = name; isdigit((unsigned char)*p); p++) {
    major = major * 10 + (*p - '0');
    if (major > 100000) {
      return 0;
    }
  }
  return major > 0 ? major : 0;
}

long td_tml_java_pick(const unsigned *majors, size_t count) {
  if (majors == NULL || count == 0) {
    return -1;
  }
  long best = 0;
  for (size_t i = 1; i < count; i++) {
    if (majors[i] > majors[best]) {
      best = (long)i;
    }
  }
  return best;
}

int td_tml_modrinth_ref_valid(const char *value) {
  if (value == NULL) {
    return 0;
  }
  size_t n = strlen(value);
  if (n < 1 || n > 100) {
    return 0;
  }
  if (!(isalnum((unsigned char)value[0]))) {
    return 0;
  }
  for (size_t i = 1; i < n; i++) {
    char c = value[i];
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

int td_tml_modrinth_search_limit_valid(int limit) {
  return limit >= 1 && limit <= TD_TML_MODRINTH_LIMIT_MAX;
}

static int hex_run(const char *value, size_t want) {
  if (value == NULL || strlen(value) != want) {
    return 0;
  }
  for (size_t i = 0; i < want; i++) {
    if (!isxdigit((unsigned char)value[i])) {
      return 0;
    }
  }
  return 1;
}

int td_tml_sha1_valid(const char *value) { return hex_run(value, 40); }
int td_tml_sha512_valid(const char *value) { return hex_run(value, 128); }

const char *td_tml_device_status_name(td_tml_device_status status) {
  switch (status) {
    case TD_TML_DEVICE_PENDING: return "pending";
    case TD_TML_DEVICE_SLOW_DOWN: return "slow_down";
    case TD_TML_DEVICE_EXPIRED: return "expired";
    case TD_TML_DEVICE_DECLINED: return "declined";
    case TD_TML_DEVICE_FAILED: return "failed";
    case TD_TML_DEVICE_SUCCESS: return "success";
    default: return "unknown";
  }
}

void td_tml_device_start(int expires_in, int interval, int *out_expires,
                         int *out_interval) {
  if (out_expires != NULL) {
    *out_expires =
        expires_in > 0 ? expires_in : TD_TML_DEVICE_DEFAULT_EXPIRES;
  }
  if (out_interval != NULL) {
    *out_interval =
        interval > 0 ? interval : TD_TML_DEVICE_DEFAULT_INTERVAL;
  }
}

td_tml_device_status td_tml_device_poll(const char *error, int *interval) {
  if (error == NULL || strcmp(error, "authorization_pending") == 0) {
    return TD_TML_DEVICE_PENDING;
  }
  if (strcmp(error, "slow_down") == 0) {
    if (interval != NULL) {
      *interval += TD_TML_DEVICE_SLOW_DOWN_STEP;
    }
    return TD_TML_DEVICE_SLOW_DOWN;
  }
  if (strcmp(error, "expired_token") == 0) {
    return TD_TML_DEVICE_EXPIRED;
  }
  if (strcmp(error, "authorization_declined") == 0) {
    return TD_TML_DEVICE_DECLINED;
  }
  return TD_TML_DEVICE_FAILED;
}

int td_tml_device_expired(long long now_ms, long long expires_at_ms) {
  return now_ms >= expires_at_ms;
}