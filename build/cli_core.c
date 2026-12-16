#define _XOPEN_SOURCE 700
#include "cli_core.h"

#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>

size_t tmos_cli_text_width(const char *text, bool utf8)
{
    size_t width = 0U;
    const char *cursor = text == NULL ? "" : text;
    mbstate_t state = {0};
    while (*cursor != '\0') {
        wchar_t character;
        size_t bytes;
        int cells;
        if (!utf8) {
            unsigned char byte = (unsigned char)*cursor;
            if (byte >= 0x80U) {
                if ((byte & 0xC0U) == 0x80U) { cursor++; continue; }
                character = L'?';
                bytes = 1U;
            } else {
                character = (wchar_t)byte;
                bytes = 1U;
            }
            cells = 1;
        } else {
            bytes = mbrtowc(&character, cursor, (size_t)-1, &state);
            if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0U) {
                character = L'?';
                bytes = 1U;
                cells = 1;
                (void)memset(&state, 0, sizeof(state));
            } else {
                cells = wcwidth(character);
                if (cells < 0) cells = 1;
            }
        }
        width += (size_t)cells;
        cursor += bytes;
    }
    return width;
}

size_t tmos_cli_clip(const char *source, size_t max_width, char *target,
                     size_t target_capacity, bool utf8)
{
    size_t used = 0U;
    size_t width = 0U;
    const char *cursor = source == NULL ? "" : source;
    mbstate_t state = {0};
    if (target_capacity == 0U) return 0U;
    while (*cursor != '\0' && width < max_width) {
        wchar_t character;
        size_t bytes;
        int cells;
        if (!utf8) {
            unsigned char byte = (unsigned char)*cursor;
            if (byte >= 0x80U) {
                if ((byte & 0xC0U) == 0x80U) { cursor++; continue; }
                character = L'?'; bytes = 1U;
            } else { character = (wchar_t)byte; bytes = 1U; }
            cells = 1;
        } else {
            bytes = mbrtowc(&character, cursor, (size_t)-1, &state);
            if (bytes == (size_t)-1 || bytes == (size_t)-2 || bytes == 0U) {
                character = L'?'; bytes = 1U; cells = 1;
                (void)memset(&state, 0, sizeof(state));
            } else {
                cells = wcwidth(character);
                if (cells < 0) cells = 1;
            }
        }
        if (width + (size_t)cells > max_width || used + bytes >= target_capacity) break;
        if (utf8) (void)memcpy(target + used, cursor, bytes);
        else target[used] = character >= 0x20 && character <= 0x7e ? (char)character : '?';
        used += utf8 ? bytes : 1U;
        width += (size_t)cells;
        cursor += bytes;
    }
    target[used] = '\0';
    return width;
}

static const char *vertical(bool utf8) { return utf8 ? "│" : "|"; }
static FILE *box_output;

static FILE *drawing_output(void)
{
    return box_output == NULL ? stdout : box_output;
}

void tmos_cli_draw_edge(size_t left, size_t width, bool top, bool utf8)
{
    FILE *out = drawing_output();
    const char *start = utf8 ? (top ? "┌" : "└") : "+";
    const char *end = utf8 ? (top ? "┐" : "┘") : "+";
    const char *fill = utf8 ? "─" : "-";
    (void)fprintf(out, "%*s%s", (int)left, "", start);
    for (size_t i = 0U; i + 2U < width; i++) (void)fputs(fill, out);
    (void)fprintf(out, "%s\n", end);
}

void tmos_cli_draw_separator(size_t left, size_t width, bool utf8)
{
    FILE *out = drawing_output();
    const char *start = utf8 ? "├" : "+";
    const char *end = utf8 ? "┤" : "+";
    const char *fill = utf8 ? "─" : "-";
    (void)fprintf(out, "%*s%s", (int)left, "", start);
    for (size_t i = 0U; i + 2U < width; i++) (void)fputs(fill, out);
    (void)fprintf(out, "%s\n", end);
}

