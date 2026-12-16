#ifndef TMS_KMS_PROTOCOL_H
#define TMS_KMS_PROTOCOL_H

#include <stdint.h>

#define TMS_KMS_MAGIC "TMSK"
#define TMS_KMS_VERSION 1u
#ifndef TMS_KMS_SOCKET
#define TMS_KMS_SOCKET "/run/tmos/tms-kms-broker.sock"
#endif
#define TMS_KMS_MAX_DISPLAYS 32u
#define TMS_KMS_MAX_PLANES 8u
#define TMS_KMS_MAX_FDS 32u

enum tms_kms_opcode { TMS_KMS_LIST = 1, TMS_KMS_CAPTURE = 2 };
enum tms_kms_status {
  TMS_KMS_OK = 0,
  TMS_KMS_BAD_REQUEST = 1,
  TMS_KMS_DENIED = 2,
  TMS_KMS_SESSION_INACTIVE = 3,
  TMS_KMS_NO_DISPLAY = 4,
  TMS_KMS_UNSUPPORTED = 5,
  TMS_KMS_IO_ERROR = 6
};

struct tms_kms_request {
  char magic[4];
  uint16_t version;
  uint16_t opcode;
  uint64_t display_id;
};

struct tms_kms_response {
  char magic[4];
  uint16_t version;
  uint16_t opcode;
  uint32_t status;
  uint32_t count;
  uint32_t width;
  uint32_t height;
  uint32_t refresh_millihz;
  uint32_t crtc_id;
  uint64_t crtc_sequence;
  uint64_t monotonic_ns;
  uint32_t plane_count;
  uint32_t fd_count;
  char message[128];
};

struct tms_kms_display {
  uint64_t id;
  uint32_t connector_id;
  uint32_t width;
  uint32_t height;
  uint32_t refresh_millihz;
  char connector[32];
};

struct tms_kms_plane {
  uint32_t plane_id;
  uint32_t plane_type;
  uint32_t format;
  uint32_t width;
  uint32_t height;
  uint32_t modifier_hi;
  uint32_t modifier_lo;
  uint32_t rotation;
  uint32_t color_encoding;
  uint32_t color_range;
  uint32_t fd_count;
  uint32_t pitches[4];
  uint32_t offsets[4];
  uint32_t src_x, src_y, src_w, src_h;
  int32_t dst_x, dst_y;
  uint32_t dst_w, dst_h;
  uint64_t alpha;
  uint64_t alpha_max;
  int64_t zpos;
};

#endif
