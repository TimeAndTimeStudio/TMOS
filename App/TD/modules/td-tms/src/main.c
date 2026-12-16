/* main.c — td-tms entry point (phase M0.5: TMS models → native C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tms.h"

static void print_args(const td_tms_argv *args) {
  printf("argv=%zu\n", args->argc);
  for (size_t i = 0; i < args->argc; i++) {
    printf("arg%zu=%s\n", i, args->argv[i]);
  }
}

static int cmd_rtmp(const char *value) {
  char out[TD_TMS_ARG_MAX];
  int rc = td_tms_rtmp_normalize(value, out, sizeof(out));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tms: invalid RTMP URL\n");
    return 3;
  }
  printf("rtmp=%s\n", out[0] != '\0' ? out : "unset");
  return 0;
}

static int cmd_vaapi(const char *device) {
  printf("valid=%d\n", td_tms_vaapi_device_valid(device));
  return td_tms_vaapi_device_valid(device) ? 0 : 3;
}

static int cmd_config(int argc, char **argv) {
  if (argc < 7) {
    return 3;
  }
  int ok = td_tms_stream_config_valid(argv[2], atoi(argv[3]), atoi(argv[4]),
                                      atoi(argv[5]), atoi(argv[6]));
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_bool(int ok) {
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_serve(const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tms: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tms_http_open((unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tms: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tms_http_run(fd);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();
  int audio = 0;

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tms %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--rtmp") == 0) {
    return cmd_rtmp(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--vaapi") == 0) {
    return cmd_vaapi(argv[2]);
  }
  if (argc >= 7 && strcmp(argv[1], "--stream-config") == 0) {
    return cmd_config(argc, argv);
  }
  if (argc >= 8 && strcmp(argv[1], "--capture-args") == 0) {
    audio = argc > 8 ? atoi(argv[8]) : 1;
    td_tms_argv args;
    int rc = td_tms_capture_args(&args, atoi(argv[2]), atoi(argv[3]),
                                 atoi(argv[4]), atoi(argv[5]), argv[6],
                                 argv[7], audio);
    if (rc != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--publisher-args") == 0) {
    audio = argc > 3 ? atoi(argv[3]) : 1;
    td_tms_argv args;
    if (td_tms_publisher_args(&args, argv[2], audio) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--recorder-args") == 0) {
    audio = argc > 3 ? atoi(argv[3]) : 1;
    td_tms_argv args;
    if (td_tms_recorder_args(&args, argv[2], audio) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--remux-args") == 0) {
    td_tms_argv args;
    if (td_tms_remux_args(&args, argv[2], argv[3]) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 5 && strcmp(argv[1], "--transcode-args") == 0) {
    td_tms_argv args;
    if (td_tms_transcode_args(&args, argv[2], argv[3], argv[4]) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--phone") == 0) {
    td_tms_phone phone;
    td_tms_phone_defaults(&phone);
    char *spec = argv[2];
    char *save = NULL;
    for (char *kv = strtok_r(spec, ",", &save); kv != NULL;
         kv = strtok_r(NULL, ",", &save)) {
      char *eq = strchr(kv, '=');
      if (eq == NULL) {
        continue;
      }
      *eq = '\0';
      const char *key = kv;
      const char *val = eq + 1;
      if (strcmp(key, "serial") == 0) {
        snprintf(phone.serial, sizeof(phone.serial), "%s", val);
      } else if (strcmp(key, "bitrate") == 0) {
        phone.bitrate = atoi(val);
      } else if (strcmp(key, "x") == 0) {
        phone.x = atoi(val);
      } else if (strcmp(key, "y") == 0) {
        phone.y = atoi(val);
      } else if (strcmp(key, "width") == 0) {
        phone.width = atoi(val);
      } else if (strcmp(key, "height") == 0) {
        phone.height = atoi(val);
      }
    }
    int rc = td_tms_phone_normalize(&phone);
    if (rc != TD_OK) {
      return 3;
    }
    printf("serial=%s\n", phone.serial);
    printf("bitrate=%d\n", phone.bitrate);
    printf("x=%d y=%d width=%d height=%d\n", phone.x, phone.y, phone.width,
           phone.height);
    return 0;
  }
  if (argc >= 8 && strcmp(argv[1], "--scrcpy-args") == 0) {
    td_tms_argv args;
    if (td_tms_scrcpy_args(&args, argv[2], argv[3], argv[4], atoi(argv[5]),
                           atoi(argv[6]), argv[7]) != TD_OK) {
      return 3;
    }
    print_args(&args);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--overlay") == 0) {
    td_tms_overlay o;
    td_tms_overlay_defaults(&o);
    char *spec = argv[2];
    char *save = NULL;
    for (char *kv = strtok_r(spec, ",", &save); kv != NULL;
         kv = strtok_r(NULL, ",", &save)) {
      char *eq = strchr(kv, '=');
      if (eq == NULL) {
        continue;
      }
      *eq = '\0';
      const char *key = kv;
      const char *val = eq + 1;
      if (strcmp(key, "name") == 0) {
        snprintf(o.name, sizeof(o.name), "%s", val);
      } else if (strcmp(key, "url") == 0) {
        snprintf(o.url, sizeof(o.url), "%s", val);
      } else if (strcmp(key, "enabled") == 0) {
        o.enabled = atoi(val);
      } else if (strcmp(key, "x") == 0) {
        o.x = atoi(val);
      } else if (strcmp(key, "y") == 0) {
        o.y = atoi(val);
      } else if (strcmp(key, "width") == 0) {
        o.width = atoi(val);
      } else if (strcmp(key, "height") == 0) {
        o.height = atoi(val);
      } else if (strcmp(key, "opacity") == 0) {
        o.opacity = atoi(val);
      } else if (strcmp(key, "crop_left") == 0) {
        o.crop_left = atof(val);
      } else if (strcmp(key, "crop_top") == 0) {
        o.crop_top = atof(val);
      } else if (strcmp(key, "crop_right") == 0) {
        o.crop_right = atof(val);
      } else if (strcmp(key, "crop_bottom") == 0) {
        o.crop_bottom = atof(val);
      }
    }
    return cmd_bool(td_tms_overlay_valid(&o));
  }
  if (argc >= 10 && strcmp(argv[1], "--recording") == 0) {
    return cmd_bool(td_tms_recording_valid(
        argv[2], atoi(argv[3]), atoi(argv[4]), atof(argv[5]), atof(argv[6]),
        atoi(argv[7]), atoi(argv[8]), atoi(argv[9])));
  }
  if (argc >= 3 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2]);
  }
  printf("td-tms %s: stub (models via --rtmp/--vaapi/--stream-config/"
         "--capture-args/--publisher-args/--recorder-args/--remux-args/"
         "--transcode-args/--phone/--scrcpy-args/--overlay/--recording; "
         "serve via --serve PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}
