/* main.c — td-tml entry point (phase M0.5: TML models → native C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tml.h"

static int cmd_bool(int ok) {
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_serve(const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tml: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tml_http_open((unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tml: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tml_http_run(fd);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tml %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--instance-id") == 0) {
    return cmd_bool(td_tml_instance_id_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--instance-name") == 0) {
    char out[TD_TML_NAME_MAX + 1];
    if (td_tml_instance_name(argv[2], out, sizeof(out)) != TD_OK) {
      return 3;
    }
    printf("name=%s\n", out);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--memory") == 0) {
    unsigned long long bytes = 0;
    char upper[32];
    if (td_tml_memory_parse(argv[2], &bytes) != TD_OK ||
        td_tml_memory_normalize(argv[2], upper, sizeof(upper)) != TD_OK) {
      return 3;
    }
    printf("bytes=%llu\n", bytes);
    printf("upper=%s\n", upper);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--memory-pair") == 0) {
    return cmd_bool(td_tml_memory_pair_valid(argv[2], argv[3]));
  }
  if (argc >= 7 && strcmp(argv[1], "--instance-meta") == 0) {
    return cmd_bool(td_tml_instance_meta_valid(argv[2], argv[3], argv[4],
                                               atoi(argv[5]), atoi(argv[6])));
  }
  if (argc >= 3 && strcmp(argv[1], "--extra-args") == 0) {
    size_t count = (size_t)strtoul(argv[2], NULL, 10);
    if (argc - 3 != (int)count) {
      return 3;
    }
    return cmd_bool(
        td_tml_extra_args_valid(count, (const char *const *)(argv + 3)));
  }
  if (argc >= 3 && strcmp(argv[1], "--java-name") == 0) {
    return cmd_bool(td_tml_java_name_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--java-major") == 0) {
    printf("major=%d\n", td_tml_java_major(argv[2]));
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--java-pick") == 0) {
    unsigned majors[64];
    size_t count = 0;
    char *spec = argv[2];
    char *save = NULL;
    for (char *tok = strtok_r(spec, ",", &save); tok != NULL && count < 64;
         tok = strtok_r(NULL, ",", &save)) {
      majors[count++] = (unsigned)strtoul(tok, NULL, 10);
    }
    long index = td_tml_java_pick(majors, count);
    printf("index=%ld\n", index);
    return index >= 0 ? 0 : 3;
  }
  if (argc >= 3 && strcmp(argv[1], "--modrinth-ref") == 0) {
    return cmd_bool(td_tml_modrinth_ref_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--search-limit") == 0) {
    return cmd_bool(td_tml_modrinth_search_limit_valid(atoi(argv[2])));
  }
  if (argc >= 3 && strcmp(argv[1], "--sha1") == 0) {
    return cmd_bool(td_tml_sha1_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--sha512") == 0) {
    return cmd_bool(td_tml_sha512_valid(argv[2]));
  }
  if (argc >= 4 && strcmp(argv[1], "--device-start") == 0) {
    int expires = 0;
    int interval = 0;
    td_tml_device_start(atoi(argv[2]), atoi(argv[3]), &expires, &interval);
    printf("expires=%d\n", expires);
    printf("interval=%d\n", interval);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--device-poll") == 0) {
    int interval = atoi(argv[3]);
    const char *error = strcmp(argv[2], "-") == 0 ? NULL : argv[2];
    td_tml_device_status status = td_tml_device_poll(error, &interval);
    printf("status=%s\n", td_tml_device_status_name(status));
    printf("interval=%d\n", interval);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--device-expired") == 0) {
    return cmd_bool(td_tml_device_expired(atoll(argv[2]), atoll(argv[3])));
  }
  if (argc >= 3 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2]);
  }
  printf("td-tml %s: stub (models via --instance-id/--instance-name/--memory/"
         "--memory-pair/--instance-meta/--extra-args/--java-name/"
         "--java-major/--java-pick/--modrinth-ref/--search-limit/--sha1/"
         "--sha512/--device-*; serve via --serve PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}
