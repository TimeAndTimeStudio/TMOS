#include "scrcpy-protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum parser_state { READ_DUMMY, READ_DEVICE, READ_CODEC, READ_SESSION, READ_PACKET_HEADER, READ_PACKET_DATA };

struct tms_scrcpy_parser {
  tms_scrcpy_event_fn callback;
  void *context;
  enum parser_state state;
  uint8_t header[12];
  size_t header_used;
  uint8_t device[64];
  size_t device_used;
  uint8_t *packet;
  uint32_t packet_size;
  size_t packet_used;
  uint32_t codec_id;
  uint32_t width, height;
};

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message);
}

static uint32_t read_u32be(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t read_u64be(const uint8_t *p) {
  return ((uint64_t)read_u32be(p) << 32) | read_u32be(p + 4);
}

static int emit(struct tms_scrcpy_parser *parser,
                const struct tms_scrcpy_event *event, char *error,
                size_t error_size) {
  if (parser->callback(parser->context, event) == 0) return 0;
  set_error(error, error_size, "scrcpy event callback rejected a packet");
  return -1;
}

struct tms_scrcpy_parser *tms_scrcpy_parser_create(
    tms_scrcpy_event_fn callback, void *context, char *error,
    size_t error_size) {
  if (!callback) {
    set_error(error, error_size, "scrcpy parser callback is required");
    return NULL;
  }
  struct tms_scrcpy_parser *parser = calloc(1, sizeof(*parser));
  if (!parser) {
    set_error(error, error_size, "out of memory creating scrcpy parser");
    return NULL;
  }
  parser->callback = callback;
  parser->context = context;
  parser->state = READ_DUMMY;
  return parser;
}

void tms_scrcpy_parser_destroy(struct tms_scrcpy_parser *parser) {
  if (!parser) return;
  free(parser->packet);
  free(parser);
}

int tms_scrcpy_parser_feed(struct tms_scrcpy_parser *parser,
                           const uint8_t *data, size_t size,
                           char *error, size_t error_size) {
  if (!parser || (!data && size)) {
    set_error(error, error_size, "invalid scrcpy parser input");
    return -1;
  }
  while (size) {
    if (parser->state == READ_DUMMY) {
      if (*data++ != 0) {
        set_error(error, error_size, "invalid scrcpy forward-tunnel handshake");
        return -1;
      }
      size--;
      parser->state = READ_DEVICE;
      continue;
    }
    if (parser->state == READ_DEVICE) {
      size_t amount = sizeof(parser->device) - parser->device_used;
      if (amount > size) amount = size;
      memcpy(parser->device + parser->device_used, data, amount);
      parser->device_used += amount; data += amount; size -= amount;
      if (parser->device_used < sizeof(parser->device)) continue;
      struct tms_scrcpy_event event = {.type = TMS_SCRCPY_DEVICE};
      memcpy(event.device_name, parser->device, sizeof(event.device_name));
      event.device_name[sizeof(event.device_name) - 1] = '\0';
      if (emit(parser, &event, error, error_size) != 0) return -1;
      parser->state = READ_CODEC;
      continue;
    }
    if (parser->state == READ_CODEC) {
      size_t amount = 4 - parser->header_used;
      if (amount > size) amount = size;
      memcpy(parser->header + parser->header_used, data, amount);
      parser->header_used += amount; data += amount; size -= amount;
      if (parser->header_used < 4) continue;
      parser->codec_id = read_u32be(parser->header);
      parser->header_used = 0;
      if (parser->codec_id != 0x68323634u && parser->codec_id != 0x68323635u &&
          parser->codec_id != 0x00617631u) {
        set_error(error, error_size, "unsupported scrcpy video codec");
        return -1;
      }
      parser->state = READ_SESSION;
      continue;
    }
    if (parser->state == READ_SESSION || parser->state == READ_PACKET_HEADER) {
      size_t amount = sizeof(parser->header) - parser->header_used;
      if (amount > size) amount = size;
      memcpy(parser->header + parser->header_used, data, amount);
      parser->header_used += amount; data += amount; size -= amount;
      if (parser->header_used < sizeof(parser->header)) continue;
      const uint64_t flags = read_u64be(parser->header);
      if (parser->state == READ_SESSION || (flags & (1ull << 63))) {
        if (!(flags & (1ull << 63))) {
          set_error(error, error_size, "expected a scrcpy video session header");
          return -1;
        }
        parser->width = read_u32be(parser->header + 4);
        parser->height = read_u32be(parser->header + 8);
        if (!parser->width || !parser->height || parser->width > 16384 ||
            parser->height > 16384) {
          set_error(error, error_size, "invalid scrcpy video dimensions");
          return -1;
        }
        struct tms_scrcpy_event event = {
            .type = TMS_SCRCPY_SESSION,
            .codec_id = parser->codec_id,
            .width = parser->width,
            .height = parser->height,
            .resized = (parser->header[3] & 1u) != 0,
        };
        parser->header_used = 0;
        parser->state = READ_PACKET_HEADER;
        if (emit(parser, &event, error, error_size) != 0) return -1;
        continue;
      }
      parser->packet_size = read_u32be(parser->header + 8);
      if (!parser->packet_size || parser->packet_size > TMS_SCRCPY_MAX_PACKET_SIZE) {
        set_error(error, error_size, "invalid or oversized scrcpy packet");
        return -1;
      }
      parser->packet = malloc(parser->packet_size);
      if (!parser->packet) {
        set_error(error, error_size, "out of memory for scrcpy video packet");
        return -1;
      }
      parser->packet_used = 0;
      parser->state = READ_PACKET_DATA;
      continue;
    }
    if (parser->state == READ_PACKET_DATA) {
      size_t amount = parser->packet_size - parser->packet_used;
      if (amount > size) amount = size;
      memcpy(parser->packet + parser->packet_used, data, amount);
      parser->packet_used += amount; data += amount; size -= amount;
      if (parser->packet_used < parser->packet_size) continue;
      const uint64_t flags = read_u64be(parser->header);
      struct tms_scrcpy_event event = {
          .type = TMS_SCRCPY_PACKET,
          .codec_id = parser->codec_id,
          .width = parser->width,
          .height = parser->height,
          .pts_us = flags & ((1ull << 61) - 1),
          .data = parser->packet,
          .size = parser->packet_size,
          .pts_valid = (flags & (1ull << 62)) == 0,
          .keyframe = (flags & (1ull << 61)) != 0,
          .config = (flags & (1ull << 62)) != 0,
      };
      parser->state = READ_PACKET_HEADER;
      parser->header_used = 0;
      if (emit(parser, &event, error, error_size) != 0) return -1;
      free(parser->packet);
      parser->packet = NULL;
      parser->packet_size = parser->packet_used = 0;
    }
  }
  return 0;
}
