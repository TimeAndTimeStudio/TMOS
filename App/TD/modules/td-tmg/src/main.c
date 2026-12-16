/* main.c — td-tmg entry point (phase M0.5: TMG models → native C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmg.h"

static int cmd_bool(int ok) {
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static void print_args(const td_tmg_argv *args) {
  printf("argv=%zu\n", args->argc);
  for (size_t i = 0; i < args->argc; i++) {
    printf("arg%zu=%s\n", i, args->argv[i]);
  }
}

static int cmd_build_run(const char *project_path) {
  td_tmg_build_result result;
  char err[256];
  int rc = td_tmg_build_run(project_path, &result, err, sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmg: build: %s\n", err);
    td_tmg_build_result_free(&result);
    return rc == TD_ERR_NOTFOUND ? 4 : 3;
  }
  printf("cli=%s\n", result.cli);
  printf("success=%d\n", result.success);
  printf("exit=%d\n", result.exit_code);
  printf("stdout-bytes=%zu\n", result.stdout_total);
  printf("stderr-bytes=%zu\n", result.stderr_total);
  printf("stdout-truncated=%d\n",
         result.stdout_total > result.stdout_len);
  printf("stderr-truncated=%d\n",
         result.stderr_total > result.stderr_len);
  printf("stdout-begin\n");
  fwrite(result.stdout_text, 1, result.stdout_len, stdout);
  printf("stdout-end\n");
  printf("stderr-begin\n");
  fwrite(result.stderr_text, 1, result.stderr_len, stdout);
  printf("stderr-end\n");
  int success = result.success;
  td_tmg_build_result_free(&result);
  return success ? 0 : 5;
}

static int cmd_serve(const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmg: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tmg_http_open((unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmg: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmg_http_run(fd);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmg %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--resolve-safe") == 0) {
    char out[4096];
    if (td_tmg_resolve_safe(argv[2], argv[3], out, sizeof(out)) != TD_OK) {
      return 3;
    }
    printf("path=%s\n", out);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--rename-name") == 0) {
    return cmd_bool(td_tmg_rename_name_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--project-name") == 0) {
    char out[1024];
    if (td_tmg_project_name(argv[2], out, sizeof(out)) != TD_OK) {
      return 3;
    }
    printf("name=%s\n", out);
    return 0;
  }
  if (argc >= 5 && strcmp(argv[1], "--project-root") == 0) {
    return cmd_bool(td_tmg_is_project_root(atoi(argv[2]), atoi(argv[3]),
                                           atoi(argv[4])));
  }
  if (argc >= 4 && strcmp(argv[1], "--tme-path") == 0) {
    char out[1024];
    if (td_tmg_tme_path(argv[2], atoi(argv[3]), out, sizeof(out)) != TD_OK) {
      return 3;
    }
    printf("path=%s\n", out);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--build-output") == 0) {
    char out[1024];
    if (td_tmg_build_output(argv[2], atoi(argv[3]), out, sizeof(out)) !=
        TD_OK) {
      return 3;
    }
    printf("path=%s\n", out);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--build-args") == 0) {
    td_tmg_argv args;
    if (td_tmg_build_args(&args, argv[2]) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--run-args") == 0) {
    td_tmg_argv args;
    if (td_tmg_run_args(&args, argv[2]) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--tsl-args") == 0) {
    td_tmg_argv args;
    const char *output = argc > 4 ? argv[4] : NULL;
    if (td_tmg_tsl_args(&args, argv[2], argv[3], output) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--tool") == 0) {
    return cmd_bool(td_tmg_tool_valid(argv[2]));
  }
  if (argc >= 3 && strcmp(argv[1], "--tme-find") == 0) {
    char out[TD_TMG_CLI_MAX];
    int rc = td_tmg_find_tme_cli(argv[2], out, sizeof(out));
    if (rc != TD_OK) {
      fprintf(stderr, "td-tmg: tme: %s\n",
              rc == TD_ERR_NOTFOUND ? "TME CLI not found"
                                    : "invalid project path");
      return rc == TD_ERR_NOTFOUND ? 4 : 3;
    }
    printf("cli=%s\n", out);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--build-run") == 0) {
    return cmd_build_run(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2]);
  }
  printf("td-tmg %s: stub (models via --resolve-safe/--rename-name/"
         "--project-name/--project-root/--tme-path/--build-output/"
         "--build-args/--run-args/--tsl-args/--tool/--tme-find/--build-run; "
         "serve via --serve PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}
