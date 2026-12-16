#ifndef TMOS_CLI_CORE_H
#define TMOS_CLI_CORE_H

#include <stdbool.h>
#include <stddef.h>

struct tmos_cli_stage_view {
    const char *label;
    const char *state;
    int percent;
    unsigned long serial;
};

/* Shared, color-free terminal primitives used by tmos-cli and tt-installer. */
size_t tmos_cli_text_width(const char *text, bool utf8);
size_t tmos_cli_clip(const char *source, size_t max_width, char *target,
                     size_t target_capacity, bool utf8);
void tmos_cli_draw_edge(size_t left, size_t width, bool top, bool utf8);
void tmos_cli_draw_separator(size_t left, size_t width, bool utf8);
void tmos_cli_draw_row(size_t left, size_t width, bool utf8, bool no_attr,
                       const char *left_text, const char *right_text, bool bold);
void tmos_cli_draw_stage_row(size_t left, size_t width, bool utf8, bool no_attr,
                             const char *marker, const char *label,
                             int percent, bool skipped, const char *state,
                             bool bold);
void tmos_cli_draw_progress_row(size_t left, size_t width, bool utf8,
                                const char *label, size_t completed, size_t total);
unsigned int tmos_cli_percent(unsigned long long completed,
                              unsigned long long total);
unsigned int tmos_cli_average_percent(const unsigned int *values, size_t count,
                                      unsigned int cap);
/* First stage index of the visible window in the progress table. While a step
 * is RUN it is kept (with the steps before it) on screen; once nothing runs —
 * the job finished — the window is anchored to the last stage that was touched
 * so the completed box ends on the final step instead of rewinding to the
 * first one. Before anything started every serial is 0 and the anchor is the
 * top of the list. */
size_t tmos_cli_stage_window_first(const struct tmos_cli_stage_view *stages,
                                   size_t stage_count, size_t visible);
bool tmos_cli_json_get_string(const char *line, const char *key, char *out,
                              size_t capacity);
unsigned long long tmos_cli_json_get_number(const char *line, const char *key);
bool tmos_cli_draw_progress_box(size_t rows, size_t columns, bool utf8,
                                bool no_attr, const char *title,
                                const char *elapsed,
                                const struct tmos_cli_stage_view *stages,
                                size_t stage_count, const char *notice);

#endif
