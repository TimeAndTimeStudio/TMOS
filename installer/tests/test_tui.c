#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tui.h"

static char *flush_text(tui *ui, size_t *length)
{
    FILE *out = tmpfile();
    assert(out != NULL);
    tui_flush(ui, out);
    long size = ftell(out);
    assert(size >= 0);
    rewind(out);
    char *buffer = malloc((size_t)size + 1U);
    assert(buffer != NULL);
    size_t read = fread(buffer, 1U, (size_t)size, out);
    buffer[read] = '\0';
    fclose(out);
    if (length != NULL) {
        *length = read;
    }
    return buffer;
}

int main(void)
{
    tui *ui = tui_create(20, 5);
    assert(ui != NULL);
    assert(tui_width(ui) == 20);
    assert(tui_height(ui) == 5);
    tui_clear(ui, TUI_PLAIN);
    tui_text(ui, 2, 1, "Hello", TUI_ACCENT);
    tui_box(ui, 0, 0, 20, 5, TUI_DIM);
    tui_progress(ui, 2, 3, 10, 50U, TUI_OK);

    size_t length = 0;
    char *first = flush_text(ui, &length);
    assert(length > 0U);
    assert(strstr(first, "Hello") != NULL);
    assert(strstr(first, "50%") != NULL);
    free(first);

    /* Nothing changed: the diff renderer must emit no cell text. */
    char *second = flush_text(ui, &length);
    assert(strstr(second, "Hello") == NULL);
    free(second);

    /* One changed cell is repainted, the rest stays untouched. */
    tui_put(ui, 3, 1, (uint32_t)'X', TUI_WARN);
    char *third = flush_text(ui, &length);
    assert(strstr(third, "X") != NULL);
    assert(strstr(third, "Hello") == NULL);
    free(third);

    /* Resize keeps the API usable and forces a full frame. */
    tui_resize(ui, 10, 3);
    assert(tui_width(ui) == 10);
    tui_text(ui, 0, 0, "resized", TUI_PLAIN);
    char *fourth = flush_text(ui, &length);
    assert(strstr(fourth, "resized") != NULL);
    free(fourth);

    /* Screen stack + widgets. */
    tui_screen *root = tui_screen_push(NULL, 40, 12, "Root");
    tui_screen *child = tui_screen_push(root, 40, 12, "Child");
    assert(root != NULL && child != NULL);
    assert(tui_screen_buffer(child) != NULL);
    tui_screen_frame(child, TUI_ACCENT);
    static const char *const items[] = {"one", "two", "three"};
    tui_list_draw(tui_screen_buffer(child), 3, 4, 20, items, 3, 1,
                  TUI_PLAIN, TUI_ACCENT);
    tui_field_draw(tui_screen_buffer(child), 3, 8, 20, "Name", "TMOS", true,
                   TUI_PLAIN, TUI_ACCENT);
    char *frame = flush_text(tui_screen_buffer(child), &length);
    assert(strstr(frame, "Child") != NULL);
    assert(strstr(frame, "two") != NULL);
    assert(strstr(frame, "TMOS") != NULL);
    free(frame);
    child = tui_screen_pop(child);
    assert(child == root);
    root = tui_screen_pop(root);
    assert(root == NULL);

    tui_free(ui);
    (void)printf("test-tui: ok\n");
    return 0;
}