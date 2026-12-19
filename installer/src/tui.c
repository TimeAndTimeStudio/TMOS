#include "tui.h"

#include <stdlib.h>
#include <string.h>

const tui_style TUI_PLAIN = {7, 0, false};
const tui_style TUI_DIM = {8, 0, false};
const tui_style TUI_ACCENT = {14, 0, false};
const tui_style TUI_OK = {10, 0, false};
const tui_style TUI_WARN = {9, 0, false};
const tui_style TUI_PANEL = {7, 4, false};

typedef struct {
    uint32_t codepoint;
    tui_style style;
} tui_cell;

struct tui {
    int width;
    int height;
    tui_cell *cells;
    tui_cell *previous;
    bool force;
};

static tui_cell blank_cell(tui_style style)
{
    tui_cell cell;
    cell.codepoint = (uint32_t)' ';
    cell.style = style;
    return cell;
}

tui *tui_create(int width, int height)
{
    if (width < 1 || height < 1) {
        return NULL;
    }
    tui *ui = calloc(1U, sizeof(*ui));
    if (ui == NULL) {
        return NULL;
    }
    ui->cells = calloc((size_t)width * (size_t)height, sizeof(*ui->cells));
    ui->previous = calloc((size_t)width * (size_t)height, sizeof(*ui->previous));
    if (ui->cells == NULL || ui->previous == NULL) {
        free(ui->cells);
        free(ui->previous);
        free(ui);
        return NULL;
    }
    ui->width = width;
    ui->height = height;
    ui->force = true;
    tui_clear(ui, TUI_PLAIN);
    return ui;
}

void tui_free(tui *ui)
{
    if (ui == NULL) {
        return;
    }
    free(ui->cells);
    free(ui->previous);
    free(ui);
}

int tui_width(const tui *ui)
{
    return ui != NULL ? ui->width : 0;
}

int tui_height(const tui *ui)
{
    return ui != NULL ? ui->height : 0;
}

void tui_resize(tui *ui, int width, int height)
{
    if (ui == NULL || width < 1 || height < 1) {
        return;
    }
    tui_cell *cells = calloc((size_t)width * (size_t)height, sizeof(*cells));
    tui_cell *previous =
        calloc((size_t)width * (size_t)height, sizeof(*previous));
    if (cells == NULL || previous == NULL) {
        free(cells);
        free(previous);
        return;
    }
    free(ui->cells);
    free(ui->previous);
    ui->cells = cells;
    ui->previous = previous;
    ui->width = width;
    ui->height = height;
    ui->force = true;
    tui_clear(ui, TUI_PLAIN);
}

void tui_clear(tui *ui, tui_style style)
{
    if (ui == NULL) {
        return;
    }
    tui_cell blank = blank_cell(style);
    size_t count = (size_t)ui->width * (size_t)ui->height;
    for (size_t i = 0U; i < count; i++) {
        ui->cells[i] = blank;
    }
}

void tui_fill(tui *ui, int x, int y, int width, int height, tui_style style)
{
    if (ui == NULL) {
        return;
    }
    for (int row = y; row < y + height; row++) {
        for (int col = x; col < x + width; col++) {
            tui_put(ui, col, row, (uint32_t)' ', style);
        }
    }
}

void tui_put(tui *ui, int x, int y, uint32_t codepoint, tui_style style)
{
    if (ui == NULL || x < 0 || y < 0 || x >= ui->width || y >= ui->height) {
        return;
    }
    tui_cell *cell = &ui->cells[(size_t)y * (size_t)ui->width + (size_t)x];
    cell->codepoint = codepoint;
    cell->style = style;
}

