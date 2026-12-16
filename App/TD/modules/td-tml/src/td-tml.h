/* td-tml.h — TML (Minecraft launcher) native core models. */
#ifndef TD_TML_H
#define TD_TML_H

#include <stddef.h>

#include "td-error.h"

#define TD_TML_NAME_MAX 80
#define TD_TML_EXTRA_ARGS_MAX 64
#define TD_TML_ARG_MAX 512
#define TD_TML_DEFAULT_PORT 25565
#define TD_TML_MODRINTH_LIMIT_MAX 100
#define TD_TML_DEVICE_DEFAULT_EXPIRES 900
#define TD_TML_DEVICE_DEFAULT_INTERVAL 5
#define TD_TML_DEVICE_SLOW_DOWN_STEP 5

/* Instances. */
int td_tml_instance_id_valid(const char *id);
int td_tml_instance_name(const char *name, char *out, size_t cap);

/* Memory: "[1-9][0-9]{0,8}[KMGT]" (case-insensitive) -> bytes + canonical. */
int td_tml_memory_parse(const char *value, unsigned long long *bytes);
int td_tml_memory_normalize(const char *value, char *out, size_t cap);
int td_tml_memory_pair_valid(const char *min, const char *max);

/* Instance metadata: type client|server, loader fabric, java
 * minecraft-bundled, port 1..65535, boolean eula. */
int td_tml_instance_meta_valid(const char *type, const char *loader,
                               const char *java, int port, int eula);

/* Extra args: count <= 64 and each non-empty/trimmed, <=512 bytes, no
 * control characters. */
int td_tml_extra_args_valid(size_t count, const char *const *args);

/* Java runtimes. */
int td_tml_java_name_valid(const char *name);
int td_tml_java_major(const char *name);
/* Index of the highest version major (>=0), or -1 for an empty list. */
long td_tml_java_pick(const unsigned *majors, size_t count);

/* Modrinth. */
int td_tml_modrinth_ref_valid(const char *value);
int td_tml_modrinth_search_limit_valid(int limit);
int td_tml_sha1_valid(const char *value);
int td_tml_sha512_valid(const char *value);

/* Microsoft device-code flow. */
typedef enum {
  TD_TML_DEVICE_PENDING = 0,
  TD_TML_DEVICE_SLOW_DOWN,
  TD_TML_DEVICE_EXPIRED,
  TD_TML_DEVICE_DECLINED,
  TD_TML_DEVICE_FAILED,
  TD_TML_DEVICE_SUCCESS
} td_tml_device_status;

const char *td_tml_device_status_name(td_tml_device_status status);

/* Normalize startDeviceLogin values: expires_in > 0 else 900, interval > 0
 * else 5. */
void td_tml_device_start(int expires_in, int interval, int *out_expires,
                         int *out_interval);
/* Poll result handling: NULL/authorization_pending -> pending,
 * slow_down -> interval += 5 and slow_down, expired_token -> expired,
 * authorization_declined -> declined, anything else -> failed. */
td_tml_device_status td_tml_device_poll(const char *error, int *interval);
int td_tml_device_expired(long long now_ms, long long expires_at_ms);

/* Loopback JSON API for the native launcher UI. It exposes the validation rules
 * and the device-code state machine only: this image has no JDK, downloader or
 * token exchange, so there is no install/auth route that could pretend to work.
 * Returns the listening fd, or -1; `*bound` receives the ephemeral port. */
int td_tml_http_open(unsigned port, unsigned *bound);
/* Serve until SIGINT/SIGTERM. */
int td_tml_http_run(int listen_fd);

#endif /* TD_TML_H */