#ifndef TMS_SCRCPY_PROTOCOL_H
#define TMS_SCRCPY_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TMS_SCRCPY_MAX_PACKET_SIZE (64u * 1024u * 1024u)

enum tms_scrcpy_event_type {
  TMS_SCRCPY_DEVICE = 1,
  TMS_SCRCPY_SESSION = 2,
  TMS_SCRCPY_PACKET = 3,
};

struct tms_scrcpy_event {
  enum tms_scrcpy_event_type type;
  char device_name[64];
  uint32_t codec_id;
  uint32_t width;
  uint32_t height;
  uint64_t pts_us;
  const uint8_t *data;
  uint32_t size;
  bool pts_valid;
  bool keyframe;
  bool config;
  bool resized;
};

struct tms_scrcpy_parser;
typedef int (*tms_scrcpy_event_fn)(void *context,
                                   const struct tms_scrcpy_event *event);

struct tms_scrcpy_parser *tms_scrcpy_parser_create(
    tms_scrcpy_event_fn callback, void *context, char *error,
    size_t error_size);
void tms_scrcpy_parser_destroy(struct tms_scrcpy_parser *parser);
/* Accepts arbitrary stream chunks. Returns 0 on success, -1 on invalid input
 * or callback failure. The packet data pointer remains valid only in callback. */
int tms_scrcpy_parser_feed(struct tms_scrcpy_parser *parser,
                           const uint8_t *data, size_t size,
                           char *error, size_t error_size);

#endif
