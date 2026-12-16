/* td-evdev.h — evdev input parsing / enumeration / US keymap (no libinput).
 *
 * The event decoder and keymap are pure and unit tested; opening devices is the
 * hardware path.  mt-protocol handling and the Thai layout are added later.
 */
#ifndef TD_EVDEV_H
#define TD_EVDEV_H

#include <stddef.h>
#include <stdint.h>

#define TD_EVDEV_PATH_MAX 72
#define TD_EVDEV_MAX_DEVICES 32

/* Linux input event types (subset we decode). */
enum {
  TD_INPUT_SYN = 0x00,
  TD_INPUT_KEY = 0x01,
  TD_INPUT_REL = 0x02,
  TD_INPUT_ABS = 0x03,
  TD_INPUT_MSC = 0x04,
  TD_INPUT_UNKNOWN = -1,
};

typedef struct {
  uint64_t time_us; /* tv_sec*1e6 + tv_usec */
  uint16_t type;
  uint16_t code;
  int32_t value;
} td_input_event;

/* Pure: decode a raw evdev byte buffer (native struct input_event records).
 * Returns the number decoded (<= cap), or a negative TD error. */
int td_evdev_parse(const void *buf, size_t len, td_input_event *out, size_t cap);

/* Pure: classify a raw evdev type into TD_INPUT_*. */
int td_evdev_classify(uint16_t type);

/* Enumerate "eventN" nodes under `dir` (normally /dev/input).
 * Returns the number found (<= cap). */
size_t td_evdev_scan(const char *dir, char paths[][TD_EVDEV_PATH_MAX],
                     size_t cap);

/* Hardware: open an evdev device non-blocking. Returns fd or negative TD error. */
int td_evdev_open(const char *path);

/* Pure: scale a raw evdev absolute-axis value (0..32767 as reported for
 * touchscreens/tablets) to a pixel coordinate in [0, extent-1].  Out-of-range
 * values are clamped and a non-positive extent yields 0. */
int32_t td_evdev_axis_to_screen(int32_t value, int32_t extent);

/* Pure: wl_keyboard modifier bit for a Linux key code (1 shift, 2 caps,
 * 4 ctrl, 8 alt, 64 super), or 0 when the key is not a modifier. */
uint32_t td_evdev_modifier_bit(uint16_t code);

/* Pure: 1 when the key code is a pointer button (BTN_LEFT..BTN_TASK), so the
 * caller routes it to wl_pointer.button instead of wl_keyboard.key. */
int td_evdev_is_button(uint16_t code);

/* Keyboard layouts known to the pure keymap. */
typedef enum {
  TD_KEYMAP_US = 0,
  TD_KEYMAP_THAI_KEDMANEE = 1,
} td_keymap_layout;

/* Layout-independent physical name (e.g. "a", "1", "space") or NULL. */
const char *td_keymap_us_name(uint16_t code);

/* Pure: Unicode code point produced by a Linux key code in `layout`.
 * shift != 0 selects the shifted plane.  Returns 0 when the key has no
 * printable mapping in that layout (so it is never a valid glyph). */
uint32_t td_keymap_char(uint16_t code, int shift, td_keymap_layout layout);

/* US layout: character for a key code (ASCII convenience wrapper over
 * td_keymap_char).  Returns 0 when unmapped. */
char td_keymap_us_char(uint16_t code, int shift);

/* Pure: canonical layout name ("us"/"thai") or NULL for unknown. */
const char *td_keymap_layout_name(td_keymap_layout layout);

/* Pure: parse "us"/"thai" (case-insensitive).  Returns TD_OK or a negative
 * TD error (TD_ERR_INVALID for NULL, TD_ERR_NOTFOUND for unknown names). */
int td_keymap_layout_parse(const char *name, td_keymap_layout *out);

/* Pure: encode one code point as UTF-8 (NUL-terminated) into `out`.
 * `cap` is the total buffer size in bytes including the NUL.  Returns the
 * number of bytes written (1..4) or 0 when cp is not encodable (surrogates,
 * > U+10FFFF) or the buffer is too small. */
int td_utf8_encode(uint32_t cp, char *out, size_t cap);

#endif /* TD_EVDEV_H */