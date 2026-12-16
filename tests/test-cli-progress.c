/* Exercise the event model itself, independent of screen refresh throttling. */
#define main tmos_cli_program_main
#include "../build/tmos-cli.c"
#undef main
#include <assert.h>

static void stage_event(struct model *model, const char *id, const char *parent,
                        const char *state)
{
    char line[EVENT_LINE];
    (void)snprintf(line, sizeof(line),
        "{\"kind\":\"stage\",\"id\":\"%s\",\"parent\":\"%s\",\"label\":\"%s\",\"state\":\"%s\"}",
        id, parent, id, state);
    apply_event(model, line);
}

static void phase_counter_event(struct model *model, const char *stage,
                                unsigned int index, unsigned int completed,
                                unsigned int total, unsigned int weight)
{
    char line[EVENT_LINE];
    (void)snprintf(line, sizeof(line),
        "{\"kind\":\"phase\",\"stage_id\":\"%s\",\"phase_id\":\"phase-%u\",\"label\":\"Phase %u\",\"weight\":%u}",
        stage, index, index, weight);
    apply_event(model, line);
    (void)snprintf(line, sizeof(line),
        "{\"kind\":\"progress\",\"stage_id\":\"%s\",\"phase_id\":\"phase-%u\",\"completed\":%u,\"total\":%u,\"source\":\"counter\"}",
        stage, index, completed, total);
    apply_event(model, line);
}

static void phase_event(struct model *model, const char *stage, unsigned int index,
                        unsigned int completed, unsigned int weight)
{
    phase_counter_event(model, stage, index, completed, 100U, weight);
}

static int replay(const char *path)
{
    FILE *file = fopen(path, "r");
    if (file == NULL) return 2;
    struct model *model = calloc(1U, sizeof(*model));
    assert(model != NULL);
    model->replay = true;
    int previous[MAX_STAGES] = {0};
    size_t regressions = 0U;
    char line[EVENT_LINE];
    while (fgets(line, sizeof(line), file) != NULL) {
        apply_event(model, line);
        for (size_t i = 0U; i < model->count; i++) {
            struct stage *stage = &model->stages[i];
            if (!stage->planned) continue;
            int percent = stage_progress(model, stage);
            if (percent < 0) continue;
            if (percent < previous[i]) {
                (void)printf("REGRESSION %s: %d -> %d after %s", stage->id,
                             previous[i], percent, line);
                regressions++;
            }
            previous[i] = percent;
        }
    }
    for (size_t i = 0U; i < model->count; i++)
        if (model->stages[i].planned)
            (void)printf("%s %d%% %s\n", model->stages[i].id,
                         previous[i], model->stages[i].state);
    (void)printf("regressions=%zu plan_errors=%zu\n", regressions, model->plan_errors);
    int status = regressions == 0U && model->plan_errors == 0U ? 0 : 1;
    (void)fclose(file);
    free(model);
    return status;
}

