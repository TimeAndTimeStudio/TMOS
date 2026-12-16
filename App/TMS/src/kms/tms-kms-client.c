#define _GNU_SOURCE
#include "client.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int list_displays(void) {
  struct tms_kms_display displays[TMS_KMS_MAX_DISPLAYS]; size_t count = 0; char error[256] = {0};
  if (tms_kms_list_displays(displays, TMS_KMS_MAX_DISPLAYS, &count, error, sizeof(error)) != 0) {
    fprintf(stderr, "TMS KMS broker: %s\n", error[0] ? error : "display list failed"); return 3;
  }
  puts("{\"backend\":\"drm-kms\",\"displays\":[");
  for (size_t i = 0; i < count; i++) {
    const struct tms_kms_display *d = &displays[i];
    /* Connector names are produced from DRM's fixed connector type names. */
    printf("%s{\"id\":\"%016" PRIx64 "\",\"connector\":\"%s\",\"width\":%u,\"height\":%u,\"refreshMilliHz\":%u}",
        i ? "," : "", d->id, d->connector, d->width, d->height, d->refresh_millihz);
  }
  puts("]}"); return 0;
}

static int parse_display_id(const char *value, uint64_t *out) {
  if (!value || !*value || strlen(value) > 16) return -1;
  errno = 0; char *end = NULL; unsigned long long id = strtoull(value, &end, 16);
  if (errno || !end || *end || id == 0) return -1;
  *out = (uint64_t)id; return 0;
}

static int capture_display(const char *value) {
  uint64_t id = 0;
  if (parse_display_id(value, &id) != 0) { fprintf(stderr, "display ID must be 1–16 hexadecimal digits\n"); return 2; }
  struct tms_kms_capture capture; char error[256] = {0};
  if (tms_kms_capture_display(id, &capture, error, sizeof(error)) != 0) {
    fprintf(stderr, "TMS KMS capture: %s\n", error[0] ? error : "capture failed"); return 3;
  }
  const struct tms_kms_response *r = &capture.response;
  printf("{\"backend\":\"drm-kms\",\"protocol\":%u,\"displayId\":\"%016" PRIx64
         "\",\"width\":%u,\"height\":%u,\"refreshMilliHz\":%u,\"crtcSequence\":%" PRIu64
         ",\"monotonicNs\":%" PRIu64 ",\"planeCount\":%u,\"dmaBufCount\":%zu,\"planes\":[",
      r->version, id, r->width, r->height, r->refresh_millihz, r->crtc_sequence,
      r->monotonic_ns, r->plane_count, capture.fd_count);
  for (uint32_t i = 0; i < r->plane_count; i++) {
    const struct tms_kms_plane *p = &capture.planes[i];
    printf("%s{\"id\":%u,\"type\":%u,\"fourcc\":\"%c%c%c%c\",\"width\":%u,\"height\":%u,\"modifier\":\"%016" PRIx64
           "\",\"rotation\":%u,\"zpos\":%" PRId64 ",\"fdCount\":%u}",
        i ? "," : "", p->plane_id, p->plane_type,
        (char)(p->format & 0xff), (char)((p->format >> 8) & 0xff),
        (char)((p->format >> 16) & 0xff), (char)((p->format >> 24) & 0xff),
        p->width, p->height, (((uint64_t)p->modifier_hi << 32) | p->modifier_lo),
        p->rotation, p->zpos, p->fd_count);
  }
  puts("]}"); tms_kms_capture_close(&capture); return 0;
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--version")) { puts("TMS_KMS_CLIENT_PROTOCOL=1"); return 0; }
  if (argc == 2 && !strcmp(argv[1], "--list")) return list_displays();
  if (argc == 3 && !strcmp(argv[1], "--capture")) return capture_display(argv[2]);
  fprintf(stderr, "usage: tms-kms-client --list|--version|--capture DISPLAY_ID\n"); return 2;
}
