/* test-widgets.c — button / toggle / slider widgets (phase M4, plan 4.6).
 *
 * Pure: rect hit-testing, button press/hover/enable states, toggle clicks,
 * slider value<->x mapping + thumb geometry, and validation.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void test_rect_contains(void) {
  td_rect r = {10, 20, 100, 50};
  CHECK_EQ_INT(td_rect_contains(&r, 10, 20), 1);   /* top-left inclusive */
  CHECK_EQ_INT(td_rect_contains(&r, 109, 69), 1);  /* bottom-right - 1 */
  CHECK_EQ_INT(td_rect_contains(&r, 110, 20), 0);  /* right exclusive */
  CHECK_EQ_INT(td_rect_contains(&r, 10, 70), 0);   /* bottom exclusive */
  CHECK_EQ_INT(td_rect_contains(&r, 9, 20), 0);
  CHECK_EQ_INT(td_rect_contains(&r, 10, 19), 0);
  td_rect z = {0, 0, 0, 0};
  CHECK_EQ_INT(td_rect_contains(&z, 0, 0), 0);
  CHECK_EQ_INT(td_rect_contains(NULL, 0, 0), 0);
}

static void test_button(void) {
  td_button *b = td_button_create();
  CHECK(b != NULL);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_NORMAL);
  CHECK_EQ_INT(td_button_enabled(b), 1);

  CHECK_EQ_INT(td_button_set_rect(b, 10, 10, 100, 40), TD_OK);
  td_rect r;
  CHECK_EQ_INT(td_button_rect(b, &r), TD_OK);
  CHECK_EQ_INT(r.x, 10);
  CHECK_EQ_INT(r.w, 100);

  /* Hover. */
  CHECK_EQ_INT(td_button_set_hover(b, 1), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_HOVER);
  CHECK_EQ_INT(td_button_set_hover(b, 0), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_NORMAL);

  /* Press inside -> pressed; hover update does not cancel it. */
  CHECK_EQ_INT(td_button_press(b, 50, 30), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_PRESSED);
  CHECK_EQ_INT(td_button_set_hover(b, 1), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_PRESSED);
  /* Release inside -> activates, back to hover. */
  CHECK_EQ_INT(td_button_release(b, 50, 30), 1);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_HOVER);

  /* Press inside, release outside -> no activation. */
  CHECK_EQ_INT(td_button_press(b, 50, 30), TD_OK);
  CHECK_EQ_INT(td_button_release(b, 500, 500), 0);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_NORMAL);

  /* Press outside -> not pressed; release -> no activation. */
  CHECK_EQ_INT(td_button_press(b, 500, 500), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_NORMAL);
  CHECK_EQ_INT(td_button_release(b, 50, 30), 0);

  /* Disabled: no press, no hover, no activation. */
  CHECK_EQ_INT(td_button_set_enabled(b, 0), TD_OK);
  CHECK_EQ_INT(td_button_enabled(b), 0);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_DISABLED);
  CHECK_EQ_INT(td_button_set_hover(b, 1), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_DISABLED);
  CHECK_EQ_INT(td_button_press(b, 50, 30), TD_OK);
  CHECK_EQ_INT(td_button_release(b, 50, 30), 0);
  CHECK_EQ_INT(td_button_set_enabled(b, 1), TD_OK);
  CHECK_EQ_INT(td_button_state_of(b), TD_BUTTON_NORMAL);

  /* Validation. */
  CHECK_EQ_INT(td_button_set_rect(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_set_rect(b, 0, 0, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_rect(b, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_rect(NULL, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_press(NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_release(NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_set_hover(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_set_enabled(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_button_enabled(NULL), 0);
  CHECK_EQ_INT(td_button_state_of(NULL), TD_BUTTON_DISABLED);
  td_button_destroy(NULL); /* NULL-safe */

  td_button_destroy(b);
}

static void test_toggle(void) {
  td_toggle *t = td_toggle_create();
  CHECK(t != NULL);
  CHECK_EQ_INT(td_toggle_on(t), 0);
  CHECK_EQ_INT(td_toggle_hit(t, 0, 0), 0); /* no rect yet */

  CHECK_EQ_INT(td_toggle_set_rect(t, 0, 0, 40, 24), TD_OK);
  td_rect r;
  CHECK_EQ_INT(td_toggle_rect(t, &r), TD_OK);
  CHECK_EQ_INT(r.w, 40);
  CHECK_EQ_INT(td_toggle_hit(t, 20, 12), 1);
  CHECK_EQ_INT(td_toggle_hit(t, 40, 12), 0); /* right exclusive */

  /* Click inside flips; click outside does not. */
  CHECK_EQ_INT(td_toggle_click(t, 20, 12), 1);
  CHECK_EQ_INT(td_toggle_on(t), 1);
  CHECK_EQ_INT(td_toggle_click(t, 20, 12), 0);
  CHECK_EQ_INT(td_toggle_on(t), 0);
  CHECK_EQ_INT(td_toggle_click(t, 500, 500), 0);
  CHECK_EQ_INT(td_toggle_on(t), 0);

  CHECK_EQ_INT(td_toggle_set_on(t, 5), TD_OK);
  CHECK_EQ_INT(td_toggle_on(t), 1);

  CHECK_EQ_INT(td_toggle_set_rect(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_toggle_set_rect(t, 0, 0, -1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_toggle_rect(t, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_toggle_click(NULL, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_toggle_set_on(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_toggle_on(NULL), 0);
  CHECK_EQ_INT(td_toggle_hit(NULL, 0, 0), 0);
  td_toggle_destroy(NULL); /* NULL-safe */

  td_toggle_destroy(t);
}

static void test_slider(void) {
  td_slider *s = td_slider_create();
  CHECK(s != NULL);
  CHECK_EQ_INT(td_slider_value(s), 0);

  CHECK_EQ_INT(td_slider_set_rect(s, 0, 0, 200, 8), TD_OK);
  td_rect r;
  CHECK_EQ_INT(td_slider_rect(s, &r), TD_OK);
  CHECK_EQ_INT(r.w, 200);

  /* x -> value mapping, rounded, clamped at both ends. */
  CHECK_EQ_INT(td_slider_value_at(s, -5), 0);
  CHECK_EQ_INT(td_slider_value_at(s, 0), 0);
  CHECK_EQ_INT(td_slider_value_at(s, 1), 1);
  CHECK_EQ_INT(td_slider_value_at(s, 100), 50);
  CHECK_EQ_INT(td_slider_value_at(s, 199), 100);
  CHECK_EQ_INT(td_slider_value_at(s, 250), 100);

  /* set_from_x and direct set with clamping. */
  CHECK_EQ_INT(td_slider_set_from_x(s, 100), 50);
  CHECK_EQ_INT(td_slider_value(s), 50);
  CHECK_EQ_INT(td_slider_set_value(s, 150), TD_OK);
  CHECK_EQ_INT(td_slider_value(s), 100);
  CHECK_EQ_INT(td_slider_set_value(s, -3), TD_OK);
  CHECK_EQ_INT(td_slider_value(s), 0);

  /* Thumb geometry: square thumb travels within [x, x + w - thumb_w]. */
  CHECK_EQ_INT(td_slider_set_value(s, 0), TD_OK);
  td_rect th;
  CHECK_EQ_INT(td_slider_thumb_rect(s, &th), TD_OK);
  CHECK_EQ_INT(th.x, 0);
  CHECK_EQ_INT(th.w, TD_SLIDER_THUMB_W);
  CHECK_EQ_INT(td_slider_set_value(s, 100), TD_OK);
  CHECK_EQ_INT(td_slider_thumb_rect(s, &th), TD_OK);
  CHECK_EQ_INT(th.x, 200 - TD_SLIDER_THUMB_W);
  CHECK_EQ_INT(td_slider_set_value(s, 50), TD_OK);
  CHECK_EQ_INT(td_slider_thumb_rect(s, &th), TD_OK);
  CHECK_EQ_INT(th.x, (200 - TD_SLIDER_THUMB_W) * 50 / 100);

  /* Hit test. */
  CHECK_EQ_INT(td_slider_hit(s, 100, 4), 1);
  CHECK_EQ_INT(td_slider_hit(s, 100, 8), 0); /* bottom exclusive */

  /* A narrow track: the thumb shrinks to fit. */
  td_slider *n = td_slider_create();
  CHECK(n != NULL);
  CHECK_EQ_INT(td_slider_set_rect(n, 5, 5, 6, 4), TD_OK);
  CHECK_EQ_INT(td_slider_set_value(n, 100), TD_OK);
  CHECK_EQ_INT(td_slider_thumb_rect(n, &th), TD_OK);
  CHECK_EQ_INT(th.w, 6);
  CHECK_EQ_INT(th.x, 5);
  td_slider_destroy(n);

  /* Validation. */
  CHECK_EQ_INT(td_slider_set_rect(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_set_rect(s, 0, 0, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_rect(s, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_set_value(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_value(NULL), -1);
  CHECK_EQ_INT(td_slider_value_at(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_set_from_x(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_thumb_rect(s, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_thumb_rect(NULL, &th), TD_ERR_INVALID);
  CHECK_EQ_INT(td_slider_hit(NULL, 0, 0), 0);
  td_slider_destroy(NULL); /* NULL-safe */

  td_slider_destroy(s);
}

static void test_list(void) {
  td_list *l = td_list_create();
  CHECK(l != NULL);
  CHECK_EQ_INT(td_list_rows(l), 0);
  CHECK_EQ_INT(td_list_visible_rows(l), 0);

  CHECK_EQ_INT(td_list_set_rect(l, 0, 0, 200, 100), TD_OK);
  td_rect r;
  CHECK_EQ_INT(td_list_rect(l, &r), TD_OK);
  CHECK_EQ_INT(r.h, 100);
  CHECK_EQ_INT(td_list_set_rows(l, 10, 20), TD_OK);
  CHECK_EQ_INT(td_list_rows(l), 10);
  CHECK_EQ_INT(td_list_row_h(l), 20);
  CHECK_EQ_INT(td_list_visible_rows(l), 5); /* 100 / 20 */

  /* Row rects and view clipping (5 fit; the rest are NOTFOUND). */
  CHECK_EQ_INT(td_list_row_rect(l, 0, &r), TD_OK);
  CHECK_EQ_INT(r.y, 0);
  CHECK_EQ_INT(r.h, 20);
  CHECK_EQ_INT(td_list_row_rect(l, 4, &r), TD_OK);
  CHECK_EQ_INT(r.y, 80);
  CHECK_EQ_INT(td_list_row_rect(l, 5, &r), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_list_row_rect(l, 10, &r), TD_ERR_NOTFOUND);

  /* A partial last row is clipped. */
  CHECK_EQ_INT(td_list_set_rows(l, 10, 30), TD_OK);
  CHECK_EQ_INT(td_list_visible_rows(l), 3); /* 100 / 30 */
  CHECK_EQ_INT(td_list_row_rect(l, 3, &r), TD_OK);
  CHECK_EQ_INT(r.y, 90);
  CHECK_EQ_INT(r.h, 10); /* clipped to the list bottom */
  CHECK_EQ_INT(td_list_row_rect(l, 4, &r), TD_ERR_NOTFOUND);

  /* Hit test. */
  CHECK_EQ_INT(td_list_set_rows(l, 10, 20), TD_OK);
  CHECK_EQ_INT(td_list_hit_row(l, 10, 0), 0);
  CHECK_EQ_INT(td_list_hit_row(l, 10, 45), 2);
  CHECK_EQ_INT(td_list_hit_row(l, 199, 95), 4);
  CHECK_EQ_INT(td_list_hit_row(l, 10, 100), -1);  /* bottom exclusive */
  CHECK_EQ_INT(td_list_hit_row(l, 200, 10), -1);  /* right exclusive */
  CHECK_EQ_INT(td_list_hit_row(l, -1, 10), -1);

  /* Past the last row. */
  CHECK_EQ_INT(td_list_set_rows(l, 3, 20), TD_OK);
  CHECK_EQ_INT(td_list_hit_row(l, 10, 65), -1); /* row 3 >= rows */

  /* Validation. */
  CHECK_EQ_INT(td_list_set_rect(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_set_rect(l, 0, 0, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_set_rows(NULL, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_set_rows(l, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_rect(l, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_row_rect(l, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_row_rect(NULL, 0, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_list_hit_row(NULL, 0, 0), -1);
  CHECK_EQ_INT(td_list_visible_rows(NULL), 0);
  CHECK_EQ_INT(td_list_rows(NULL), 0);
  CHECK_EQ_INT(td_list_row_h(NULL), 0);
  td_list_destroy(NULL); /* NULL-safe */

  td_list_destroy(l);
}

static void test_popup(void) {
  td_rect r;
  /* Centred in a 1920x1080 screen. */
  CHECK_EQ_INT(td_popup_rect(1920, 1080, 380, 300, &r), TD_OK);
  CHECK_EQ_INT(r.x, (1920 - 380) / 2);
  CHECK_EQ_INT(r.y, (1080 - 300) / 2);
  CHECK_EQ_INT(r.w, 380);
  CHECK_EQ_INT(r.h, 300);

  /* Integer centring with an odd remainder. */
  CHECK_EQ_INT(td_popup_rect(101, 55, 40, 20, &r), TD_OK);
  CHECK_EQ_INT(r.x, 30); /* (101-40)/2 */
  CHECK_EQ_INT(r.y, 17); /* (55-20)/2 */

  /* The power modal is 380px wide (plan 4.6.3). */
  CHECK_EQ_INT(TD_CC_POWER_MODAL_W, 380);

  /* Validation. */
  CHECK_EQ_INT(td_popup_rect(1920, 1080, 380, 300, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_popup_rect(0, 1080, 380, 300, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_popup_rect(1920, 0, 380, 300, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_popup_rect(1920, 1080, 0, 300, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_popup_rect(1920, 1080, 380, 0, &r), TD_ERR_INVALID);
}

int main(void) {
  test_rect_contains();
  test_button();
  test_toggle();
  test_slider();
  test_list();
  test_popup();
  if (g_failures != 0) {
    fprintf(stderr, "test-widgets: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
