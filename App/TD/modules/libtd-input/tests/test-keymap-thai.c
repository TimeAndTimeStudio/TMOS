/* test-keymap-thai.c — Thai Kedmanee + US keymap fixtures and UTF-8 encoding.
 *
 * Expected Thai code points were derived from X11's xkb/symbols/th ("basic")
 * and keysymdef.h (X11 Thai keysyms 0x0Dxx -> Unicode U+0Exx, +0x60 offset).
 */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-evdev.h"

/* Thai code points used below, spelled out for readability. */
#define TH_KO_KAI 0x0E01u      /* ก */
#define TH_PHO_FAN 0x0E1Fu     /* ฟ */
#define TH_RU 0x0E24u          /* ฤ */
#define TH_PHO_PHUNG 0x0E1Cu   /* ผ */
#define TH_MAI_EK 0x0E48u      /* ่ */
#define TH_MAI_CHATTAWA 0x0E4Bu /* ๋ */
#define TH_MAIYAMOK 0x0E46u    /* ๆ */
#define TH_LEK_SUN 0x0E50u     /* ๐ */
#define TH_LAKKHANGYAO 0x0E45u /* ๅ */
#define TH_LEK_NUNG 0x0E51u    /* ๑ */
#define TH_KHO_KHUAT 0x0E03u   /* ฃ */
#define TH_KHO_KHON 0x0E05u    /* ฅ */
#define TH_NO_NU 0x0E19u       /* น */
#define TH_PAIYANNOI 0x0E2Fu   /* ฯ */
#define TH_FO_FA 0x0E1Du       /* ฝ */
#define TH_LU 0x0E26u          /* ฦ */

