/* test-i18n.c — en/th UI strings (phase M4; plan §5).
 *
 * Pure: the language codes + parsing, the default language, and the two-language
 * string table (every id present in both languages).
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  /* Default + codes. */
  CHECK_EQ_INT(td_lang_default(), TD_LANG_EN);
  CHECK(strcmp(td_lang_code(TD_LANG_EN), "en") == 0);
  CHECK(strcmp(td_lang_code(TD_LANG_TH), "th") == 0);
  CHECK(td_lang_code((td_lang)2) == NULL);

  /* Parsing locale codes (primary subtag). */
  td_lang l;
  CHECK_EQ_INT(td_lang_parse("en", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_EN);
  CHECK_EQ_INT(td_lang_parse("en_US", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_EN);
  CHECK_EQ_INT(td_lang_parse("en-US", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_EN);
  CHECK_EQ_INT(td_lang_parse("EN", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_EN);
  CHECK_EQ_INT(td_lang_parse("en.UTF-8", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_EN);
  CHECK_EQ_INT(td_lang_parse("th", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_TH);
  CHECK_EQ_INT(td_lang_parse("th_TH", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_TH);
  CHECK_EQ_INT(td_lang_parse("th-TH", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_TH);
  CHECK_EQ_INT(td_lang_parse("TH", &l), TD_OK);
  CHECK_EQ_INT(l, TD_LANG_TH);

  /* Rejections. */
  CHECK_EQ_INT(td_lang_parse("", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lang_parse("e", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lang_parse("eng", &l), TD_ERR_INVALID); /* 3-letter */
  CHECK_EQ_INT(td_lang_parse("fr", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lang_parse("de_DE", &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lang_parse(NULL, &l), TD_ERR_INVALID);
  CHECK_EQ_INT(td_lang_parse("en", NULL), TD_ERR_INVALID);

  /* Every id has a non-empty string in both languages, and they differ. */
  for (int i = 0; i < TD_STR_COUNT; i++) {
    const char *en = td_tr(TD_LANG_EN, (td_string)i);
    const char *th = td_tr(TD_LANG_TH, (td_string)i);
    CHECK(en != NULL);
    CHECK(th != NULL);
    CHECK(en[0] != '\0');
    CHECK(th[0] != '\0');
    CHECK(strcmp(en, th) != 0); /* translated, not a copy */
  }

  /* Spot checks. */
  CHECK(strcmp(td_tr(TD_LANG_EN, TD_STR_WIFI), "Wi-Fi") == 0);
  CHECK(strcmp(td_tr(TD_LANG_TH, TD_STR_WIFI), "ไวไฟ") == 0);
  CHECK(strcmp(td_tr(TD_LANG_EN, TD_STR_CANCEL), "Cancel") == 0);
  CHECK(strcmp(td_tr(TD_LANG_TH, TD_STR_POWER_OFF), "ปิดเครื่อง") == 0);
  CHECK(strcmp(td_tr(TD_LANG_EN, TD_STR_POWER_OFF), "Power Off") == 0);
  CHECK(strcmp(td_tr(TD_LANG_TH, TD_STR_BRIGHTNESS), "ความสว่าง") == 0);

  /* Validation. */
  CHECK(td_tr((td_lang)2, TD_STR_WIFI) == NULL);
  CHECK(td_tr(TD_LANG_EN, (td_string)TD_STR_COUNT) == NULL);
  CHECK(td_tr(TD_LANG_EN, (td_string)-1) == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-i18n: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
