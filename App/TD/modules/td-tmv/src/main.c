/* main.c — td-tmv entry point (phase M0.5: TMV models → native C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmv.h"

static int parse_spans(char *spec, td_tmv_span *spans, size_t *count) {
  *count = 0;
  char *save = NULL;
  for (char *item = strtok_r(spec, ";", &save); item != NULL;
       item = strtok_r(NULL, ";", &save)) {
    double s, i, o;
    if (sscanf(item, "%lf,%lf,%lf", &s, &i, &o) != 3) {
      return 3;
    }
    spans[(*count)++] = (td_tmv_span){s, i, o};
  }
  return 0;
}

static int cmd_size(const char *w, const char *h) {
  int ok = td_tmv_size_valid(atoi(w), atoi(h));
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_clip_end(const char *start, const char *in, const char *out) {
  double end =
      td_tmv_clip_end(atof(start), atof(in), atof(out));
  printf("end=%g\n", end);
  return 0;
}

static int cmd_duration(const char *spec) {
  td_tmv_span spans[64];
  size_t count = 0;
  char buf[4096];
  snprintf(buf, sizeof(buf), "%s", spec);
  if (parse_spans(buf, spans, &count) != 0) {
    return 3;
  }
  printf("duration=%g\n", td_tmv_duration(spans, count));
  return 0;
}

static int cmd_overlap(const char *spec) {
  td_tmv_span spans[64];
  size_t count = 0;
  char buf[4096];
  snprintf(buf, sizeof(buf), "%s", spec);
  if (parse_spans(buf, spans, &count) != 0) {
    return 3;
  }
  int ok = td_tmv_no_overlap(spans, count);
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_clip_timing(const char *in, const char *out, const char *start,
                           const char *src) {
  int ok = td_tmv_clip_timing_valid(atof(in), atof(out), atof(start),
                                    atof(src));
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_clip_attrs(int argc, char **argv) {
  if (argc < 10) {
    return 3;
  }
  int ok = td_tmv_clip_attrs_valid(
      atof(argv[2]), atof(argv[3]), atof(argv[4]), atof(argv[5]),
      atof(argv[6]), atof(argv[7]), atof(argv[8]), atof(argv[9]));
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_text_size(const char *value) {
  int ok = td_tmv_text_size_valid(atof(value));
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_freeze(const char *value) {
  printf("seconds=%g\n", td_tmv_freeze_seconds(atof(value)));
  return 0;
}

static int cmd_freeze_hold(const char *value) {
  printf("source=%g\n", td_tmv_freeze_source_time(atof(value)));
  return 0;
}

static int cmd_export_args(int argc, char **argv) {
  if (argc < 7) {
    return 3;
  }
  td_tmv_argv args;
  if (td_tmv_export_args(&args, argv[2], atof(argv[3]), atoi(argv[4]),
                         argv[5], argv[6]) != TD_OK) {
    return 3;
  }
  printf("argv=%zu\n", args.argc);
  for (size_t i = 0; i < args.argc; i++) {
    printf("arg%zu=%s\n", i, args.argv[i]);
  }
  return 0;
}

static int cmd_serve(const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmv: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tmv_http_open((unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmv: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmv_http_run(fd);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmv %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--size") == 0) {
    return cmd_size(argv[2], argv[3]);
  }
  if (argc >= 5 && strcmp(argv[1], "--clip-end") == 0) {
    return cmd_clip_end(argv[2], argv[3], argv[4]);
  }
  if (argc >= 3 && strcmp(argv[1], "--duration") == 0) {
    return cmd_duration(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--no-overlap") == 0) {
    return cmd_overlap(argv[2]);
  }
  if (argc >= 6 && strcmp(argv[1], "--clip-timing") == 0) {
    return cmd_clip_timing(argv[2], argv[3], argv[4], argv[5]);
  }
  if (argc >= 10 && strcmp(argv[1], "--clip-attrs") == 0) {
    return cmd_clip_attrs(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--text-size") == 0) {
    return cmd_text_size(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--freeze") == 0) {
    return cmd_freeze(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--freeze-hold") == 0) {
    return cmd_freeze_hold(argv[2]);
  }
  if (argc >= 7 && strcmp(argv[1], "--export-args") == 0) {
    return cmd_export_args(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2]);
  }
  printf("td-tmv %s: stub (models via --size/--clip-end/--duration/"
         "--no-overlap/--clip-timing/--clip-attrs/--text-size/--freeze/"
         "--freeze-hold/--export-args; serve via --serve PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}