void tmos_cli_draw_row(size_t left, size_t width, bool utf8, bool no_attr,
                       const char *left_text, const char *right_text, bool bold)
{
    FILE *out = drawing_output();
    size_t inner = width > 4U ? width - 4U : 0U;
    char left_clip[2048];
    char right_clip[512];
    size_t left_width = tmos_cli_clip(left_text, inner, left_clip, sizeof(left_clip), utf8);
    size_t remaining = inner > left_width ? inner - left_width : 0U;
    size_t right_width = tmos_cli_clip(right_text, remaining, right_clip, sizeof(right_clip), utf8);
    size_t gap = inner - left_width - right_width;
    (void)fprintf(out, "%*s%s ", (int)left, "", vertical(utf8));
    if (bold && !no_attr) (void)fputs("\033[1m", out);
    (void)fputs(left_clip, out);
    if (bold && !no_attr) (void)fputs("\033[0m", out);
    while (gap-- > 0U) (void)fputc(' ', out);
    if (bold && !no_attr) (void)fputs("\033[1m", out);
    (void)fputs(right_clip, out);
    if (bold && !no_attr) (void)fputs("\033[0m", out);
    (void)fprintf(out, " %s\n", vertical(utf8));
}

void tmos_cli_draw_stage_row(size_t left, size_t width, bool utf8, bool no_attr,
                             const char *marker, const char *label,
                             int percent, bool skipped, const char *state,
                             bool bold)
{
    FILE *out = drawing_output();
    size_t inner = width > 4U ? width - 4U : 0U;
    char prefix[16];
    char progress[48];
    char clipped_label[2048];
    char status[16];
    size_t prefix_width, progress_width, label_width;
    (void)snprintf(prefix, sizeof(prefix), "%s ", marker == NULL ? "[ ]" : marker);
    (void)snprintf(status, sizeof(status), "%s", state == NULL ? "TODO" : state);
    if (skipped) (void)snprintf(progress, sizeof(progress), "--%%");
    else {
        unsigned int filled = percent >= 100 ? 12U : (unsigned int)(percent * 12 / 100);
        size_t pos = 0U;
        progress[pos++] = '[';
        for (unsigned int i = 0U; i < 12U; i++) progress[pos++] = i < filled ? '#' : '-';
        progress[pos++] = ']';
        progress[pos++] = ' ';
        char pct[8];
        (void)snprintf(pct, sizeof(pct), " %3d%%", percent);
        for (size_t i = 0U; pct[i] != '\0' && pos + 1U < sizeof(progress); i++)
            progress[pos++] = pct[i];
        progress[pos] = '\0';
    }
    prefix_width = tmos_cli_text_width(prefix, utf8);
    progress_width = tmos_cli_text_width(progress, utf8);
    /* Keep the label, progress bar, and state in fixed columns on every row.
     * The bar uses a fixed-width field even for SKIP ("--%"), so updates
     * cannot make the bars drift as percentages change. */
    const size_t progress_slot = 20U;
    const size_t status_slot = 4U;
    size_t label_slot = inner > prefix_width + progress_slot + status_slot + 2U
        ? inner - prefix_width - progress_slot - status_slot - 2U : 0U;
    label_width = tmos_cli_clip(label, label_slot, clipped_label, sizeof(clipped_label), utf8);
    (void)fprintf(out, "%*s%s %s", (int)left, "", vertical(utf8), prefix);
    if (bold && !no_attr) (void)fputs("\033[1m", out);
    (void)fputs(clipped_label, out);
    if (bold && !no_attr) (void)fputs("\033[0m", out);
    for (size_t i = label_width; i < label_slot; i++) (void)fputc(' ', out);
    (void)fputc(' ', out);
    (void)fputs(progress, out);
    for (size_t i = progress_width; i < progress_slot; i++) (void)fputc(' ', out);
    (void)fputc(' ', out);
    if (bold && !no_attr) (void)fputs("\033[1m", out);
    (void)fprintf(out, "%*s", (int)status_slot, status);
    if (bold && !no_attr) (void)fputs("\033[0m", out);
    (void)fprintf(out, " %s\n", vertical(utf8));
}

