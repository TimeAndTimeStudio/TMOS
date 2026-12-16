/* td-i18n.c — en/th UI strings (phase M4; plan §5).
 *
 * The TD UI ships exactly two languages (English and Thai), switched in
 * Settings, default English.  Strings live in a small two-column table (no
 * gettext).  Pure and testable.
 */
#include "td-widget.h"

#include <string.h>

#include "td-error.h"

struct entry {
  const char *en;
  const char *th;
};

static const struct entry k_strings[] = {
    [TD_STR_OVERVIEW] = {"Overview", "ภาพรวม"},
    [TD_STR_CONTROL_CENTER] = {"Control Center", "ศูนย์ควบคุม"},
    [TD_STR_APPS] = {"Apps", "แอป"},
    [TD_STR_SEARCH] = {"Search", "ค้นหา"},
    [TD_STR_WIFI] = {"Wi-Fi", "ไวไฟ"},
    [TD_STR_BLUETOOTH] = {"Bluetooth", "บลูทูธ"},
    [TD_STR_DARK_MODE] = {"Dark Mode", "โหมดมืด"},
    [TD_STR_DO_NOT_DISTURB] = {"Do Not Disturb", "ห้ามรบกวน"},
    [TD_STR_AIRPLANE] = {"Airplane", "เครื่องบิน"},
    [TD_STR_VOLUME] = {"Volume", "เสียง"},
    [TD_STR_BRIGHTNESS] = {"Brightness", "ความสว่าง"},
    [TD_STR_POWER] = {"Power", "พลังงาน"},
    [TD_STR_LOG_OUT] = {"Log Out", "ออกจากระบบ"},
    [TD_STR_RESTART] = {"Restart", "รีสตาร์ท"},
    [TD_STR_POWER_OFF] = {"Power Off", "ปิดเครื่อง"},
    [TD_STR_CANCEL] = {"Cancel", "ยกเลิก"},
    [TD_STR_SCREENSHOT] = {"Screenshot", "จับภาพหน้าจอ"},
};

_Static_assert(sizeof(k_strings) / sizeof(k_strings[0]) == TD_STR_COUNT,
               "string table must cover every id");

td_lang td_lang_default(void) { return TD_LANG_EN; }

const char *td_lang_code(td_lang lang) {
  switch (lang) {
  case TD_LANG_EN:
    return "en";
  case TD_LANG_TH:
    return "th";
  }
  return NULL;
}

/* Case-insensitive compare of a 2-char subtag. */
static int sub2(const char *s, char a, char b) {
  char c = s[0];
  if (c >= 'A' && c <= 'Z') {
    c = (char)(c - 'A' + 'a');
  }
  char d = s[1];
  if (d >= 'A' && d <= 'Z') {
    d = (char)(d - 'A' + 'a');
  }
  return c == a && d == b;
}

int td_lang_parse(const char *code, td_lang *out) {
  if (code == NULL || out == NULL || code[0] == '\0' || code[1] == '\0') {
    return TD_ERR_INVALID;
  }
  /* The next char must end the primary subtag (NUL, '_', '-', '.', '@'). */
  char sep = code[2];
  if (sep != '\0' && sep != '_' && sep != '-' && sep != '.' && sep != '@') {
    return TD_ERR_INVALID;
  }
  if (sub2(code, 'e', 'n')) {
    *out = TD_LANG_EN;
    return TD_OK;
  }
  if (sub2(code, 't', 'h')) {
    *out = TD_LANG_TH;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

const char *td_tr(td_lang lang, td_string id) {
  if (lang != TD_LANG_EN && lang != TD_LANG_TH) {
    return NULL;
  }
  if (id < 0 || id >= TD_STR_COUNT) {
    return NULL;
  }
  const char *s = (lang == TD_LANG_TH) ? k_strings[id].th : k_strings[id].en;
  if (s == NULL) {
    s = k_strings[id].en; /* fall back to English */
  }
  return s;
}
