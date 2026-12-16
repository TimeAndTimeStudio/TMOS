#define _GNU_SOURCE
#include "kms-gpu-compositor.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_display_id(const char *value, uint64_t *out) {
  if (!value || !*value || strlen(value) > 16) return -1;
  errno = 0;
  char *end = NULL;
  unsigned long long id = strtoull(value, &end, 16);
  if (errno || !end || *end || id == 0) return -1;
  *out = (uint64_t)id;
  return 0;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--version") == 0) {
    printf("TMS_KMS_GPU_PROBE_ABI=%u\n", tms_kms_gpu_compositor_abi_version());
    return 0;
  }
  const bool gpu_only = argc == 2 && strcmp(argv[1], "--gpu-only") == 0;
  if (!gpu_only && (argc != 3 || strcmp(argv[1], "--compose-once") != 0)) {
    fprintf(stderr, "usage: tms-kms-gpu-probe --gpu-only | --compose-once DISPLAY_ID\n");
    return 2;
  }
  uint64_t display_id = 0;
  if (!gpu_only && parse_display_id(argv[2], &display_id) != 0) {
    fprintf(stderr, "display ID must be 1–16 hexadecimal digits\n");
    return 2;
  }
  char error[512] = {0};
  struct tms_kms_session session = { .fd = -1 };
  struct tms_kms_capture capture;
  memset(&capture, 0, sizeof(capture));
  for (size_t i = 0; i < TMS_KMS_MAX_FDS; i++) capture.fds[i] = -1;
  struct tms_kms_gpu_compositor *compositor = NULL;
  struct tms_gpu_frame output = { .fd = -1 };
  int result = 1;

  if (!gpu_only && tms_kms_session_open(&session, display_id, error, sizeof(error)) != 0) goto done;
  if (!gpu_only && tms_kms_session_capture(&session, &capture, error, sizeof(error)) != 0) goto done;
  compositor = tms_kms_gpu_compositor_create_for_display(
      gpu_only ? 16 : capture.response.width,
      gpu_only ? 16 : capture.response.height,
      gpu_only ? 0 : display_id, error, sizeof(error));
  if (!compositor) goto done;
  if (gpu_only) {
    printf("{\"backend\":\"egl-gles-dmabuf\",\"renderNode\":\"%s\",\"abi\":%u}\n",
        tms_kms_gpu_compositor_render_node(compositor), tms_kms_gpu_compositor_abi_version());
    result = 0;
    goto done;
  }
  if (tms_kms_gpu_compositor_render(compositor, &capture, &output, error, sizeof(error)) != 0) goto done;

  printf("{\"backend\":\"drm-kms\",\"compositor\":\"egl-gles-dmabuf\",\"renderNode\":\"%s\","
         "\"width\":%u,\"height\":%u,\"planeCount\":%u,\"outputFourcc\":\"%c%c%c%c\","
         "\"pitch\":%u,\"modifier\":\"%016" PRIx64 "\",\"monotonicNs\":%" PRIu64 ",\"vulkanCopies\":%" PRIu64 "}\n",
      tms_kms_gpu_compositor_render_node(compositor), output.width, output.height,
      capture.response.plane_count, (char)(output.fourcc & 0xff), (char)((output.fourcc >> 8) & 0xff),
      (char)((output.fourcc >> 16) & 0xff), (char)((output.fourcc >> 24) & 0xff),
      output.pitch, output.modifier, output.monotonic_ns,
      tms_kms_gpu_compositor_vulkan_copies(compositor));
  result = 0;
done:
  if (result != 0) fprintf(stderr, "TMS KMS GPU probe: %s\n", error[0] ? error : "capture/composition failed");
  tms_gpu_frame_close(&output);
  tms_kms_gpu_compositor_destroy(compositor);
  tms_kms_capture_close(&capture);
  tms_kms_session_close(&session);
  return result;
}