int main(void) {
  /* --- layouts: names + parsing --- */
  CHECK(strcmp(td_keymap_layout_name(TD_KEYMAP_US), "us") == 0);
  CHECK(strcmp(td_keymap_layout_name(TD_KEYMAP_THAI_KEDMANEE), "thai") == 0);
  CHECK(td_keymap_layout_name((td_keymap_layout)99) == NULL);

  {
    td_keymap_layout l = (td_keymap_layout)99;
    CHECK_EQ_INT(td_keymap_layout_parse("us", &l), 0);
    CHECK_EQ_INT(l, TD_KEYMAP_US);
    CHECK_EQ_INT(td_keymap_layout_parse("thai", &l), 0);
    CHECK_EQ_INT(l, TD_KEYMAP_THAI_KEDMANEE);
    CHECK_EQ_INT(td_keymap_layout_parse("TH", &l), 0);
    CHECK_EQ_INT(l, TD_KEYMAP_THAI_KEDMANEE);
    CHECK(td_keymap_layout_parse("klingon", &l) != 0);
    CHECK(td_keymap_layout_parse(NULL, &l) != 0);
    CHECK(td_keymap_layout_parse("us", NULL) != 0);
  }

  /* --- US plane still behaves (same table as the legacy helper) --- */
  CHECK_EQ_INT(td_keymap_char(30, 0, TD_KEYMAP_US), 'a');
  CHECK_EQ_INT(td_keymap_char(30, 1, TD_KEYMAP_US), 'A');
  CHECK_EQ_INT(td_keymap_char(2, 1, TD_KEYMAP_US), '!');
  CHECK_EQ_INT(td_keymap_char(41, 0, TD_KEYMAP_US), '`');
  CHECK_EQ_INT(td_keymap_us_char(57, 0), ' ');
  CHECK_EQ_INT(td_keymap_us_char(28, 0), '\n');
  CHECK_EQ_INT(td_keymap_us_char(200, 0), 0);

  /* --- Thai Kedmanee: one assertion per physical row + shifted plane --- */
  CHECK_EQ_INT(td_keymap_char(32, 0, TD_KEYMAP_THAI_KEDMANEE), TH_KO_KAI); /* d */
  CHECK_EQ_INT(td_keymap_char(30, 0, TD_KEYMAP_THAI_KEDMANEE), TH_PHO_FAN); /* a */
  CHECK_EQ_INT(td_keymap_char(30, 1, TD_KEYMAP_THAI_KEDMANEE), TH_RU);
  CHECK_EQ_INT(td_keymap_char(44, 0, TD_KEYMAP_THAI_KEDMANEE), TH_PHO_PHUNG); /* z */
  CHECK_EQ_INT(td_keymap_char(44, 1, TD_KEYMAP_THAI_KEDMANEE), '(');
  CHECK_EQ_INT(td_keymap_char(36, 0, TD_KEYMAP_THAI_KEDMANEE), TH_MAI_EK); /* j */
  CHECK_EQ_INT(td_keymap_char(36, 1, TD_KEYMAP_THAI_KEDMANEE), TH_MAI_CHATTAWA);
  CHECK_EQ_INT(td_keymap_char(16, 0, TD_KEYMAP_THAI_KEDMANEE), TH_MAIYAMOK); /* q */
  CHECK_EQ_INT(td_keymap_char(16, 1, TD_KEYMAP_THAI_KEDMANEE), TH_LEK_SUN);
  CHECK_EQ_INT(td_keymap_char(2, 0, TD_KEYMAP_THAI_KEDMANEE), TH_LAKKHANGYAO); /* 1 */
  CHECK_EQ_INT(td_keymap_char(2, 1, TD_KEYMAP_THAI_KEDMANEE), '+');
  CHECK_EQ_INT(td_keymap_char(3, 0, TD_KEYMAP_THAI_KEDMANEE), '/');
  CHECK_EQ_INT(td_keymap_char(3, 1, TD_KEYMAP_THAI_KEDMANEE), TH_LEK_NUNG);
  CHECK_EQ_INT(td_keymap_char(41, 0, TD_KEYMAP_THAI_KEDMANEE), '_'); /* grave */
  CHECK_EQ_INT(td_keymap_char(41, 1, TD_KEYMAP_THAI_KEDMANEE), '%');
  CHECK_EQ_INT(td_keymap_char(43, 0, TD_KEYMAP_THAI_KEDMANEE), TH_KHO_KHUAT); /* \ */
  CHECK_EQ_INT(td_keymap_char(43, 1, TD_KEYMAP_THAI_KEDMANEE), TH_KHO_KHON);
  CHECK_EQ_INT(td_keymap_char(24, 0, TD_KEYMAP_THAI_KEDMANEE), TH_NO_NU); /* o */
  CHECK_EQ_INT(td_keymap_char(24, 1, TD_KEYMAP_THAI_KEDMANEE), TH_PAIYANNOI);
  CHECK_EQ_INT(td_keymap_char(53, 0, TD_KEYMAP_THAI_KEDMANEE), TH_FO_FA); /* / */
  CHECK_EQ_INT(td_keymap_char(53, 1, TD_KEYMAP_THAI_KEDMANEE), TH_LU);
  CHECK_EQ_INT(td_keymap_char(57, 0, TD_KEYMAP_THAI_KEDMANEE), ' ');
  CHECK_EQ_INT(td_keymap_char(28, 0, TD_KEYMAP_THAI_KEDMANEE), '\n');

  /* unmapped keys are 0 in both layouts */
  CHECK_EQ_INT(td_keymap_char(200, 0, TD_KEYMAP_THAI_KEDMANEE), 0);
  CHECK_EQ_INT(td_keymap_char(200, 0, (td_keymap_layout)99), 0);
  CHECK(td_keymap_us_name(32) != NULL); /* physical name is layout-free */

  /* --- UTF-8 encoding --- */
  {
    char b[8];
    CHECK_EQ_INT(td_utf8_encode('A', b, sizeof(b)), 1);
    CHECK(strcmp(b, "A") == 0);

    /* ก U+0E01 -> E0 B8 81 */
    int n = td_utf8_encode(TH_KO_KAI, b, sizeof(b));
    CHECK_EQ_INT(n, 3);
    CHECK_EQ_INT((unsigned char)b[0], 0xE0);
    CHECK_EQ_INT((unsigned char)b[1], 0xB8);
    CHECK_EQ_INT((unsigned char)b[2], 0x81);

    /* ๅ U+0E45 -> E0 B9 85 */
    CHECK_EQ_INT(td_utf8_encode(TH_LAKKHANGYAO, b, sizeof(b)), 3);
    CHECK_EQ_INT((unsigned char)b[0], 0xE0);
    CHECK_EQ_INT((unsigned char)b[1], 0xB9);
    CHECK_EQ_INT((unsigned char)b[2], 0x85);

    /* 2- and 4-byte boundaries */
    CHECK_EQ_INT(td_utf8_encode(0x800u, b, sizeof(b)), 3);
    CHECK_EQ_INT(td_utf8_encode(0x10000u, b, sizeof(b)), 4);

    /* invalid scalar values and buffers */
    CHECK_EQ_INT(td_utf8_encode(0xD800u, b, sizeof(b)), 0); /* surrogate */
    CHECK_EQ_INT(td_utf8_encode(0x110000u, b, sizeof(b)), 0); /* > max */
    CHECK_EQ_INT(td_utf8_encode(TH_KO_KAI, b, 3), 0); /* cap too small */
    CHECK_EQ_INT(td_utf8_encode('A', NULL, 4), 0);
  }

  /* --- invariant: every mapped glyph is encodable as UTF-8 --- */
  for (uint16_t code = 1; code < 256; code++) {
    const td_keymap_layout layouts[2] = {TD_KEYMAP_US,
                                         TD_KEYMAP_THAI_KEDMANEE};
    for (int l = 0; l < 2; l++) {
      for (int shift = 0; shift < 2; shift++) {
        uint32_t cp = td_keymap_char(code, shift, layouts[l]);
        if (cp == 0) {
          continue;
        }
        char b[8];
        int n = td_utf8_encode(cp, b, sizeof(b));
        CHECK(n >= 1 && n <= 4);
      }
    }
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-keymap-thai: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-keymap-thai: ok\n");
  return 0;
}