int main(int argc, char **argv)
{
    if (argc == 2) return replay(argv[1]);
    struct model *model = calloc(1U, sizeof(*model));
    assert(model != NULL);
    stage_event(model, "root", "", "RUN");
    stage_event(model, "usb", "root", "RUN");
    struct stage *root = find_stage(model, "root", false);
    struct stage *usb = find_stage(model, "usb", false);
    apply_event(model, "{\"kind\":\"phase\",\"stage_id\":\"root\",\"phase_id\":\"wrapper\",\"label\":\"bash\",\"automatic\":true,\"weight\":1}");
    apply_event(model, "{\"kind\":\"progress\",\"stage_id\":\"root\",\"phase_id\":\"wrapper\",\"completed\":100,\"total\":100,\"source\":\"dnf5\"}");
    for (unsigned int i = 0U; i < 6U; i++) phase_event(model, "usb", i, 0U, 1U);
    assert(stage_progress(model, root) == 0);
    stage_event(model, "dependency", "usb", "DONE");
    assert(stage_progress(model, root) == 0);
    phase_event(model, "usb", 0U, 100U, 1U);
    assert(stage_progress(model, root) == 16);
    for (unsigned int i = 1U; i < 6U; i++) {
        char id[32]; (void)snprintf(id, sizeof(id), "helper-%u", i);
        stage_event(model, id, "usb", "RUN");
        assert(stage_progress(model, root) == (int)(i * 100U / 6U));
        stage_event(model, id, "usb", "DONE");
        assert(stage_progress(model, root) == (int)(i * 100U / 6U));
        phase_event(model, "usb", i, 100U, 1U);
    }
    assert(stage_progress(model, usb) == 99);
    stage_event(model, "cleanup", "usb", "FAIL");
    assert(stage_progress(model, usb) == 99);
    stage_event(model, "usb", "root", "FAIL");
    assert(stage_progress(model, usb) == 99);
    free(model);

    model = calloc(1U, sizeof(*model)); assert(model != NULL);
    stage_event(model, "verify", "", "RUN");
    static const unsigned int verify_work[] = {3U, 14U, 7U, 35U, 43U, 23U, 20U, 38U, 3U};
    for (unsigned int i = 0U; i < 9U; i++)
        phase_counter_event(model, "verify", i, 0U, verify_work[i], verify_work[i]);
    struct stage *verify = find_stage(model, "verify", false);
    assert(verify->phase_count == 9U);
    int previous_verify = stage_progress(model, verify);
    unsigned int verify_progress_changes = 0U;
    for (unsigned int i = 0U; i < 9U; i++) {
        for (unsigned int done = 1U; done <= verify_work[i]; done++) {
            phase_counter_event(model, "verify", i, done, verify_work[i], verify_work[i]);
            int current = stage_progress(model, verify);
            assert(current >= previous_verify);
            if (current != previous_verify) verify_progress_changes++;
            previous_verify = current;
        }
    }
    assert(verify_progress_changes >= 70U);
    assert(stage_progress(model, verify) == 99);
    stage_event(model, "verify", "", "DONE");
    assert(stage_progress(model, verify) == 100);
    free(model);

    model = calloc(1U, sizeof(*model)); assert(model != NULL);
    stage_event(model, "weighted", "", "RUN");
    phase_event(model, "weighted", 0U, 100U, 3U);
    phase_event(model, "weighted", 1U, 0U, 1U);
    struct stage *weighted = find_stage(model, "weighted", false);
    assert(stage_progress(model, weighted) == 75);
    stage_event(model, "nested", "weighted", "SKIP");
    assert(stage_progress(model, weighted) == 75);
    phase_event(model, "weighted", 1U, 60U, 1U);
    assert(stage_progress(model, weighted) == 90);
    stage_event(model, "weighted", "", "FAIL");
    assert(stage_progress(model, weighted) == 90);
    free(model);

    /* USB writing is weighted by actual bytes; wipefs only contributes 1%. */
    model = calloc(1U, sizeof(*model)); assert(model != NULL);
    stage_event(model, "usb-write", "", "RUN");
    phase_counter_event(model, "usb-write", 0U, 0U, 1U, 1U);
    phase_counter_event(model, "usb-write", 1U, 0U, 100U, 99U);
    struct stage *usb_write = find_stage(model, "usb-write", false);
    assert(stage_progress(model, usb_write) == 0);
    phase_counter_event(model, "usb-write", 0U, 1U, 1U, 1U);
    assert(stage_progress(model, usb_write) == 1);
    phase_counter_event(model, "usb-write", 1U, 50U, 100U, 99U);
    assert(stage_progress(model, usb_write) == 50);
    phase_counter_event(model, "usb-write", 1U, 100U, 100U, 99U);
    assert(stage_progress(model, usb_write) == 99);
    free(model);

    /* The visible window of the progress box: a finished run anchors on the
     * last stage that ran (e.g. 19/19), a live run keeps its RUN stage, and
     * an untouched plan shows the top of the list. */
    static const char *labels20[20] = {
        "1/20", "2/20", "3/20", "4/20", "5/20", "6/20", "7/20", "8/20",
        "9/20", "10/20", "11/20", "12/20", "13/20", "14/20", "15/20",
        "16/20", "17/20", "18/20", "19/20", "20/20" };
    struct tmos_cli_stage_view view20[20];
    for (size_t i = 0U; i < 20U; i++) {
        view20[i].label = labels20[i];
        view20[i].state = "DONE";
        view20[i].percent = 100;
        view20[i].serial = i + 1UL;
    }
    /* 20 stages on a 15-row window: the finished box must end on 20/20, so
     * the first visible index is the tail, not 0. */
    assert(tmos_cli_stage_window_first(view20, 20U, 15U) == 5U);
    /* Fewer stages than the window: no scrolling, show everything. */
    assert(tmos_cli_stage_window_first(view20, 5U, 15U) == 0U);
    /* A RUN stage late in the list keeps itself visible. */
    view20[17].state = "RUN";
    view20[17].serial = 30UL;
    assert(tmos_cli_stage_window_first(view20, 20U, 15U) == 3U);
    /* A RUN stage at the start keeps the top of the list visible. */
    view20[0].state = "RUN";
    view20[0].serial = 31UL;
    assert(tmos_cli_stage_window_first(view20, 20U, 15U) == 0U);
    /* Nothing started yet: all TODO and serial 0 keeps the top visible. */
    for (size_t i = 0U; i < 20U; i++) {
        view20[i].state = "TODO";
        view20[i].serial = 0UL;
        view20[i].percent = 0;
    }
    assert(tmos_cli_stage_window_first(view20, 20U, 15U) == 0U);
    (void)puts("fixed phase denominator and weighted verification progress tests passed");
    return 0;
}
