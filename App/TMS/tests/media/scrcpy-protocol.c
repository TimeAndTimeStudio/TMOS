#include "../../src/media/scrcpy-protocol.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct observed { unsigned count; };

static int on_event(void *context, const struct tms_scrcpy_event *event) {
  struct observed *seen = context;
  switch (++seen->count) {
    case 1:
      assert(event->type == TMS_SCRCPY_DEVICE);
      assert(strcmp(event->device_name, "Pixel 9") == 0);
      break;
    case 2:
      assert(event->type == TMS_SCRCPY_SESSION && event->codec_id == 0x68323634u);
      assert(event->width == 1080 && event->height == 2400 && !event->resized);
      break;
    case 3:
      assert(event->type == TMS_SCRCPY_PACKET && event->config && !event->pts_valid);
      assert(event->size == 2 && event->data[0] == 1 && event->data[1] == 2);
      break;
    case 4:
      assert(event->type == TMS_SCRCPY_PACKET && event->keyframe && event->pts_valid);
      assert(event->pts_us == 123456789u && event->width == 1080 && event->height == 2400);
      assert(event->size == 3 && event->data[0] == 3 && event->data[2] == 5);
      break;
    case 5:
      assert(event->type == TMS_SCRCPY_SESSION && event->resized);
      assert(event->width == 2400 && event->height == 1080);
      break;
    default:
      assert(!"unexpected scrcpy parser event");
  }
  return 0;
}

static size_t put_u32(uint8_t *out, uint32_t value) {
  out[0] = (uint8_t)(value >> 24); out[1] = (uint8_t)(value >> 16);
  out[2] = (uint8_t)(value >> 8); out[3] = (uint8_t)value;
  return 4;
}

static size_t put_u64(uint8_t *out, uint64_t value) {
  put_u32(out, (uint32_t)(value >> 32)); put_u32(out + 4, (uint32_t)value);
  return 8;
}

static size_t put_packet(uint8_t *out, uint64_t flags, const uint8_t *data,
                         uint32_t size) {
  put_u64(out, flags); put_u32(out + 8, size);
  memcpy(out + 12, data, size);
  return 12 + size;
}

int main(void) {
  uint8_t stream[256] = {0}; size_t n = 0;
  stream[n++] = 0; /* ADB forward-tunnel dummy byte. */
  memcpy(stream + n, "Pixel 9", 7); n += 64;
  n += put_u32(stream + n, 0x68323634u);
  n += put_u32(stream + n, 0x80000000u); /* Initial session header. */
  n += put_u32(stream + n, 1080); n += put_u32(stream + n, 2400);
  const uint8_t config[] = {1, 2}, keyframe[] = {3, 4, 5};
  n += put_packet(stream + n, 1ull << 62, config, sizeof(config));
  n += put_packet(stream + n, (1ull << 61) | 123456789u, keyframe, sizeof(keyframe));
  n += put_u32(stream + n, 0x80000001u); /* Rotated session. */
  n += put_u32(stream + n, 2400); n += put_u32(stream + n, 1080);

  char error[160] = {0}; struct observed seen = {0};
  struct tms_scrcpy_parser *parser = tms_scrcpy_parser_create(on_event, &seen, error, sizeof(error));
  assert(parser && error[0] == '\0');
  for (size_t i = 0; i < n; i += 7) {
    const size_t amount = n - i < 7 ? n - i : 7;
    assert(tms_scrcpy_parser_feed(parser, stream + i, amount, error, sizeof(error)) == 0);
  }
  assert(seen.count == 5);
  tms_scrcpy_parser_destroy(parser);

  parser = tms_scrcpy_parser_create(on_event, &seen, error, sizeof(error));
  const uint8_t invalid = 1;
  assert(parser && tms_scrcpy_parser_feed(parser, &invalid, 1, error, sizeof(error)) == -1);
  assert(strstr(error, "handshake"));
  tms_scrcpy_parser_destroy(parser);
  puts("scrcpy native protocol fixture passed");
  return 0;
}
