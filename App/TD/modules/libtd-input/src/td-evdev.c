/* td-evdev.c — evdev decode, enumeration, and US keymap. */
#include "td-evdev.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"

/* Native layout of struct input_event on 64-bit Linux:
 *   struct timeval time (16) + u16 type + u16 code + s32 value (24 total). */
struct td_input_event_raw {
  long tv_sec;
  long tv_usec;
  uint16_t type;
  uint16_t code;
  int32_t value;
};

int td_evdev_parse(const void *buf, size_t len, td_input_event *out, size_t cap) {
  if (buf == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  size_t esz = sizeof(struct td_input_event_raw);
  size_t total = len / esz;
  size_t n = total < cap ? total : cap;
  for (size_t i = 0; i < n; i++) {
    struct td_input_event_raw raw;
    memcpy(&raw, (const char *)buf + i * esz, esz);
    out[i].time_us = (uint64_t)raw.tv_sec * 1000000u + (uint64_t)raw.tv_usec;
    out[i].type = raw.type;
    out[i].code = raw.code;
    out[i].value = raw.value;
  }
  return (int)n;
}

int td_evdev_classify(uint16_t type) {
  switch (type) {
    case TD_INPUT_SYN:
      return TD_INPUT_SYN;
    case TD_INPUT_KEY:
      return TD_INPUT_KEY;
    case TD_INPUT_REL:
      return TD_INPUT_REL;
    case TD_INPUT_ABS:
      return TD_INPUT_ABS;
    case TD_INPUT_MSC:
      return TD_INPUT_MSC;
    default:
      return TD_INPUT_UNKNOWN;
  }
}

static int is_event_name(const char *name) {
  if (strncmp(name, "event", 5) != 0 || name[5] == '\0') {
    return 0;
  }
  for (const char *p = name + 5; *p != '\0'; p++) {
    if (*p < '0' || *p > '9') {
      return 0;
    }
  }
  return 1;
}

static int cmp_str(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}

size_t td_evdev_scan(const char *dir, char paths[][TD_EVDEV_PATH_MAX],
                     size_t cap) {
  if (dir == NULL || paths == NULL || cap == 0) {
    return 0;
  }
  DIR *d = opendir(dir);
  if (d == NULL) {
    return 0;
  }
  size_t n = 0;
  struct dirent *de;
  while ((de = readdir(d)) != NULL) {
    if (!is_event_name(de->d_name)) {
      continue;
    }
    if (n >= cap) {
      break;
    }
    int written = snprintf(paths[n], TD_EVDEV_PATH_MAX, "%s/%s", dir, de->d_name);
    if (written > 0 && (size_t)written < TD_EVDEV_PATH_MAX) {
      n++;
    }
  }
  closedir(d);
  /* deterministic order (event1, event10, event2 -> string sort) */
  qsort(paths, n, TD_EVDEV_PATH_MAX, cmp_str);
  return n;
}

int td_evdev_open(const char *path) {
  if (path == NULL) {
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  return (fd < 0) ? TD_ERR_IO : fd;
}

int32_t td_evdev_axis_to_screen(int32_t value, int32_t extent) {
  if (extent <= 0) {
    return 0;
  }
  if (value < 0) {
    value = 0;
  }
  if (value > 32767) {
    value = 32767;
  }
  int64_t px = (int64_t)value * (int64_t)(extent - 1) / 32767;
  return (int32_t)px;
}

uint32_t td_evdev_modifier_bit(uint16_t code) {
  switch (code) {
    case 42:  /* KEY_LEFTSHIFT */
    case 54:  /* KEY_RIGHTSHIFT */
      return 1u; /* WL_KEYBOARD_MODIFIER_SHIFT */
    case 58:  /* KEY_CAPSLOCK */
      return 2u; /* CAPS */
    case 29:  /* KEY_LEFTCTRL */
    case 97:  /* KEY_RIGHTCTRL */
      return 4u; /* CTRL */
    case 56:  /* KEY_LEFTALT */
    case 100: /* KEY_RIGHTALT */
      return 8u; /* ALT */
    case 125: /* KEY_LEFTMETA */
    case 126: /* KEY_RIGHTMETA */
      return 64u; /* SUPER */
    default:
      return 0;
  }
}

int td_evdev_is_button(uint16_t code) {
  /* Linux BTN_MISC..BTN_TASK covers the pointer buttons a seat forwards. */
  return code >= 0x110 && code <= 0x117;
}

/* --- pure keymap (US + Thai Kedmanee) --------------------------------------
 *
 * One table keyed by Linux input key code.  `us[2]` is the ASCII QWERTY glyph
 * pair (unshifted, shifted); `th[2]` is the Thai pair as Unicode code points.
 * The Thai column follows the standard Kedmanee layout exactly as published in
 * X11's xkb/symbols/th ("basic"): the X11 Thai keysyms are 0x0D01..0x0DF9 and
 * map to Unicode U+0E01..U+0E5x by a fixed +0x60 offset, which is how the
 * values below were derived (verified against keysymdef.h).
 *
 * A 0 entry means "no glyph on that plane". */

typedef struct {
  uint16_t code; /* Linux input key code */
  uint32_t us[2];
  uint32_t th[2];
} td_key_entry;

static const td_key_entry k_keys[] = {
    /* number row + minus/equal */
    {2, {'1', '!'}, {0x0E45, '+'}},   /* 1 ๅ + */
    {3, {'2', '@'}, {'/', 0x0E51}},   /* 2 / ๑ */
    {4, {'3', '#'}, {'-', 0x0E52}},   /* 3 - ๒ */
    {5, {'4', '$'}, {0x0E20, 0x0E53}},/* 4 ภ ๓ */
    {6, {'5', '%'}, {0x0E16, 0x0E54}},/* 5 ถ ๔ */
    {7, {'6', '^'}, {0x0E38, 0x0E39}},/* 6 ุ ู */
    {8, {'7', '&'}, {0x0E36, 0x0E3F}},/* 7 ึ ฿ */
    {9, {'8', '*'}, {0x0E04, 0x0E55}},/* 8 ค ๕ */
    {10, {'9', '('}, {0x0E15, 0x0E56}}, /* 9 ต ๖ */
    {11, {'0', ')'}, {0x0E08, 0x0E57}}, /* 0 จ ๗ */
    {12, {'-', '_'}, {0x0E02, 0x0E58}}, /* - ข ๘ */
    {13, {'=', '+'}, {0x0E0A, 0x0E59}}, /* = ช ๙ */
    /* QWERTY row */
    {16, {'q', 'Q'}, {0x0E46, 0x0E50}}, /* q ๆ ๐ */
    {17, {'w', 'W'}, {0x0E44, '"'}},    /* w ไ " */
    {18, {'e', 'E'}, {0x0E33, 0x0E0E}}, /* e ำ ฎ */
    {19, {'r', 'R'}, {0x0E1E, 0x0E11}}, /* r พ ฑ */
    {20, {'t', 'T'}, {0x0E30, 0x0E18}}, /* t ะ ธ */
    {21, {'y', 'Y'}, {0x0E31, 0x0E4D}}, /* y ั ํ */
    {22, {'u', 'U'}, {0x0E35, 0x0E4A}}, /* u ี ๊ */
    {23, {'i', 'I'}, {0x0E23, 0x0E13}}, /* i ร ณ */
    {24, {'o', 'O'}, {0x0E19, 0x0E2F}}, /* o น ฯ */
    {25, {'p', 'P'}, {0x0E22, 0x0E0D}}, /* p ย ญ */
    {26, {'[', '{'}, {0x0E1A, 0x0E10}}, /* [ บ ฐ */
    {27, {']', '}'}, {0x0E25, ','}},    /* ] ล , */
    {43, {'\\', '|'}, {0x0E03, 0x0E05}}, /* \ ฃ ฅ */
    /* home row */
    {30, {'a', 'A'}, {0x0E1F, 0x0E24}}, /* a ฟ ฤ */
    {31, {'s', 'S'}, {0x0E2B, 0x0E06}}, /* s ห ฆ */
    {32, {'d', 'D'}, {0x0E01, 0x0E0F}}, /* d ก ฏ */
    {33, {'f', 'F'}, {0x0E14, 0x0E42}}, /* f ด โ */
    {34, {'g', 'G'}, {0x0E40, 0x0E0C}}, /* g เ ฌ */
    {35, {'h', 'H'}, {0x0E49, 0x0E47}}, /* h ้ ็ */
    {36, {'j', 'J'}, {0x0E48, 0x0E4B}}, /* j ่ ๋ */
    {37, {'k', 'K'}, {0x0E32, 0x0E29}}, /* k า ษ */
    {38, {'l', 'L'}, {0x0E2A, 0x0E28}}, /* l ส ศ */
    {39, {';', ':'}, {0x0E27, 0x0E0B}}, /* ; ว ซ */
    {40, {'\'', '"'}, {0x0E07, '.'}},   /* ' ง . */
    /* bottom row */
    {44, {'z', 'Z'}, {0x0E1C, '('}},    /* z ผ ( */
    {45, {'x', 'X'}, {0x0E1B, ')'}},    /* x ป ) */
    {46, {'c', 'C'}, {0x0E41, 0x0E09}}, /* c แ ฉ */
    {47, {'v', 'V'}, {0x0E2D, 0x0E2E}}, /* v อ ฮ */
    {48, {'b', 'B'}, {0x0E34, 0x0E3A}}, /* b ิ ฺ */
    {49, {'n', 'N'}, {0x0E37, 0x0E4C}}, /* n ื ์ */
    {50, {'m', 'M'}, {0x0E17, '?'}},    /* m ท ? */
    {51, {',', '<'}, {0x0E21, 0x0E12}}, /* , ม ฒ */
    {52, {'.', '>'}, {0x0E43, 0x0E2C}}, /* . ใ ฬ */
    {53, {'/', '?'}, {0x0E1D, 0x0E26}}, /* / ฝ ฦ */
    /* grave (Kedmanee underscore/percent) */
    {41, {'`', '~'}, {'_', '%'}},
    /* whitespace / control */
    {15, {'\t', '\t'}, {'\t', '\t'}}, /* tab */
    {28, {'\n', '\n'}, {'\n', '\n'}}, /* enter */
    {57, {' ', ' '}, {' ', ' '}},     /* space */
};

static const td_key_entry *find_key(uint16_t code) {
  for (size_t i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
    if (k_keys[i].code == code) {
      return &k_keys[i];
    }
  }
  return NULL;
}

uint32_t td_keymap_char(uint16_t code, int shift, td_keymap_layout layout) {
  const td_key_entry *e = find_key(code);
  if (e == NULL) {
    return 0;
  }
  size_t plane = shift ? 1u : 0u;
  switch (layout) {
    case TD_KEYMAP_US:
      return e->us[plane];
    case TD_KEYMAP_THAI_KEDMANEE:
      return e->th[plane];
    default:
      return 0;
  }
}

char td_keymap_us_char(uint16_t code, int shift) {
  return (char)td_keymap_char(code, shift, TD_KEYMAP_US);
}

const char *td_keymap_layout_name(td_keymap_layout layout) {
  switch (layout) {
    case TD_KEYMAP_US:
      return "us";
    case TD_KEYMAP_THAI_KEDMANEE:
      return "thai";
    default:
      return NULL;
  }
}

int td_keymap_layout_parse(const char *name, td_keymap_layout *out) {
  if (name == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (strcmp(name, "us") == 0 || strcmp(name, "US") == 0) {
    *out = TD_KEYMAP_US;
    return TD_OK;
  }
  if (strcmp(name, "thai") == 0 || strcmp(name, "Thai") == 0 ||
      strcmp(name, "THAI") == 0 || strcmp(name, "th") == 0 ||
      strcmp(name, "TH") == 0) {
    *out = TD_KEYMAP_THAI_KEDMANEE;
    return TD_OK;
  }
  return TD_ERR_NOTFOUND;
}

int td_utf8_encode(uint32_t cp, char *out, size_t cap) {
  if (out == NULL) {
    return 0;
  }
  unsigned char buf[4];
  int n;
  if (cp <= 0x7Fu) {
    buf[0] = (unsigned char)cp;
    n = 1;
  } else if (cp <= 0x7FFu) {
    buf[0] = (unsigned char)(0xC0u | (cp >> 6));
    buf[1] = (unsigned char)(0x80u | (cp & 0x3Fu));
    n = 2;
  } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
    return 0; /* UTF-16 surrogate half: not a scalar value */
  } else if (cp <= 0xFFFFu) {
    buf[0] = (unsigned char)(0xE0u | (cp >> 12));
    buf[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
    n = 3;
  } else if (cp <= 0x10FFFFu) {
    buf[0] = (unsigned char)(0xF0u | (cp >> 18));
    buf[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
    buf[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
    n = 4;
  } else {
    return 0;
  }
  if (cap < (size_t)n + 1u) {
    return 0;
  }
  for (int i = 0; i < n; i++) {
    out[i] = (char)buf[i];
  }
  out[n] = '\0';
  return n;
}

const char *td_keymap_us_name(uint16_t code) {
  switch (code) {
    case 57:
      return "space";
    case 28:
      return "enter";
    case 15:
      return "tab";
    case 14:
      return "backspace";
    case 1:
      return "esc";
    default:
      break;
  }
  /* single-character keys use a static per-range table */
  static const char names_digit[][2] = {"1", "2", "3", "4", "5",
                                        "6", "7", "8", "9", "0"};
  static const char names_q[][2] = {"q", "w", "e", "r", "t",
                                    "y", "u", "i", "o", "p"};
  static const char names_a[][2] = {"a", "s", "d", "f", "g",
                                    "h", "j", "k", "l"};
  static const char names_z[][2] = {"z", "x", "c", "v", "b", "n", "m"};
  if (code >= 2 && code <= 11) {
    return names_digit[code - 2];
  }
  if (code >= 16 && code <= 25) {
    return names_q[code - 16];
  }
  if (code >= 30 && code <= 38) {
    return names_a[code - 30];
  }
  if (code >= 44 && code <= 50) {
    return names_z[code - 44];
  }
  return NULL;
}