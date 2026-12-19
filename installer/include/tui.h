#ifndef TT_TUI_H
#define TT_TUI_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* Minimal cell-based terminal UI used by the installer.
 *
 * The caller owns one tui instance per screen, draws into an absolute cell
 * buffer and calls tui_flush() once per frame.  Frames are diffed against the
 * previous flush, so old wizard text and boot messages cannot scroll into the
 * current screen.
 */

typedef struct {
    uint8_t fg; /* ANSI 0..15 */
    uint8_t bg; /* ANSI 0..15 */
    bool bold;
} tui_style;

extern const tui_style TUI_PLAIN;
extern const tui_style TUI_DIM;
extern const tui_style TUI_ACCENT;
extern const tui_style TUI_OK;
extern const tui_style TUI_WARN;
extern const tui_style TUI_PANEL;

typedef struct tui tui;

tui *tui_create(int width, int height);
void tui_free(tui *ui);

int tui_width(const tui *ui);
int tui_height(const tui *ui);
void tui_resize(tui *ui, int width, int height);

void tui_clear(tui *ui, tui_style style);
void tui_fill(tui *ui, int x, int y, int width, int height, tui_style style);
void tui_put(tui *ui, int x, int y, uint32_t codepoint, tui_style style);
void tui_text(tui *ui, int x, int y, const char *text, tui_style style);
void tui_box(tui *ui, int x, int y, int width, int height, tui_style style);
void tui_hline(tui *ui, int x, int y, int width, tui_style style);
/* 0..100; draws a bracketed bar. Returns the x coordinate after the bar. */
int tui_progress(tui *ui, int x, int y, int width, unsigned percent,
                 tui_style style);

/* ---- screen stack and simple widgets -------------------------------- */

typedef struct tui_screen {
    struct tui_screen *parent;
    tui *buffer;
    char title[48];
} tui_screen;

tui_screen *tui_screen_push(tui_screen *parent, int width, int height,
                            const char *title);
tui_screen *tui_screen_pop(tui_screen *screen);
tui *tui_screen_buffer(tui_screen *screen);
void tui_screen_frame(tui_screen *screen, tui_style frame);
void tui_list_draw(tui *ui, int x, int y, int width, const char *const *items,
                   size_t count, int selected, tui_style normal,
                   tui_style active);
void tui_field_draw(tui *ui, int x, int y, int width, const char *label,
                    const char *value, bool focused, tui_style normal,
                    tui_style active);

/* Repaint every cell on the next flush (used after a console clear). */
void tui_force_redraw(tui *ui);
void tui_flush(tui *ui, FILE *out);

#endif