void tmos_cli_draw_progress_row(size_t left, size_t width, bool utf8,
                                const char *label, size_t completed, size_t total)
{
    FILE *out = drawing_output();
    size_t inner = width > 4U ? width - 4U : 0U;
    const size_t bar_cells = 12U;
    const size_t progress_width = 19U;
    size_t percent = total == 0U ? 0U : completed * 100U / total;
    if (percent > 100U) percent = 100U;
    size_t filled = bar_cells * percent / 100U;
    char progress[32];
    size_t pos = 0U;
    progress[pos++] = '[';
    for (size_t i = 0U; i < bar_cells; i++) progress[pos++] = i < filled ? '#' : '-';
    progress[pos++] = ']';
    progress[pos++] = ' ';
    (void)snprintf(progress + pos, sizeof(progress) - pos, "%3zu%%", percent);

    char count[32];
    (void)snprintf(count, sizeof(count), "%zu/%zu", completed, total);
    size_t count_width = tmos_cli_text_width(count, utf8);
    /* Match the progress column reserved by tmos_cli_draw_stage_row(). */
    size_t label_slot = inner > 25U ? inner - 25U : 0U;
    if (label_slot + progress_width + count_width > inner) {
        size_t overflow = label_slot + progress_width + count_width - inner;
        label_slot = label_slot > overflow ? label_slot - overflow : 0U;
    }
    char clipped[2048];
    size_t label_width = tmos_cli_clip(label, label_slot, clipped, sizeof(clipped), utf8);
    size_t shown_progress_width = tmos_cli_text_width(progress, utf8);
    size_t gap = inner > label_slot + shown_progress_width + count_width
        ? inner - label_slot - shown_progress_width - count_width : 0U;
    (void)fprintf(out, "%*s%s ", (int)left, "", vertical(utf8));
    (void)fputs(clipped, out);
    for (size_t i = label_width; i < label_slot; i++) (void)fputc(' ', out);
    (void)fputs(progress, out);
    while (gap-- > 0U) (void)fputc(' ', out);
    (void)fprintf(out, "%s %s\n", count, vertical(utf8));
}

unsigned int tmos_cli_percent(unsigned long long completed, unsigned long long total)
{
    if (total == 0ULL) return 0U;
    if (completed >= total) return 100U;
    return (unsigned int)((completed * 100ULL) / total);
}

unsigned int tmos_cli_average_percent(const unsigned int *values, size_t count,
                                      unsigned int cap)
{
    if (values == NULL || count == 0U) return 0U;
    unsigned long long sum = 0ULL;
    for (size_t i = 0U; i < count; i++) sum += values[i];
    unsigned int average = (unsigned int)(sum / count);
    return average > cap ? cap : average;
}

size_t tmos_cli_stage_window_first(const struct tmos_cli_stage_view *stages,
                                   size_t stage_count, size_t visible)
{
    size_t active = 0U;
    size_t last_done = 0U;
    bool has_active = false;
    bool has_done = false;
    for (size_t i = 0U; i < stage_count; i++) {
        const char *state = stages[i].state == NULL ? "TODO" : stages[i].state;
        if (strcmp(state, "RUN") == 0 || strcmp(state, "FAIL") == 0) {
            has_active = true;
            active = i;
        } else if (strcmp(state, "DONE") == 0 || strcmp(state, "SKIP") == 0) {
            has_done = true;
            last_done = i;
        }
    }
    /* Keep the active RUN/FAIL stage (or the latest DONE stage + 1 upcoming row)
     * visible inside the window regardless of event serial ordering. */
    size_t anchor = has_active ? active : (has_done ? last_done : 0U);
    size_t target_end = anchor + 2U;
    if (target_end > stage_count) target_end = stage_count;
    size_t first = stage_count > visible && target_end > visible
        ? target_end - visible : 0U;
    if (first + visible > stage_count && stage_count > visible)
        first = stage_count - visible;
    return first;
}

bool tmos_cli_json_get_string(const char *line, const char *key, char *out,
                              size_t capacity)
{
    char needle[128];
    (void)snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(line, needle);
    if (p == NULL || capacity == 0U) {
        if (capacity > 0U) out[0] = '\0';
        return false;
    }
    p += strlen(needle);
    while (*p == ' ' || *p == '\t') p++;
    if (*p++ != ':') { out[0] = '\0'; return false; }
    while (*p == ' ' || *p == '\t') p++;
    if (*p++ != '"') { out[0] = '\0'; return false; }
    size_t used = 0U;
    while (*p != '\0' && *p != '"' && used + 1U < capacity) {
        if (*p == '\\' && p[1] != '\0') {
            p++;
            switch (*p) {
            case 'n': out[used++] = '\n'; break;
            case 'r': out[used++] = '\r'; break;
            case 't': out[used++] = '\t'; break;
            case 'b': out[used++] = '\b'; break;
            case 'f': out[used++] = '\f'; break;
            default: out[used++] = *p; break;
            }
            p++;
        } else out[used++] = *p++;
    }
    out[used] = '\0';
    return true;
}

unsigned long long tmos_cli_json_get_number(const char *line, const char *key)
{
    char needle[128];
    (void)snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(line, needle);
    if (p == NULL || (p = strchr(p, ':')) == NULL) return 0ULL;
    while (*++p == ' ' || *p == '\t') {}
    if (*p == '-') return 0ULL;
    char *end = NULL;
    unsigned long long value = strtoull(p, &end, 10);
    return end != p ? value : 0ULL;
}

