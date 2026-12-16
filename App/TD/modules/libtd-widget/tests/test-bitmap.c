/* test-bitmap.c — 5x7 shell text + clock formatting (M4 top bar). */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static uint32_t px(const uint8_t *buf, int w, int x, int y) {
  const uint8_t *p = buf + (size_t)y * (size_t)w * 4u + (size_t)x * 4u;
  return ((uint32_t)p[2] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[0] << 8) |
         p[3];
}

int main(void) {
  CHECK_EQ_INT(td_bitmap_text_width(NULL, 1), 0);
  CHECK_EQ_INT(td_bitmap_text_width("", 1), 0);
  CHECK_EQ_INT(td_bitmap_text_width("1", 1), 5);
  CHECK_EQ_INT(td_bitmap_text_width("12", 1), 11);
  CHECK_EQ_INT(td_bitmap_text_width("12", 2), 22);

  uint8_t buf[20 * 10 * 4];
  memset(buf, 0, sizeof(buf));
  CHECK_EQ_INT(td_bitmap_text_draw(NULL, 20, 10, 80, 0, 0, "1", 0xFFFFFFFF, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_bitmap_text_draw(buf, 0, 10, 80, 0, 0, "1", 0xFFFFFFFF, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_bitmap_text_draw(buf, 20, 10, 10, 0, 0, "1", 0xFFFFFFFF, 1),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_bitmap_text_draw(buf, 20, 10, 80, 0, 1, "1", 0xFFFFFFFFu, 1),
               TD_OK);
  /* '1': row 0 sets col 2; the gap between glyphs (x=5) stays clear. */
  CHECK_EQ_INT(px(buf, 20, 2, 1), 0xFFFFFFFFu);
  CHECK_EQ_INT(px(buf, 20, 1, 1), 0x00000000u);
  CHECK_EQ_INT(px(buf, 20, 5, 1), 0x00000000u);

  /* Unknown glyphs advance but draw nothing. */
  memset(buf, 0, sizeof(buf));
  CHECK_EQ_INT(td_bitmap_text_draw(buf, 20, 10, 80, 0, 0, "\x01", 0xFFFFFFFFu, 1),
               TD_OK);
  CHECK_EQ_INT(px(buf, 20, 0, 0), 0);

  /* Clipping: drawing off the right edge must not write outside. */
  memset(buf, 0, sizeof(buf));
  CHECK_EQ_INT(td_bitmap_text_draw(buf, 20, 10, 80, 18, 0, "88", 0xFFFFFFFFu, 2),
               TD_OK);

  char out[16];
  CHECK_EQ_INT(td_bitmap_clock_hhmm(0, 7 * 3600, 0, out, sizeof(out)), TD_OK);
  CHECK(strcmp(out, "07:00") == 0);
  CHECK_EQ_INT(td_bitmap_clock_hhmm(11 * 3600 + 59 * 60, 0, 0, out,
                                    sizeof(out)),
               TD_OK);
  CHECK(strcmp(out, "11:59") == 0);
  /* 12-hour: 00:30 -> 12:30, 13:30 -> 01:30. */
  CHECK_EQ_INT(td_bitmap_clock_hhmm(30 * 60, 0, 1, out, sizeof(out)), TD_OK);
  CHECK(strcmp(out, "12:30") == 0);
  CHECK_EQ_INT(td_bitmap_clock_hhmm(13 * 3600 + 30 * 60, 0, 1, out,
                                    sizeof(out)),
               TD_OK);
  CHECK(strcmp(out, "01:30") == 0);
  CHECK_EQ_INT(td_bitmap_clock_hhmm(0, 0, 0, NULL, sizeof(out)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_bitmap_clock_hhmm(0, 0, 0, out, 3), TD_ERR_INVALID);

  if (g_failures != 0) {
    fprintf(stderr, "test-bitmap: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-bitmap: ok\n");
  return 0;
}