void tui_text(tui *ui, int x, int y, const char *text, tui_style style)
{
    if (ui == NULL || text == NULL) {
        return;
    }
    int col = x;
    const unsigned char *cursor = (const unsigned char *)text;
    while (*cursor != '\0') {
        uint32_t cp = *cursor;
        if (cp < 0x80U) {
            cursor++;
        } else if ((cp & 0xE0U) == 0xC0U && cursor[1] != '\0') {
            cp = ((cp & 0x1FU) << 6) | (cursor[1] & 0x3FU);
            cursor += 2;
        } else if ((cp & 0xF0U) == 0xE0U && cursor[1] != '\0' &&
                   cursor[2] != '\0') {
            cp = ((cp & 0x0FU) << 12) | ((cursor[1] & 0x3FU) << 6) |
                 (cursor[2] & 0x3FU);
            cursor += 3;
        } else if ((cp & 0xF8U) == 0xF0U && cursor[1] != '\0' &&
                   cursor[2] != '\0' && cursor[3] != '\0') {
            cp = ((cp & 0x07U) << 18) | ((cursor[1] & 0x3FU) << 12) |
                 ((cursor[2] & 0x3FU) << 6) | (cursor[3] & 0x3FU);
            cursor += 4;
        } else {
            cp = (uint32_t)'?';
            cursor++;
        }
        tui_put(ui, col, y, cp, style);
        col++;
    }
}

void tui_hline(tui *ui, int x, int y, int width, tui_style style)
{
    for (int i = 0; i < width; i++) {
        tui_put(ui, x + i, y, (uint32_t)'-', style);
    }
}

void tui_box(tui *ui, int x, int y, int width, int height, tui_style style)
{
    if (width < 2 || height < 2) {
        return;
    }
    for (int i = 0; i < width; i++) {
        tui_put(ui, x + i, y, (uint32_t)'-', style);
        tui_put(ui, x + i, y + height - 1, (uint32_t)'-', style);
    }
    for (int i = 0; i < height; i++) {
        tui_put(ui, x, y + i, (uint32_t)'|', style);
        tui_put(ui, x + width - 1, y + i, (uint32_t)'|', style);
    }
    tui_put(ui, x, y, (uint32_t)'+', style);
    tui_put(ui, x + width - 1, y, (uint32_t)'+', style);
    tui_put(ui, x, y + height - 1, (uint32_t)'+', style);
    tui_put(ui, x + width - 1, y + height - 1, (uint32_t)'+', style);
}