bool tmos_cli_draw_progress_box(size_t rows, size_t columns, bool utf8,
                                bool no_attr, const char *title,
                                const char *elapsed,
                                const struct tmos_cli_stage_view *stages,
                                size_t stage_count, const char *notice)
{
    if (rows < 14U || columns < 64U) return false;
    char *frame = NULL;
    size_t frame_length = 0U;
    FILE *stream = open_memstream(&frame, &frame_length);
    if (stream == NULL) return false;
    box_output = stream;
    /* Hide the cursor before any frame positioning or text is emitted. */
    (void)fputs("\033[?25l", stream);
    size_t width = columns - 2U;
    if (width > 72U) width = 72U;
    size_t left = columns > width ? (columns - width) / 2U : 0U;
    /* Reserve a terminal row for the completion prompt without changing the
     * table's height when the job finishes. */
    size_t visible = rows > 9U ? rows - 9U : 1U;
    if (visible > stage_count) visible = stage_count;
    if (visible == 0U) visible = 1U;
    size_t completed = 0U;
    for (size_t i = 0U; i < stage_count; i++) {
        const char *state = stages[i].state == NULL ? "TODO" : stages[i].state;
        if (strcmp(state, "DONE") == 0 || strcmp(state, "SKIP") == 0) completed++;
    }
    size_t first = tmos_cli_stage_window_first(stages, stage_count, visible);
    (void)fputs("\033[H", stream);
    size_t box_rows = visible + 7U;
    size_t top = rows > box_rows ? (rows - box_rows) / 2U : 0U;
    for (size_t i = 0U; i < top; i++) (void)fputc('\n', stream);
    tmos_cli_draw_edge(left, width, true, utf8);
    tmos_cli_draw_row(left, width, utf8, no_attr, title, elapsed, true);
    tmos_cli_draw_separator(left, width, utf8);
    tmos_cli_draw_progress_row(left, width, utf8, "Progress", completed, stage_count);
    tmos_cli_draw_separator(left, width, utf8);
    tmos_cli_draw_row(left, width, utf8, no_attr, "STEP / PROGRESS", "STATE", false);
    if (stage_count == 0U) {
        tmos_cli_draw_stage_row(left, width, utf8, no_attr, "[ ]",
                                "Waiting for installation steps", 0, false, "TODO", false);
    } else {
        for (size_t i = first; i < first + visible; i++) {
            const char *state = stages[i].state == NULL ? "TODO" : stages[i].state;
            const char *marker = strcmp(state, "DONE") == 0 ? "[+]" :
                strcmp(state, "FAIL") == 0 ? "[x]" :
                strcmp(state, "RUN") == 0 || strcmp(state, "SKIP") == 0 ? "[-]" : "[ ]";
            int percent = stages[i].percent;
            tmos_cli_draw_stage_row(left, width, utf8, no_attr, marker,
                stages[i].label == NULL ? "" : stages[i].label,
                percent < 0 ? 0 : percent, percent < 0, state,
                strcmp(state, "RUN") == 0 || strcmp(state, "FAIL") == 0);
        }
    }
    tmos_cli_draw_edge(left, width, false, utf8);
    if (notice != NULL && notice[0] != '\0') {
        char clipped_notice[512];
        size_t notice_width = tmos_cli_clip(notice, width, clipped_notice,
                                             sizeof(clipped_notice), utf8);
        size_t notice_left = left + (width > notice_width
            ? (width - notice_width) / 2U : 0U);
        size_t notice_row = top + box_rows + 2U;
        if (notice_row > rows) notice_row = rows;
        (void)fprintf(stream, "\033[%zu;%zuH\033[2K%s", notice_row,
                      notice_left + 1U, clipped_notice);
    }
    /* Keep the cursor hidden while the box owns the screen: re-showing it
     * after every frame made the cursor blink at the bottom row for the whole
     * build. Moving with CUP avoids a newline that would scroll the terminal.
     * Visibility is restored exactly once by leave_box_screen() when the box
     * closes (or on interrupt). */
    (void)fprintf(stream, "\033[%zu;1H", rows);
    (void)fflush(stream);
    box_output = NULL;
    (void)fclose(stream);
    if (frame != NULL) {
        size_t written = 0U;
        while (written < frame_length) {
            ssize_t count = write(STDOUT_FILENO, frame + written, frame_length - written);
            if (count > 0) written += (size_t)count;
            else if (count < 0 && errno == EINTR) continue;
            else break;
        }
        free(frame);
    }
    return true;
}