int tui_progress(tui *ui, int x, int y, int width, unsigned percent,
                 tui_style style)
{
    if (width < 2) {
        width = 2;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    int inner = width - 2;
    int filled = (int)(((unsigned)inner * percent) / 100U);
    tui_put(ui, x, y, (uint32_t)'[', style);
    for (int i = 0; i < inner; i++) {
        tui_put(ui, x + 1 + i, y, (uint32_t)(i < filled ? '#' : '-'), style);
    }
    tui_put(ui, x + width - 1, y, (uint32_t)']', style);
    char label[8];
    (void)snprintf(label, sizeof(label), "%3u%%", percent);
    tui_text(ui, x + width + 1, y, label, style);
    return x + width + 1 + (int)strlen(label);
}

void tui_force_redraw(tui *ui)
{
    if (ui == NULL) {
        return;
    }
    ui->force = true;
}

static void emit_style(FILE *out, tui_style style)
{
    if (style.bold) {
        (void)fprintf(out, "\033[1;");
    } else {
        (void)fprintf(out, "\033[0;");
    }
    if (style.fg < 8U) {
        (void)fprintf(out, "%u;", 30U + (unsigned)style.fg);
    } else {
        (void)fprintf(out, "%u;", 90U + (unsigned)style.fg - 8U);
    }
    if (style.bg < 8U) {
        (void)fprintf(out, "%um", 40U + (unsigned)style.bg);
    } else {
        (void)fprintf(out, "%um", 100U + (unsigned)style.bg - 8U);
    }
}

static void emit_codepoint(FILE *out, uint32_t cp)
{
    if (cp < 0x80U) {
        (void)fputc((int)cp, out);
    } else if (cp < 0x800U) {
        (void)fputc((int)(0xC0U | (cp >> 6)), out);
        (void)fputc((int)(0x80U | (cp & 0x3FU)), out);
    } else if (cp < 0x10000U) {
        (void)fputc((int)(0xE0U | (cp >> 12)), out);
        (void)fputc((int)(0x80U | ((cp >> 6) & 0x3FU)), out);
        (void)fputc((int)(0x80U | (cp & 0x3FU)), out);
    } else {
        (void)fputc((int)(0xF0U | (cp >> 18)), out);
        (void)fputc((int)(0x80U | ((cp >> 12) & 0x3FU)), out);
        (void)fputc((int)(0x80U | ((cp >> 6) & 0x3FU)), out);
        (void)fputc((int)(0x80U | (cp & 0x3FU)), out);
    }
}

void tui_flush(tui *ui, FILE *out)
{
    if (ui == NULL || out == NULL) {
        return;
    }
    (void)fputs("\033[?25l", out);
    int cursor_x = -1;
    int cursor_y = -1;
    tui_style current = TUI_PLAIN;
    bool style_set = false;
    for (int y = 0; y < ui->height; y++) {
        for (int x = 0; x < ui->width; x++) {
            size_t index = (size_t)y * (size_t)ui->width + (size_t)x;
            tui_cell next = ui->cells[index];
            tui_cell old = ui->previous[index];
            if (!ui->force && old.codepoint == next.codepoint &&
                old.style.fg == next.style.fg &&
                old.style.bg == next.style.bg &&
                old.style.bold == next.style.bold) {
                continue;
            }
            if (cursor_x != x || cursor_y != y) {
                (void)fprintf(out, "\033[%d;%dH", y + 1, x + 1);
            }
            if (!style_set || current.fg != next.style.fg ||
                current.bg != next.style.bg ||
                current.bold != next.style.bold) {
                emit_style(out, next.style);
                current = next.style;
                style_set = true;
            }
            emit_codepoint(out, next.codepoint);
            ui->previous[index] = next;
            cursor_x = x + 1;
            cursor_y = y;
        }
    }
    (void)fputs("\033[0m\033[?25h", out);
    (void)fflush(out);
    ui->force = false;
}

tui_screen *tui_screen_push(tui_screen *parent, int width, int height,
                            const char *title)
{
    tui_screen *screen = calloc(1U, sizeof(*screen));
    if (screen == NULL) {
        return NULL;
    }
    screen->buffer = tui_create(width, height);
    if (screen->buffer == NULL) {
        free(screen);
        return NULL;
    }
    screen->parent = parent;
    if (title != NULL) {
        (void)snprintf(screen->title, sizeof(screen->title), "%s", title);
    }
    return screen;
}

tui_screen *tui_screen_pop(tui_screen *screen)
{
    if (screen == NULL) {
        return NULL;
    }
    tui_screen *parent = screen->parent;
    tui_free(screen->buffer);
    free(screen);
    return parent;
}

tui *tui_screen_buffer(tui_screen *screen)
{
    return screen != NULL ? screen->buffer : NULL;
}

void tui_screen_frame(tui_screen *screen, tui_style frame)
{
    if (screen == NULL || screen->buffer == NULL) {
        return;
    }
    tui *ui = screen->buffer;
    tui_clear(ui, TUI_PLAIN);
    tui_box(ui, 0, 0, tui_width(ui), tui_height(ui), frame);
    tui_text(ui, 2, 1, screen->title, TUI_ACCENT);
    tui_hline(ui, 1, 2, tui_width(ui) - 2, frame);
}

void tui_list_draw(tui *ui, int x, int y, int width, const char *const *items,
                   size_t count, int selected, tui_style normal,
                   tui_style active)
{
    if (ui == NULL || items == NULL) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        tui_style style = ((int)i == selected) ? active : normal;
        if ((int)i == selected) {
            tui_fill(ui, x - 1, y + (int)i, width + 1, 1, style);
        }
        tui_text(ui, x, y + (int)i, items[i], style);
    }
}

void tui_field_draw(tui *ui, int x, int y, int width, const char *label,
                    const char *value, bool focused, tui_style normal,
                    tui_style active)
{
    if (ui == NULL) {
        return;
    }
    tui_text(ui, x, y, label, TUI_DIM);
    tui_fill(ui, x, y + 1, width, 1, focused ? active : normal);
    tui_text(ui, x + 1, y + 1, value != NULL ? value : "",
             focused ? TUI_PLAIN : normal);
}
