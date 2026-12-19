#define _XOPEN_SOURCE 700
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sys/stat.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/select.h>
#include <signal.h>
#include <fcntl.h>
#include <time.h>
#include <termios.h>
#include <langinfo.h>
#include <locale.h>
#include <limits.h>
#include <strings.h>
#include <wchar.h>
#include "installer.h"
#include "tui.h"
#include "cli_core.h"

#define TT_MAX_DISKS 64U
#define TT_GIB (UINT64_C(1024) * UINT64_C(1024) * UINT64_C(1024))
#define TT_MIN_INSTALL_DISK_BYTES (UINT64_C(4) * TT_GIB)
#define TT_MAX_STEPS 96U
#define TT_MAX_STEP_NAME 160U
#define TT_MAX_INSTALL_PHASES 16U
#define TT_MAX_LOG_LINE 4096U
#define TT_MAX_RENDER_LINE 512U

struct tt_install_phase {
    char id[96];
    unsigned long long completed;
    unsigned long long total;
    unsigned int weight;
};

struct tt_install_step {
    char id[TT_MAX_STEP_NAME];
    char name[TT_MAX_STEP_NAME];
    char state[8];
    time_t started;
    unsigned long serial;
    int last_plain_percent;
    int progress_floor;
    struct tt_install_phase phases[TT_MAX_INSTALL_PHASES];
    size_t phase_count;
};

struct tt_install_ui {
    struct tt_install_step steps[TT_MAX_STEPS];
    size_t step_count;
    char error[TT_MAX_LOG_LINE];
    char failed_step[TT_MAX_STEP_NAME];
    bool interactive;
    bool terminal_active;
    bool no_attr;
    struct termios saved_terminal;
    time_t started;
    time_t last_plain_progress_at;
    unsigned long serial;
    size_t plan_errors;
    bool plan_locked;
    bool plan_lock_frame_drawn;
};

static void draw_install_ui(struct tt_install_ui *ui, const char *notice);

static void restore_install_terminal(struct tt_install_ui *ui);
static void wait_for_install_enter(void);
static void clear_install_screen(void);

struct tt_disk {
    char name[128];
    uint64_t size_bytes;
};

/* Match TMA's rules and 14-column fields on the console. */
static void ui_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    (void)vprintf(format, args);
    va_end(args);
}

static void ui_rule(char fill)
{
    struct winsize window = {0};
    size_t width = 80U;
    char line[4096];

    if (ioctl(STDIN_FILENO, TIOCGWINSZ, &window) == 0 && window.ws_col > 0U) {
        width = (size_t)window.ws_col;
    }
    if (width > 1U) {
        width--;
    }
    if (width < 39U) {
        width = 39U;
    }
    if (width >= sizeof(line)) {
        width = sizeof(line) - 1U;
    }
    (void)memset(line, (int)fill, width);
    line[width] = '\0';
    ui_printf("%s\n", line);
}

static void ui_section(const char *title)
{
    ui_rule('-');
    ui_printf("  %s\n", title);
    ui_rule('-');
}

static void ui_field(const char *label, const char *value)
{
    ui_printf("  %-14s %s\n", label, value);
}

static size_t terminal_rows(void)
{
    struct winsize window = {0};
    return ioctl(STDIN_FILENO, TIOCGWINSZ, &window) == 0 && window.ws_row > 0U
        ? (size_t)window.ws_row : 24U;
}

static size_t terminal_columns(void)
{
    struct winsize window = {0};
    return ioctl(STDIN_FILENO, TIOCGWINSZ, &window) == 0 && window.ws_col > 0U
        ? (size_t)window.ws_col : 80U;
}

static size_t find_install_step(const struct tt_install_ui *ui, const char *id)
{
    for (size_t i = 0U; i < ui->step_count; i++) {
        if (strcmp(ui->steps[i].id, id) == 0) return i;
    }
    return TT_MAX_STEPS;
}

static int install_step_progress(struct tt_install_step *step)
{
    if (strcmp(step->state, "DONE") == 0) return 100;
    if (strcmp(step->state, "SKIP") == 0) return -1;
    if (step->phase_count == 0U) return step->progress_floor;
    unsigned long long weighted_sum = 0ULL;
    unsigned long long total_weight = 0ULL;
    for (size_t i = 0U; i < step->phase_count; i++) {
        const struct tt_install_phase *phase = &step->phases[i];
        unsigned int percent = phase->total > 0ULL
            ? tmos_cli_percent(phase->completed, phase->total) : 0U;
        unsigned int weight = phase->weight == 0U ? 1U : phase->weight;
        weighted_sum += (unsigned long long)percent * weight;
        total_weight += weight;
    }
    unsigned int pct = total_weight > 0ULL
        ? (unsigned int)(weighted_sum / total_weight) : 0U;
    if (pct > 99U) pct = 99U;
    if ((int)pct < step->progress_floor) return step->progress_floor;
    step->progress_floor = (int)pct;
    return step->progress_floor;
}

static struct tt_install_phase *install_phase(struct tt_install_step *step,
                                               const char *phase_id, bool create)
{
    for (size_t i = 0U; i < step->phase_count; i++)
        if (strcmp(step->phases[i].id, phase_id) == 0) return &step->phases[i];
    if (!create || step->phase_count >= TT_MAX_INSTALL_PHASES) return NULL;
    struct tt_install_phase *phase = &step->phases[step->phase_count++];
    (void)memset(phase, 0, sizeof(*phase));
    (void)snprintf(phase->id, sizeof(phase->id), "%s", phase_id);
    phase->weight = 1U;
    return phase;
}

static void print_plain_install_progress(struct tt_install_ui *ui, size_t index,
                                         bool force)
{
    struct tt_install_step *step = &ui->steps[index];
    int percent = install_step_progress(step);
    time_t now = time(NULL);
    if (!force && (percent == step->last_plain_percent ||
                   now <= ui->last_plain_progress_at)) return;
    (void)printf("[%s] %s ", step->state, step->name);
    if (percent < 0) (void)puts("--%");
    else (void)printf("%d%%\n", percent);
    step->last_plain_percent = percent;
    ui->last_plain_progress_at = now;
}

static void set_install_step_state(struct tt_install_ui *ui, size_t index, const char *state)
{
    struct tt_install_step *step = &ui->steps[index];
    (void)snprintf(step->state, sizeof(step->state), "%s", state);
    if (strcmp(state, "RUN") == 0) step->serial = ++ui->serial;
}

static void install_plan_error(struct tt_install_ui *ui, const char *message)
{
    ui->plan_errors++;
    (void)snprintf(ui->error, sizeof(ui->error), "%s", message);
    (void)snprintf(ui->failed_step, sizeof(ui->failed_step), "installer stage plan");
}

static void handle_install_event(struct tt_install_ui *ui, char *line)
{
    char kind[32] = "", id[TT_MAX_STEP_NAME] = "", label[TT_MAX_STEP_NAME] = "";
    char state[16] = "", reason[TT_MAX_LOG_LINE] = "", phase_id[96] = "";
    (void)tmos_cli_json_get_string(line, "kind", kind, sizeof(kind));
    if (strcmp(kind, "plan_stage") == 0) {
        (void)tmos_cli_json_get_string(line, "id", id, sizeof(id));
        (void)tmos_cli_json_get_string(line, "label", label, sizeof(label));
        if (ui->plan_locked || id[0] == '\0' || label[0] == '\0' ||
            ui->step_count >= TT_MAX_STEPS || find_install_step(ui, id) != TT_MAX_STEPS) {
            install_plan_error(ui, "Invalid or duplicate installer plan stage.");
            return;
        }
        size_t index = ui->step_count++;
        (void)snprintf(ui->steps[index].id, sizeof(ui->steps[index].id), "%s", id);
        (void)snprintf(ui->steps[index].name, sizeof(ui->steps[index].name), "%s", label);
        (void)snprintf(ui->steps[index].state, sizeof(ui->steps[index].state), "TODO");
        ui->steps[index].started = 0;
        ui->steps[index].last_plain_percent = -2;
        return;
    }
    if (strcmp(kind, "plan_lock") == 0) {
        if (ui->plan_locked || ui->step_count == 0U) {
            install_plan_error(ui, "Installer plan lock is duplicate or has no stages.");
            return;
        }
        ui->plan_locked = true;
        /* The lock event is processed between stage events. Draw the complete
         * TODO plan now, before any following RUN event can alter the frame. */
        if (ui->terminal_active) {
            draw_install_ui(ui, NULL);
            ui->plan_lock_frame_drawn = true;
        }
        return;
    }
    if (strcmp(kind, "stage") == 0) {
        (void)tmos_cli_json_get_string(line, "id", id, sizeof(id));
        (void)tmos_cli_json_get_string(line, "label", label, sizeof(label));
        (void)tmos_cli_json_get_string(line, "state", state, sizeof(state));
        (void)tmos_cli_json_get_string(line, "reason", reason, sizeof(reason));
        size_t index = find_install_step(ui, id);
        if (!ui->plan_locked || index == TT_MAX_STEPS) {
            install_plan_error(ui, "Installer stage event references an undeclared ID.");
            return;
        }
        if (label[0] != '\0' && strcmp(label, ui->steps[index].name) != 0) {
            install_plan_error(ui, "Installer stage label changed after plan lock.");
            return;
        }
        if ((strcmp(ui->steps[index].state, "DONE") == 0 ||
             strcmp(ui->steps[index].state, "SKIP") == 0 ||
             strcmp(ui->steps[index].state, "FAIL") == 0) &&
            strcmp(ui->steps[index].state, state) != 0) {
            install_plan_error(ui, "Installer attempted to reopen a completed stage.");
            return;
        }
        const char *name = ui->steps[index].name;
        if (strcmp(state, "RUN") == 0) {
            set_install_step_state(ui, index, "RUN");
            ui->steps[index].started = time(NULL);
            ui->steps[index].phase_count = 0U;
            ui->steps[index].progress_floor = 0;
        } else if (strcmp(state, "DONE") == 0 || strcmp(state, "SKIP") == 0 ||
                   strcmp(state, "FAIL") == 0) {
            set_install_step_state(ui, index, state);
            if (strcmp(state, "FAIL") == 0) {
                (void)snprintf(ui->error, sizeof(ui->error), "%s", reason);
                (void)snprintf(ui->failed_step, sizeof(ui->failed_step), "%s", name);
            }
        }
        if (!ui->interactive) print_plain_install_progress(ui, index, true);
        return;
    }
    if (strcmp(kind, "phase") != 0 && strcmp(kind, "progress") != 0) return;
    (void)tmos_cli_json_get_string(line, "stage_id", id, sizeof(id));
    (void)tmos_cli_json_get_string(line, "phase_id", phase_id, sizeof(phase_id));
    if (id[0] == '\0' || phase_id[0] == '\0') return;
    size_t index = find_install_step(ui, id);
    if (!ui->plan_locked || index == TT_MAX_STEPS) {
        install_plan_error(ui, "Installer progress references an undeclared stage ID.");
        return;
    }
    struct tt_install_phase *phase = install_phase(&ui->steps[index], phase_id, true);
    if (phase == NULL) return;
    if (strcmp(kind, "phase") == 0) {
        unsigned long long weight = tmos_cli_json_get_number(line, "weight");
        if (weight > 0ULL && weight <= UINT_MAX) phase->weight = (unsigned int)weight;
    }
    if (strcmp(kind, "progress") == 0) {
        phase->completed = tmos_cli_json_get_number(line, "completed");
        phase->total = tmos_cli_json_get_number(line, "total");
    }
    if (!ui->interactive) print_plain_install_progress(ui, index, false);
}

static void consume_pipe_bytes(struct tt_install_ui *ui, char *buffer, size_t *used,
                               const char *bytes, size_t length, bool is_event)
{
    for (size_t i = 0U; i < length; i++) {
        if (bytes[i] == '\n') {
            buffer[*used] = '\0';
            if (is_event) {
                handle_install_event(ui, buffer);
            }
            *used = 0U;
        } else if (*used + 1U < TT_MAX_LOG_LINE) {
            buffer[(*used)++] = bytes[i];
        }
    }
}

static int run_install_target(char *const argv[])
{
    int output_pipe[2] = {-1, -1};
    int event_pipe[2] = {-1, -1};
    pid_t child;
    int child_status = 0;
    bool child_done = false;
    bool output_open = true;
    bool events_open = true;
    struct tt_install_ui ui = {0};
    struct sigaction ignore_int = {0};
    struct sigaction previous_int = {0};
    char output_buffer[TT_MAX_LOG_LINE] = {0};
    char event_buffer[TT_MAX_LOG_LINE] = {0};
    size_t output_used = 0U;
    size_t event_used = 0U;
    struct timespec last_draw = {0};
    time_t last_draw_second = 0;
    size_t drawn_rows = 0U, drawn_columns = 0U;
    bool screen_drawn = false;

    if (pipe(output_pipe) != 0 || pipe(event_pipe) != 0) {
        (void)fprintf(stderr, "Cannot create installer log pipes: %s\n", strerror(errno));
        goto failed_setup;
    }
    child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "Cannot start installer: %s\n", strerror(errno));
        goto failed_setup;
    }
    if (child == 0) {
        (void)setpgid(0, 0);
        (void)dup2(output_pipe[1], STDOUT_FILENO);
        (void)dup2(output_pipe[1], STDERR_FILENO);
        (void)dup2(event_pipe[1], 9);
        (void)close(output_pipe[0]);
        (void)close(output_pipe[1]);
        (void)close(event_pipe[0]);
        (void)close(event_pipe[1]);
        (void)setenv("INSTALL_EVENT_FD", "9", 1);
        execvp(argv[0], argv);
        dprintf(STDERR_FILENO, "Could not start %s: %s\n", argv[0], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }

    (void)setpgid(child, child);
    (void)close(output_pipe[1]); output_pipe[1] = -1;
    (void)close(event_pipe[1]); event_pipe[1] = -1;
    (void)fcntl(event_pipe[0], F_SETFL, fcntl(event_pipe[0], F_GETFL) | O_NONBLOCK);
    const char *term = getenv("TERM");
    ui.interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) &&
        terminal_rows() >= 14U && terminal_columns() >= 64U &&
        (term == NULL || strcmp(term, "dumb") != 0);
    ui.started = time(NULL);
    ui.no_attr = getenv("NO_ATTR") != NULL && strcmp(getenv("NO_ATTR"), "1") == 0;
    if (ui.interactive) {
        if (tcgetattr(STDIN_FILENO, &ui.saved_terminal) == 0) {
            struct termios raw = ui.saved_terminal;
            raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0) {
                /* Clear the normal screen and its scrollback before switching
                 * to the alternate screen. The live VT buffer still holds the
                 * boot log; clearing it here means the reveal after Plymouth
                 * quits never flashes that text around the installer. */
                (void)printf("\033[H\033[2J\033[3J");
                (void)printf("\033[?1049h\033[?6l\033[r\033[H\033[2J");
                ui.terminal_active = true;
            } else {
                ui.interactive = false;
            }
        } else {
            ui.interactive = false;
        }
    }
    ignore_int.sa_handler = SIG_IGN;
    (void)sigemptyset(&ignore_int.sa_mask);
    (void)sigaction(SIGINT, &ignore_int, &previous_int);
    while (!child_done || output_open || events_open) {
        fd_set read_set;
        bool ui_changed = false;
        int maximum_fd = -1;
        struct timeval timeout = {.tv_sec = 0, .tv_usec = 200000};
        FD_ZERO(&read_set);
        if (output_open) { FD_SET(output_pipe[0], &read_set); if (output_pipe[0] > maximum_fd) maximum_fd = output_pipe[0]; }
        if (events_open) { FD_SET(event_pipe[0], &read_set); if (event_pipe[0] > maximum_fd) maximum_fd = event_pipe[0]; }
        int ready = select(maximum_fd + 1, &read_set, NULL, NULL, &timeout);
        if (ready < 0 && errno != EINTR) break;
        if (output_open && ready > 0 && FD_ISSET(output_pipe[0], &read_set)) {
            char chunk[2048];
            ssize_t count = read(output_pipe[0], chunk, sizeof(chunk));
            if (count > 0) consume_pipe_bytes(&ui, output_buffer, &output_used, chunk, (size_t)count, false);
            else if (count == 0) { output_open = false; (void)close(output_pipe[0]); output_pipe[0] = -1; }
        }
        if (events_open && ready > 0 && FD_ISSET(event_pipe[0], &read_set)) {
            char chunk[1024];
            ssize_t count = read(event_pipe[0], chunk, sizeof(chunk));
            if (count > 0) {
                consume_pipe_bytes(&ui, event_buffer, &event_used, chunk, (size_t)count, true);
                ui_changed = true;
            }
            else if (count == 0) { events_open = false; (void)close(event_pipe[0]); event_pipe[0] = -1; }
        }
        if (ui.plan_lock_frame_drawn) {
            (void)clock_gettime(CLOCK_MONOTONIC, &last_draw);
            last_draw_second = time(NULL);
            drawn_rows = terminal_rows();
            drawn_columns = terminal_columns();
            screen_drawn = true;
            ui.plan_lock_frame_drawn = false;
        }
        if (ui.terminal_active && ui.plan_locked) {
            struct timespec now;
            (void)clock_gettime(CLOCK_MONOTONIC, &now);
            time_t now_second = time(NULL);
            size_t rows = terminal_rows(), columns = terminal_columns();
            long draw_elapsed_ns = (now.tv_sec - last_draw.tv_sec) * 1000000000L +
                (now.tv_nsec - last_draw.tv_nsec);
            bool changed = !screen_drawn || ui_changed || now_second != last_draw_second ||
                rows != drawn_rows || columns != drawn_columns;
            if (changed && (!screen_drawn || draw_elapsed_ns >= 250000000L)) {
                if (screen_drawn && (rows != drawn_rows || columns != drawn_columns))
                    clear_install_screen();
                draw_install_ui(&ui, NULL);
                last_draw = now;
                last_draw_second = now_second;
                drawn_rows = rows;
                drawn_columns = columns;
                screen_drawn = true;
            }
        }
        if (!child_done) {
            pid_t waited = waitpid(child, &child_status, WNOHANG);
            if (waited == child) child_done = true;
            else if (waited < 0 && errno != EINTR) { child_done = true; child_status = 1 << 8; }
        } else if (events_open) {
            /* The event channel may be inherited by command helpers. The main installer is
             * gone, so drain the bytes already queued and close this view of the pipe. */
            char chunk[1024];
            ssize_t count = read(event_pipe[0], chunk, sizeof(chunk));
            if (count > 0) consume_pipe_bytes(&ui, event_buffer, &event_used, chunk, (size_t)count, true);
            else { (void)close(event_pipe[0]); event_pipe[0] = -1; events_open = false; }
        }
    }
    if (event_used > 0U) { event_buffer[event_used] = '\0'; handle_install_event(&ui, event_buffer); }
    int result = WIFEXITED(child_status) ? WEXITSTATUS(child_status) :
        128 + (WIFSIGNALED(child_status) ? WTERMSIG(child_status) : 0);
    if (result == 0) {
        if (!ui.plan_locked) install_plan_error(&ui, "Installer did not lock its stage plan.");
        for (size_t i = 0U; i < ui.step_count; i++) {
            if (strcmp(ui.steps[i].state, "TODO") == 0 ||
                strcmp(ui.steps[i].state, "RUN") == 0)
                install_plan_error(&ui, "Installer finished with incomplete plan stages.");
        }
        if (ui.plan_errors > 0U) result = 2;
    }
    bool wait_for_input = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (ui.terminal_active) {
        size_t rows = terminal_rows(), columns = terminal_columns();
        if (screen_drawn && (rows != drawn_rows || columns != drawn_columns))
            clear_install_screen();
        (void)tcflush(STDIN_FILENO, TCIFLUSH);
        draw_install_ui(&ui, result == 0
            ? "Installation complete. Remove USB, then press Enter to reboot"
            : "Installation failed. Press Enter to close this screen");
    } else if (wait_for_input) {
        (void)puts(result == 0
            ? "Installation complete. Remove USB, then press Enter to reboot."
            : "Installation failed. Press Enter to close this screen.");
        (void)fflush(stdout);
    }
    if (wait_for_input) wait_for_install_enter();
    (void)sigaction(SIGINT, &previous_int, NULL);
    if (result == 0 && wait_for_input) {
        /* Keep the completed installer frame on screen until the machine
         * actually resets. Clearing the alternate screen and restoring the
         * terminal here repainted once and then showed a black frame before
         * the reboot. */
        for (;;) {
            sync();
            if (reboot(RB_AUTOBOOT) == 0) {
                for (;;) pause();
            }
            int reboot_error = errno;
            /* Only a failed reboot needs the normal screen for the retry. */
            if (ui.terminal_active) clear_install_screen();
            restore_install_terminal(&ui);
            (void)fprintf(stdout, "\nReboot failed: %s. Press Enter to retry reboot.\n",
                          strerror(reboot_error));
            (void)fflush(stdout);
            wait_for_install_enter();
            break;
        }
    }
    if (ui.terminal_active) clear_install_screen();
    restore_install_terminal(&ui);
    if (result != 0) {
        (void)fprintf(stderr, "\nInstallation failed during %s (exit %d).\n",
                      ui.failed_step[0] != '\0' ? ui.failed_step : "the last active step", result);
        if (ui.error[0] != '\0') (void)fprintf(stderr, "Reason: %s\n", ui.error);
        (void)fprintf(stderr, "Live install log: /run/install/installer.log\n");
        (void)fprintf(stderr, "If the target root was mounted, a copy is at /var/log/tmos-installer.log on the target.\n");
    } else if (!wait_for_input) {
        (void)puts("Installation command completed.");
        (void)puts("Live install log: /run/install/installer.log");
        (void)puts("Installed-system copy: /var/log/tmos-installer.log");
    }
    return result;

failed_setup:
    for (size_t i = 0U; i < 2U; i++) {
        if (output_pipe[i] >= 0) (void)close(output_pipe[i]);
        if (event_pipe[i] >= 0) (void)close(event_pipe[i]);
    }
    return EXIT_FAILURE;
}

static bool install_ui_utf8(void)
{
    const char *codeset = nl_langinfo(CODESET);
    return codeset != NULL && (strcasecmp(codeset, "UTF-8") == 0 ||
                               strcasecmp(codeset, "UTF8") == 0);
}

static void draw_install_compact_line(size_t row, size_t columns, const char *text,
                                     bool centered)
{
    char clipped[TT_MAX_LOG_LINE];
    bool utf8 = install_ui_utf8();
    size_t width = tmos_cli_clip(text, columns, clipped, sizeof(clipped), utf8);
    size_t left = centered && columns > width ? (columns - width) / 2U : 0U;
    (void)printf("\033[%zu;%zuH\033[2K%s", row, left + 1U, clipped);
}

static void draw_install_ui(struct tt_install_ui *ui, const char *notice)
{
    size_t rows = terminal_rows();
    size_t columns = terminal_columns();
    if (columns < 64U || rows < 14U) {
        const char *current = "Preparing installation";
        (void)fputs("\033[?25l", stdout);
        for (size_t i = 0U; i < ui->step_count; i++)
            if (strcmp(ui->steps[i].state, "RUN") == 0) current = ui->steps[i].name;
        (void)fputs("\033[H", stdout);
        draw_install_compact_line(1U, columns, "TMOS INSTALLER", false);
        draw_install_compact_line(2U, columns, current, false);
        if (notice != NULL && notice[0] != '\0')
            draw_install_compact_line(3U, columns, notice, true);
        (void)printf("\033[%zu;1H", rows);
        (void)fflush(stdout);
        return;
    }
    struct tmos_cli_stage_view stages[TT_MAX_STEPS];
    /* Walk the displayed step percentage toward the real value instead of
     * letting a completed sub-phase jump the bar by its whole weight. */
    static int display_percent[TT_MAX_STEPS];
    static bool display_valid[TT_MAX_STEPS];
    for (size_t i = 0U; i < ui->step_count; i++) {
        int target = install_step_progress(&ui->steps[i]);
        if (!display_valid[i]) {
            display_valid[i] = true;
            display_percent[i] = target;
        } else if (display_percent[i] < target) {
            int remaining = target - display_percent[i];
            int step = (remaining + 3) / 4;
            if (step < 1) step = 1;
            display_percent[i] += step;
            if (display_percent[i] > target) display_percent[i] = target;
        } else if (display_percent[i] > target) {
            display_percent[i] = target;
        }
        if (strcmp(ui->steps[i].state, "DONE") == 0) display_percent[i] = 100;
        stages[i].label = ui->steps[i].name;
        stages[i].state = ui->steps[i].state;
        stages[i].percent = display_percent[i];
        stages[i].serial = ui->steps[i].serial;
    }
    (void)tmos_cli_draw_progress_box(rows, columns, install_ui_utf8(), ui->no_attr,
        "TMOS INSTALLER", "", stages, ui->step_count, notice);
}

static void wait_for_install_enter(void)
{
    struct termios original;
    bool restore_input = false;
    if (tcgetattr(STDIN_FILENO, &original) == 0) {
        struct termios raw = original;
        raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | ECHONL);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        (void)tcflush(STDIN_FILENO, TCIFLUSH);
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0 &&
            memcmp(&raw, &original, sizeof(raw)) != 0) restore_input = true;
    }
    for (;;) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(STDIN_FILENO, &read_set);
        int ready = select(STDIN_FILENO + 1, &read_set, NULL, NULL, NULL);
        if (ready < 0) {
            if (errno == EINTR) continue;
            if (restore_input) (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
            return;
        }
        if (ready == 0 || !FD_ISSET(STDIN_FILENO, &read_set)) continue;
        unsigned char input[256];
        ssize_t count = read(STDIN_FILENO, input, sizeof(input));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) continue;
        for (ssize_t i = 0; i < count; i++)
            if (input[i] == '\r' || input[i] == '\n') {
                if (restore_input) (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
                return;
            }
    }
}

static void restore_install_terminal(struct tt_install_ui *ui)
{
    if (ui->terminal_active) {
        (void)printf("\033[?6l\033[r\033[?25h\033[?1049l");
        (void)fflush(stdout);
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &ui->saved_terminal);
        ui->terminal_active = false;
    }
}

static void clear_install_screen(void)
{
    if (!isatty(STDOUT_FILENO)) return;
    (void)fflush(stdout);
    (void)printf("\033[H\033[2J\033[3J");
    (void)fflush(stdout);
}

int tt_run_command(char *const argv[])
{
    pid_t child;
    pid_t waited;
    int status;

    if (argv == NULL || argv[0] == NULL) {
        errno = EINVAL;
        return -1;
    }

    child = fork();
    if (child < 0) {
        return -1;
    }
    if (child == 0) {
        execvp(argv[0], argv);
        _exit(errno == ENOENT ? 127 : 126);
    }

    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0) {
        return -1;
    }

    if (!WIFEXITED(status)) {
        return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    }
    return WEXITSTATUS(status);
}

int tt_read_line(const char *prompt, char *buffer, size_t capacity)
{
    size_t length;
    int character;

    if (prompt == NULL || buffer == NULL || capacity < 2U) {
        errno = EINVAL;
        return -1;
    }
    (void)fputs(prompt, stdout);
    (void)fflush(stdout);
    errno = 0;
    if (fgets(buffer, (int)capacity, stdin) == NULL) {
        return -1;
    }

    length = strlen(buffer);
    if (length > 0U && buffer[length - 1U] == '\n') {
        buffer[--length] = '\0';
    } else {
        character = getchar();
        if (character != '\n' && character != EOF) {
            do {
                character = getchar();
            } while (character != '\n' && character != EOF);
            errno = EMSGSIZE;
            return -1;
        }
    }
    if (length > 0U && buffer[length - 1U] == '\r') {
        buffer[length - 1U] = '\0';
    }
    return 0;
}

/* Wizard prompts re-ask on a typo instead of abandoning the whole form.
 * Ctrl+D (end of input on a live terminal) is disabled too; a closed pipe or
 * non-tty input still ends the wizard so looped automation cannot spin. */
static int tt_read_wizard_line(const char *prompt, char *buffer, size_t capacity)
{
    for (;;) {
        if (tt_read_line(prompt, buffer, capacity) == 0) {
            return 0;
        }
        if (errno == EMSGSIZE) {
            ui_printf("  That value is too long; enter a shorter one.\n");
            continue;
        }
        if (!isatty(STDIN_FILENO)) {
            return 1;
        }
        clearerr(stdin);
        ui_printf("  Ctrl+D is disabled; finish the form to continue.\n");
    }
}

bool tt_is_safe_token(const char *value, size_t maximum_length)
{
    size_t length;

    if (value == NULL || maximum_length == 0U) {
        return false;
    }
    length = strlen(value);
    if (length == 0U || length > maximum_length) {
        return false;
    }
    for (size_t index = 0U; index < length; index++) {
        unsigned char character = (unsigned char)value[index];
        bool ascii_alphanumeric = (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9');
        if (!ascii_alphanumeric && character != '_' && character != '-' && character != '.') {
            return false;
        }
    }
    return true;
}

static bool has_root_privileges(void)
{
    return geteuid() == 0;
}

static bool has_uefi_firmware(void)
{
    return access("/sys/firmware/efi", F_OK) == 0;
}

static bool has_supported_architecture(void)
{
#if defined(__x86_64__)
    return true;
#else
    return false;
#endif
}

static const char *detect_install_gpu(void)
{
    /* The live media is TTY-only and blacklists amdgpu/i915, so /sys/class/drm
     * may not contain a GPU card. Read the PCI display class and vendor IDs
     * instead; this works without loading any GPU driver or firmware. */
    DIR *directory = opendir("/sys/bus/pci/devices");
    struct dirent *entry;
    bool found_intel = false;
    bool found_vm = false;
    if (directory == NULL) return "unknown";
    while ((entry = readdir(directory)) != NULL) {
        char path[512];
        char class_buf[32];
        char vendor[32];
        FILE *file;
        bool display = false;
        if (entry->d_name[0] == '.') continue;
        int length = snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/class", entry->d_name);
        if (length < 0 || (size_t)length >= sizeof(path)) continue;
        file = fopen(path, "r");
        if (file == NULL) continue;
        if (fgets(class_buf, sizeof(class_buf), file) != NULL &&
            strncmp(class_buf, "0x03", 4U) == 0) {
            display = true; /* 0x0300xx VGA, 0x0302xx 3D, 0x0380xx display */
        }
        fclose(file);
        if (!display) continue;
        length = snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/vendor", entry->d_name);
        if (length < 0 || (size_t)length >= sizeof(path)) continue;
        file = fopen(path, "r");
        if (file == NULL) continue;
        if (fgets(vendor, sizeof(vendor), file) != NULL) {
            if (strncmp(vendor, "0x1002", 6U) == 0) { fclose(file); closedir(directory); return "amd"; }
            /* VM GPU support is QEMU/KVM only: QEMU stdvga/bochs (0x1234),
             * virtio-gpu (0x1af4) and QXL (0x1b36). VMware (0x15ad) and
             * VirtualBox (0x80ee) are intentionally not treated as targets. */
            if (strncmp(vendor, "0x1234", 6U) == 0 ||
                strncmp(vendor, "0x1af4", 6U) == 0 ||
                strncmp(vendor, "0x1b36", 6U) == 0) found_vm = true;
            if (strncmp(vendor, "0x8086", 6U) == 0) found_intel = true;
        }
        fclose(file);
    }
    closedir(directory);
    if (found_vm) return "vm";
    return found_intel ? "intel" : "unknown";
}

static void show_devices(const char *title, const char *path, const char *skip_name)
{
    DIR *directory;
    struct dirent *entry;
    bool found = false;

    directory = opendir(path);
    if (directory == NULL) {
        ui_field(title, "unavailable");
        return;
    }
    while ((entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] == '.' || strcmp(entry->d_name, skip_name) == 0) {
            continue;
        }
        if (strcmp(path, "/sys/block") == 0 &&
            (strncmp(entry->d_name, "sr", 2U) == 0 ||
             strncmp(entry->d_name, "loop", 4U) == 0 ||
             strncmp(entry->d_name, "ram", 3U) == 0 ||
             strncmp(entry->d_name, "zram", 4U) == 0 ||
             strncmp(entry->d_name, "dm-", 3U) == 0 ||
             strncmp(entry->d_name, "md", 2U) == 0)) {
            continue;
        }
        ui_field(found ? "" : title, entry->d_name);
        found = true;
    }
    if (!found) {
        ui_field(title, "none detected");
    }
    (void)closedir(directory);
}

static void show_installation_media(void)
{
    if (access("/run/install/media/repo/fedora-direct.repo", R_OK) == 0 &&
        access("/run/install/media/repo/packages/installed-system.txt", R_OK) == 0 &&
        access("/run/install/media/repo/keys/fedora-release", R_OK) == 0) {
        char release[16] = "unknown";
        FILE *release_file = fopen("/run/install/media/repo/keys/fedora-release", "r");
        if (release_file != NULL) { (void)fgets(release, sizeof(release), release_file); (void)fclose(release_file); }
        release[strcspn(release, "\r\n")] = '\0';
        char repo_label[96];
        (void)snprintf(repo_label, sizeof(repo_label), "Fedora %s Everything + updates (offline)", release);
        ui_field("repositories", repo_label);
        ui_field("install media", "ready");
    } else {
        ui_field("install media", "Fedora installation configuration unavailable");
    }
}

static bool ignored_disk_name(const char *name)
{
    return strncmp(name, "sr", 2U) == 0 || strncmp(name, "loop", 4U) == 0 ||
        strncmp(name, "ram", 3U) == 0 || strncmp(name, "zram", 4U) == 0 ||
        strncmp(name, "dm-", 3U) == 0 || strncmp(name, "md", 2U) == 0;
}

static bool disk_is_read_only(const char *name)
{
    char path[512];
    char value[8];
    int path_length = snprintf(path, sizeof(path), "/sys/block/%s/ro", name);
    FILE *status;

    if (path_length < 0 || (size_t)path_length >= sizeof(path)) {
        return true;
    }
    status = fopen(path, "r");
    if (status == NULL) {
        return true;
    }
    bool read_only = fgets(value, sizeof(value), status) == NULL || value[0] != '0';
    (void)fclose(status);
    return read_only;
}

static bool disk_has_mounted_filesystems(const char *name)
{
    FILE *mounts = fopen("/proc/self/mounts", "r");
    char line[1024];
    char disk_link[512];
    char disk_path[512];
    int path_length;
    bool mounted = false;

    if (mounts == NULL) {
        return true;
    }
    path_length = snprintf(disk_link, sizeof(disk_link), "/sys/class/block/%s", name);
    if (path_length < 0 || (size_t)path_length >= sizeof(disk_link) ||
        realpath(disk_link, disk_path) == NULL) {
        (void)fclose(mounts);
        return true;
    }
    size_t disk_path_length = strlen(disk_path);
    while (fgets(line, sizeof(line), mounts) != NULL) {
        char source[256];
        char mountpoint[256];
        char source_link[512];
        char source_path[512];

        if (sscanf(line, "%255s %255s", source, mountpoint) != 2 ||
            strncmp(source, "/dev/", 5U) != 0) {
            continue;
        }
        path_length = snprintf(source_link, sizeof(source_link), "/sys/class/block/%s", source + 5);
        if (path_length < 0 || (size_t)path_length >= sizeof(source_link) ||
            realpath(source_link, source_path) == NULL) {
            continue;
        }
        if (strncmp(source_path, disk_path, disk_path_length) == 0 &&
            (source_path[disk_path_length] == '\0' || source_path[disk_path_length] == '/')) {
            mounted = true;
            break;
        }
    }
    (void)fclose(mounts);
    return mounted;
}

static bool find_install_media_disk(char *disk_name, size_t capacity)
{
    FILE *mounts = fopen("/proc/self/mounts", "r");
    char line[1024];
    bool found = false;

    if (mounts == NULL) {
        return false;
    }
    while (fgets(line, sizeof(line), mounts) != NULL) {
        char source[256];
        char mountpoint[256];
        char filesystem[64];
        char sysfs_path[512];
        char resolved[512];
        char *device_name;
        char *last_slash;
        struct stat status;
        int path_length;

        if (sscanf(line, "%255s %255s %63s", source, mountpoint, filesystem) != 3 ||
            strcmp(mountpoint, "/run/install/media") != 0 || strncmp(source, "/dev/", 5U) != 0) {
            continue;
        }
        device_name = strrchr(source, '/');
        if (device_name == NULL || !tt_is_safe_token(device_name + 1, sizeof(sysfs_path) - 1U)) {
            continue;
        }
        device_name++;
        path_length = snprintf(sysfs_path, sizeof(sysfs_path), "/sys/block/%s", device_name);
        if (path_length >= 0 && (size_t)path_length < sizeof(sysfs_path) &&
            stat(sysfs_path, &status) == 0) {
            if (strlen(device_name) < capacity) {
                (void)strcpy(disk_name, device_name);
                found = true;
            }
            break;
        }

        path_length = snprintf(sysfs_path, sizeof(sysfs_path), "/sys/class/block/%s", device_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(sysfs_path) ||
            realpath(sysfs_path, resolved) == NULL) {
            continue;
        }
        last_slash = strrchr(resolved, '/');
        if (last_slash == NULL) {
            continue;
        }
        *last_slash = '\0';
        last_slash = strrchr(resolved, '/');
        if (last_slash == NULL || strlen(last_slash + 1) >= capacity) {
            continue;
        }
        (void)strcpy(disk_name, last_slash + 1);
        found = true;
        break;
    }
    (void)fclose(mounts);
    return found;
}

static size_t collect_install_disks(struct tt_disk *disks, size_t capacity)
{
    DIR *directory = opendir("/sys/block");
    struct dirent *entry;
    char media_disk[128] = "";
    size_t count = 0U;

    (void)find_install_media_disk(media_disk, sizeof(media_disk));
    if (directory == NULL) {
        return 0U;
    }
    while ((entry = readdir(directory)) != NULL && count < capacity) {
        char size_path[512];
        char device_path[512];
        char size_text[64];
        char *end = NULL;
        unsigned long long sectors;
        struct stat status;
        FILE *size_file;
        int path_length;

        if (entry->d_name[0] == '.' || ignored_disk_name(entry->d_name) ||
            strcmp(entry->d_name, media_disk) == 0 ||
            !tt_is_safe_token(entry->d_name, sizeof(disks[count].name) - 1U)) {
            continue;
        }
        path_length = snprintf(device_path, sizeof(device_path), "/dev/%s", entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(device_path) ||
            stat(device_path, &status) != 0 || !S_ISBLK(status.st_mode)) {
            continue;
        }
        path_length = snprintf(size_path, sizeof(size_path), "/sys/block/%s/size", entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(size_path)) {
            continue;
        }
        size_file = fopen(size_path, "r");
        if (size_file == NULL) {
            continue;
        }
        if (fgets(size_text, sizeof(size_text), size_file) == NULL) {
            (void)fclose(size_file);
            continue;
        }
        (void)fclose(size_file);
        errno = 0;
        sectors = strtoull(size_text, &end, 10);
        if (errno != 0 || end == size_text || sectors > UINT64_MAX / UINT64_C(512) || sectors == 0ULL) {
            continue;
        }
        uint64_t size_bytes = (uint64_t)sectors * UINT64_C(512);
        if (size_bytes < TT_MIN_INSTALL_DISK_BYTES || disk_is_read_only(entry->d_name) ||
            disk_has_mounted_filesystems(entry->d_name)) {
            continue;
        }
        (void)strcpy(disks[count].name, entry->d_name);
        disks[count].size_bytes = size_bytes;
        count++;
    }
    (void)closedir(directory);
    return count;
}

static void print_disk_size(uint64_t bytes)
{
    if (bytes < TT_GIB) {
        ui_printf("%" PRIu64 " MiB", bytes / (UINT64_C(1024) * UINT64_C(1024)));
        return;
    }
    uint64_t whole_gib = bytes / TT_GIB;
    uint64_t tenths = (((bytes % TT_GIB) * UINT64_C(10)) + (TT_GIB / UINT64_C(2))) / TT_GIB;
    if (tenths == UINT64_C(10)) {
        whole_gib++;
        tenths = 0U;
    }
    ui_printf("%" PRIu64 ".%" PRIu64 " GiB", whole_gib, tenths);
}

struct tt_install_settings {
    char disk_name[128];
    uint64_t disk_size_bytes;
    char profile[16];
    char gpu[16];
    char wifi[8];
    char bluetooth[8];
    char tmgit[8];
    char full_name[128];
    char username[32];
    char hostname[64];
    char password[256];
};

enum tt_step {
    TT_STEP_DISK = 0,
    TT_STEP_PROFILE,
    TT_STEP_GPU,
    TT_STEP_WIFI,
    TT_STEP_BLUETOOTH,
    TT_STEP_TMGIT,
    TT_STEP_NAME,
    TT_STEP_USERNAME,
    TT_STEP_HOSTNAME,
    TT_STEP_PASSWORD,
    TT_STEP_REVIEW,
    TT_STEP_COUNT
};

enum tt_action {
    TT_ACTION_NEXT = 0,
    TT_ACTION_RESTART,
    TT_ACTION_BACK,
    TT_ACTION_CANCEL,
    TT_ACTION_INSTALL,
    TT_ACTION_ERROR
};

static void tt_settings_defaults(struct tt_install_settings *settings)
{
    (void)memset(settings, 0, sizeof(*settings));
    (void)snprintf(settings->profile, sizeof(settings->profile), "minimal");
    (void)snprintf(settings->gpu, sizeof(settings->gpu), "none");
    (void)snprintf(settings->wifi, sizeof(settings->wifi), "off");
    /* Intel Bluetooth keeps the historical default of enabled. */
    (void)snprintf(settings->bluetooth, sizeof(settings->bluetooth), "on");
    (void)snprintf(settings->tmgit, sizeof(settings->tmgit), "off");
}

static bool tt_step_visible(enum tt_step step, const struct tt_install_settings *settings)
{
    switch (step) {
    case TT_STEP_DISK:
    case TT_STEP_PROFILE:
    case TT_STEP_NAME:
    case TT_STEP_USERNAME:
    case TT_STEP_HOSTNAME:
    case TT_STEP_PASSWORD:
    case TT_STEP_REVIEW:
        return true;
    case TT_STEP_GPU:
        return strcmp(settings->profile, "desktop") == 0;
    case TT_STEP_WIFI:
    case TT_STEP_BLUETOOTH:
        return strcmp(settings->profile, "desktop") == 0 &&
            strcmp(settings->gpu, "intel") == 0;
    case TT_STEP_TMGIT:
        return strcmp(settings->profile, "server") == 0;
    case TT_STEP_COUNT:
        break;
    }
    return false;
}

static enum tt_step tt_step_next(enum tt_step step, const struct tt_install_settings *settings)
{
    int index = (int)step + 1;

    while (index < (int)TT_STEP_COUNT) {
        enum tt_step candidate = (enum tt_step)index;
        if (tt_step_visible(candidate, settings)) {
            return candidate;
        }
        index++;
    }
    return TT_STEP_COUNT;
}

static enum tt_step tt_step_prev(enum tt_step step, const struct tt_install_settings *settings)
{
    for (int index = (int)step - 1; index >= 0; index--) {
        enum tt_step candidate = (enum tt_step)index;
        if (tt_step_visible(candidate, settings)) {
            return candidate;
        }
    }
    return TT_STEP_DISK;
}

static void tt_format_disk_size(uint64_t bytes, char *buffer, size_t capacity)
{
    uint64_t tenths = (bytes * UINT64_C(10)) / TT_GIB;
    uint64_t whole = tenths / UINT64_C(10);
    tenths %= UINT64_C(10);
    (void)snprintf(buffer, capacity, "%" PRIu64 ".%" PRIu64 " GiB", whole, tenths);
}

static void tui_step_start(const char *title)
{
    /* Wipe the VT and its scrollback: every step owns the whole screen. */
    (void)printf("\033[H\033[2J\033[3J");
    struct winsize size = {0};
    int width = 80;
    int height = 25;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) {
        if (size.ws_col >= 40) {
            width = (int)size.ws_col;
        }
        if (size.ws_row >= 12) {
            height = (int)size.ws_row;
        }
    }
    tui_screen *screen = tui_screen_push(NULL, width, height,
                                         title != NULL ? title : "TMOS SETUP");
    tui *ui = tui_screen_buffer(screen);
    if (ui == NULL) {
        return;
    }
    tui_screen_frame(screen, TUI_DIM);
    tui_fill(ui, 1, 1, width - 2, 2, TUI_PANEL);
    tui_text(ui, 2, 1, "TMOS SETUP", TUI_ACCENT);
    tui_text(ui, 2, 2, title != NULL ? title : "", TUI_PLAIN);
    tui_text(ui, 2, height - 2,
             "Answer below; each value is confirmed before installation.",
             TUI_DIM);
    tui_flush(ui, stdout);
    tui_screen_pop(screen);
    (void)printf("\033[5;1H");
    (void)fflush(stdout);
}

static enum tt_action tt_confirm_step(const char *label, const char *value, bool allow_back)
{
    char answer[16];

    ui_printf("  %-10s %s\n", label, value);
    for (;;) {
        const char *prompt = allow_back
            ? "  [Y] next  [r] re-enter  [b] back: "
            : "  [Y] next  [r] re-enter: ";
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] == '\0' || strcasecmp(answer, "y") == 0 ||
            strcasecmp(answer, "yes") == 0) {
            return TT_ACTION_NEXT;
        }
        if (strcasecmp(answer, "r") == 0 || strcasecmp(answer, "re-enter") == 0 ||
            strcasecmp(answer, "reenter") == 0) {
            return TT_ACTION_RESTART;
        }
        if (allow_back &&
            (strcasecmp(answer, "b") == 0 || strcasecmp(answer, "back") == 0)) {
            return TT_ACTION_BACK;
        }
        ui_printf("  Enter y to continue, r to re-enter this value%s.\n",
                  allow_back ? ", or b to go back" : "");
    }
}

/* Best-effort SCSI/SATA host rescan so hot-plugged SATA disks appear in
 * /sys/block alongside USB and NVMe disks. */
static void tt_rescan_scsi_hosts(void)
{
    DIR *directory = opendir("/sys/class/scsi_host");
    if (directory == NULL) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] == '.' ||
            !tt_is_safe_token(entry->d_name, 63U)) {
            continue;
        }
        char scan_path[256];
        int path_length = snprintf(scan_path, sizeof(scan_path),
                                   "/sys/class/scsi_host/%s/scan",
                                   entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(scan_path)) {
            continue;
        }
        FILE *scan = fopen(scan_path, "w");
        if (scan != NULL) {
            (void)fputs("- - -\n", scan);
            (void)fclose(scan);
        }
    }
    (void)closedir(directory);
}

/* Ask for a disk number until the answer is a valid entry or rescan. An empty
 * line keeps the current disk when there is one; without a current disk it
 * re-prompts instead of cancelling. Returns 0 when a disk was chosen, 1 on end
 * of input, 2 when the user requested a rescan. */
static int tt_prompt_disk_number(size_t disk_count, size_t current_index,
                                 size_t *selected_index)
{
    char answer[128];

    for (;;) {
        char prompt[128];
        if (current_index < disk_count) {
            (void)snprintf(prompt, sizeof(prompt),
                           "  Disk number [%zu] (Enter keeps, r to rescan): ",
                           current_index + 1U);
        } else {
            (void)snprintf(prompt, sizeof(prompt),
                           "  Disk number (r to rescan): ");
        }
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return 1;
        }
        if (answer[0] == '\0') {
            if (current_index < disk_count) {
                *selected_index = current_index;
                return 0;
            }
            ui_printf("  Enter a number from 1 to %zu, or r to rescan.\n",
                      disk_count);
            continue;
        }
        if (strcasecmp(answer, "r") == 0 || strcasecmp(answer, "rescan") == 0) {
            return 2;
        }
        char *end;
        errno = 0;
        unsigned long number = strtoul(answer, &end, 10);
        if (errno == 0 && end != answer && *end == '\0' &&
            number >= 1UL && number <= disk_count) {
            *selected_index = (size_t)number - 1U;
            return 0;
        }
        ui_printf("  Enter a number from 1 to %zu, or r to rescan.\n",
                  disk_count);
    }
}

static enum tt_action tt_step_disk(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Select the installation disk");
    struct tt_disk disks[TT_MAX_DISKS];
    size_t disk_count = 0U;
    size_t current_index;
    char rescan[16];
    char preferred_disk[sizeof(settings->disk_name)];

    (void)snprintf(preferred_disk, sizeof(preferred_disk), "%s",
                   settings->disk_name);

    for (;;) {
        /* If nothing is attached yet, keep offering a rescan instead of giving
         * up immediately (a USB/SATA disk may still be enumerating). */
        for (;;) {
            disk_count = collect_install_disks(disks, TT_MAX_DISKS);
            ui_section("Select installation disk");
            if (disk_count != 0U) {
                break;
            }
            ui_printf("  No eligible installation disks were detected.\n");
            if (tt_read_wizard_line("  Press Enter to rescan: ",
                                    rescan, sizeof(rescan)) != 0) {
                return TT_ACTION_CANCEL;
            }
            tt_rescan_scsi_hosts();
        }
        current_index = disk_count;
        for (size_t index = 0U; index < disk_count; index++) {
            if (preferred_disk[0] != '\0' &&
                strcmp(disks[index].name, preferred_disk) == 0) {
                current_index = index;
            }
        }
        if (revisit && settings->disk_name[0] != '\0' && current_index < disk_count) {
            /* Coming back with b: show the disk already chosen before asking for
             * a new one. Disk is the first step, so there is nowhere further
             * back. */
            char size_text[32];
            char value[256];
            tt_format_disk_size(disks[current_index].size_bytes, size_text, sizeof(size_text));
            int value_length = snprintf(value, sizeof(value),
                                        "/dev/%s (%s)  ALL DATA WILL BE ERASED",
                                        disks[current_index].name, size_text);
            if (value_length < 0 || (size_t)value_length >= sizeof(value)) {
                return TT_ACTION_ERROR;
            }
            enum tt_action action = tt_confirm_step("disk", value, false);
            if (action == TT_ACTION_NEXT) {
                (void)snprintf(settings->disk_name, sizeof(settings->disk_name), "%s",
                               disks[current_index].name);
                settings->disk_size_bytes = disks[current_index].size_bytes;
            }
            if (action != TT_ACTION_RESTART) {
                return action;
            }
            revisit = false;
            tt_rescan_scsi_hosts();
            continue;
        }
        ui_field("minimum size", "4 GiB");
        ui_printf("\n  %-3s %-20s %s\n", "No.", "Disk", "Size");
        for (size_t index = 0U; index < disk_count; index++) {
            ui_printf("  %2zu) /dev/%-15s ", index + 1U, disks[index].name);
            print_disk_size(disks[index].size_bytes);
            if (index == current_index) {
                ui_printf("  (current)");
            }
            ui_printf("\n");
        }
        ui_printf("\n  The selected disk will be erased.\n");
        for (;;) {
            size_t selected_index = disk_count;
            int prompt_result = tt_prompt_disk_number(disk_count, current_index,
                                                      &selected_index);
            if (prompt_result == 1) {
                return TT_ACTION_CANCEL;
            }
            if (prompt_result == 2) {
                revisit = false;
                tt_rescan_scsi_hosts();
                break;
            }
            char size_text[32];
            char value[256];
            tt_format_disk_size(disks[selected_index].size_bytes, size_text,
                                sizeof(size_text));
            int value_length = snprintf(value, sizeof(value),
                                        "/dev/%s (%s)  ALL DATA WILL BE ERASED",
                                        disks[selected_index].name, size_text);
            if (value_length < 0 || (size_t)value_length >= sizeof(value)) {
                return TT_ACTION_ERROR;
            }
            enum tt_action action = tt_confirm_step("disk", value, false);
            if (action == TT_ACTION_RESTART) {
                (void)snprintf(preferred_disk, sizeof(preferred_disk), "%s",
                               disks[selected_index].name);
                revisit = false;
                tt_rescan_scsi_hosts();
                break;
            }
            if (action == TT_ACTION_NEXT) {
                (void)snprintf(settings->disk_name, sizeof(settings->disk_name), "%s",
                               disks[selected_index].name);
                settings->disk_size_bytes = disks[selected_index].size_bytes;
            }
            return action;
        }
    }
}

static const char *tt_profile_display(const struct tt_install_settings *settings)
{
    if (strcmp(settings->profile, "desktop") == 0) {
        return "TD Desktop";
    }
    if (strcmp(settings->profile, "server") == 0) {
        return "Server";
    }
    return "Minimal";
}

static enum tt_action tt_step_profile(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Installation type");
    char answer[16];
    char previous_profile[16];
    char previous_gpu[16];
    char previous_wifi[8];
    char previous_bluetooth[8];
    char previous_tmgit[8];

    (void)snprintf(previous_profile, sizeof(previous_profile), "%s", settings->profile);
    (void)snprintf(previous_gpu, sizeof(previous_gpu), "%s", settings->gpu);
    (void)snprintf(previous_wifi, sizeof(previous_wifi), "%s", settings->wifi);
    (void)snprintf(previous_bluetooth, sizeof(previous_bluetooth), "%s",
                   settings->bluetooth);
    (void)snprintf(previous_tmgit, sizeof(previous_tmgit), "%s", settings->tmgit);

    ui_section("Installation type");
    if (revisit) {
        /* Coming back with b: show the value already chosen and its actions
         * before asking for a new value. */
        enum tt_action action = tt_confirm_step("profile",
                                                tt_profile_display(settings), true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    ui_printf("  1) Minimal\n  2) TD Desktop\n  3) Server (TMSystem server apps)\n");
    for (;;) {
        int default_choice = 1;
        if (strcmp(settings->profile, "desktop") == 0) {
            default_choice = 2;
        } else if (strcmp(settings->profile, "server") == 0) {
            default_choice = 3;
        }
        char prompt[64];
        (void)snprintf(prompt, sizeof(prompt), "  Installation type [%d]: ", default_choice);
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] != '\0') {
            if (strcmp(answer, "1") == 0) {
                (void)snprintf(settings->profile, sizeof(settings->profile), "minimal");
            } else if (strcmp(answer, "2") == 0) {
                (void)snprintf(settings->profile, sizeof(settings->profile), "desktop");
            } else if (strcmp(answer, "3") == 0) {
                (void)snprintf(settings->profile, sizeof(settings->profile), "server");
            } else {
                ui_printf("  Enter 1, 2, or 3.\n");
                continue;
            }
        }
        const char *display = tt_profile_display(settings);
        enum tt_action action = tt_confirm_step("profile", display, true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask this choice only; the rest of the form stays as entered. */
            continue;
        }
        if (action == TT_ACTION_NEXT) {
            if (strcmp(settings->profile, "desktop") != 0) {
                (void)snprintf(settings->gpu, sizeof(settings->gpu), "none");
                (void)snprintf(settings->wifi, sizeof(settings->wifi), "off");
                (void)snprintf(settings->bluetooth, sizeof(settings->bluetooth), "off");
            }
            if (strcmp(settings->profile, "server") != 0) {
                (void)snprintf(settings->tmgit, sizeof(settings->tmgit), "off");
            }
            return TT_ACTION_NEXT;
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(settings->profile, sizeof(settings->profile), "%s",
                           previous_profile);
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "%s", previous_gpu);
            (void)snprintf(settings->wifi, sizeof(settings->wifi), "%s", previous_wifi);
            (void)snprintf(settings->bluetooth, sizeof(settings->bluetooth), "%s",
                           previous_bluetooth);
            (void)snprintf(settings->tmgit, sizeof(settings->tmgit), "%s", previous_tmgit);
        }
        return action;
    }
}

static const char *tt_gpu_display(const char *gpu)
{
    if (strcmp(gpu, "intel") == 0) {
        return "Intel N100";
    }
    if (strcmp(gpu, "amd") == 0) {
        return "AMD";
    }
    if (strcmp(gpu, "vm") == 0) {
        return "VM (virtual GPU)";
    }
    return gpu;
}

static bool tt_gpu_is_valid(const char *gpu)
{
    return strcmp(gpu, "amd") == 0 || strcmp(gpu, "intel") == 0 ||
           strcmp(gpu, "vm") == 0;
}

static enum tt_action tt_step_gpu(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Graphics target");
    char answer[16];
    char previous_gpu[16];
    const char *detected_gpu = detect_install_gpu();

    (void)snprintf(previous_gpu, sizeof(previous_gpu), "%s", settings->gpu);
    ui_section("Graphics target");
    if (revisit && tt_gpu_is_valid(settings->gpu)) {
        enum tt_action action = tt_confirm_step("graphics",
                                                tt_gpu_display(settings->gpu), true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    ui_printf("  Detected GPU: %s\n  1) AMD\n  2) Intel N100\n  3) VM (virtual GPU)\n",
              tt_gpu_display(detected_gpu));
    for (;;) {
        const char *default_gpu = NULL;
        if (strcmp(settings->gpu, "none") != 0) {
            default_gpu = settings->gpu;
        } else if (strcmp(detected_gpu, "unknown") != 0) {
            default_gpu = detected_gpu;
        }
        char prompt[96];
        if (default_gpu != NULL) {
            (void)snprintf(prompt, sizeof(prompt),
                           "  Graphics driver target [%s]: ",
                           tt_gpu_display(default_gpu));
        } else {
            (void)snprintf(prompt, sizeof(prompt), "  Graphics driver target: ");
        }
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] == '\0') {
            if (default_gpu == NULL) {
                ui_printf("  Enter 1 for AMD, 2 for Intel N100, or 3 for VM.\n");
                continue;
            }
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "%s", default_gpu);
        } else if (strcmp(answer, "1") == 0 || strcmp(answer, "amd") == 0) {
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "amd");
        } else if (strcmp(answer, "2") == 0 || strcmp(answer, "intel") == 0) {
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "intel");
        } else if (strcmp(answer, "3") == 0 || strcmp(answer, "vm") == 0) {
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "vm");
        } else {
            ui_printf("  Enter 1 for AMD, 2 for Intel N100, or 3 for VM.\n");
            continue;
        }
        enum tt_action action = tt_confirm_step("graphics",
                                                tt_gpu_display(settings->gpu), true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask the graphics target only. */
            continue;
        }
        if (action == TT_ACTION_NEXT && strcmp(settings->gpu, "intel") != 0) {
            (void)snprintf(settings->wifi, sizeof(settings->wifi), "off");
            (void)snprintf(settings->bluetooth, sizeof(settings->bluetooth), "off");
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(settings->gpu, sizeof(settings->gpu), "%s", previous_gpu);
        }
        return action;
    }
}

static enum tt_action tt_step_switch(const char *title, const char *label,
                                     const char *off_text, const char *on_text,
                                     char *value, size_t value_capacity,
                                     bool revisit)
{
    tui_step_start(title);
    char previous[8];
    char answer[16];

    (void)snprintf(previous, sizeof(previous), "%s", value);
    ui_section(title);
    if (revisit) {
        enum tt_action action = tt_confirm_step(
            label, strcmp(value, "on") == 0 ? on_text : off_text, true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    ui_printf("  1) %s\n  2) %s\n", off_text, on_text);
    for (;;) {
        unsigned int default_choice = strcmp(value, "on") == 0 ? 2U : 1U;
        char prompt[64];
        (void)snprintf(prompt, sizeof(prompt), "  Choice [%u]: ", default_choice);
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] != '\0') {
            if (strcmp(answer, "1") == 0) {
                (void)snprintf(value, value_capacity, "off");
            } else if (strcmp(answer, "2") == 0) {
                (void)snprintf(value, value_capacity, "on");
            } else {
                ui_printf("  Enter 1 or 2.\n");
                continue;
            }
        }
        enum tt_action action = tt_confirm_step(
            label, strcmp(value, "on") == 0 ? on_text : off_text, true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask this switch only. */
            continue;
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(value, value_capacity, "%s", previous);
        }
        return action;
    }
}

static enum tt_action tt_step_name(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("User identity");
    char previous[128];

    (void)snprintf(previous, sizeof(previous), "%s", settings->full_name);
    if (revisit && settings->full_name[0] != '\0') {
        enum tt_action action = tt_confirm_step("name", settings->full_name, true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    for (;;) {
        char answer[128];
        char prompt[192];
        if (settings->full_name[0] != '\0') {
            (void)snprintf(prompt, sizeof(prompt), "  Name (display name) [%s]: ",
                           settings->full_name);
        } else {
            (void)snprintf(prompt, sizeof(prompt), "  Name (display name): ");
        }
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] != '\0') {
            size_t name_length = strlen(answer);
            bool valid_name = name_length > 0U &&
                name_length < sizeof(settings->full_name) &&
                strchr(answer, ':') == NULL && strchr(answer, '\t') == NULL;
            for (size_t index = 0U; valid_name && index < name_length; index++) {
                unsigned char character = (unsigned char)answer[index];
                if (character < 32U || character == 127U) {
                    valid_name = false;
                }
            }
            if (!valid_name) {
                ui_printf("  Enter a display name up to 127 bytes without control characters.\n");
                continue;
            }
            (void)snprintf(settings->full_name, sizeof(settings->full_name), "%s", answer);
        } else if (settings->full_name[0] == '\0') {
            ui_printf("  Enter a display name up to 127 bytes without control characters.\n");
            continue;
        }
        enum tt_action action = tt_confirm_step("name", settings->full_name, true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask the display name only. */
            continue;
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(settings->full_name, sizeof(settings->full_name), "%s",
                           previous);
        }
        return action;
    }
}

static enum tt_action tt_step_username(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Username");
    char previous[32];

    (void)snprintf(previous, sizeof(previous), "%s", settings->username);
    if (revisit && settings->username[0] != '\0') {
        enum tt_action action = tt_confirm_step("username", settings->username, true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    for (;;) {
        char answer[32];
        char prompt[96];
        if (settings->username[0] != '\0') {
            (void)snprintf(prompt, sizeof(prompt), "  Username [%s]: ",
                           settings->username);
        } else {
            (void)snprintf(prompt, sizeof(prompt), "  Username: ");
        }
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] != '\0') {
            size_t name_length = strlen(answer);
            bool valid = name_length > 0U && name_length <= 31U &&
                ((answer[0] >= 'a' && answer[0] <= 'z') || answer[0] == '_');
            for (size_t index = 1U; valid && index < name_length; index++) {
                char character = answer[index];
                if (!((character >= 'a' && character <= 'z') ||
                      (character >= '0' && character <= '9') ||
                      character == '_' || character == '-')) {
                    valid = false;
                }
            }
            if (!valid) {
                ui_printf("  Use 1-31 lowercase letters, digits, underscores, or hyphens; start with a letter or underscore.\n");
                continue;
            }
            (void)snprintf(settings->username, sizeof(settings->username), "%s", answer);
        } else if (settings->username[0] == '\0') {
            ui_printf("  Use 1-31 lowercase letters, digits, underscores, or hyphens; start with a letter or underscore.\n");
            continue;
        }
        enum tt_action action = tt_confirm_step("username", settings->username, true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask the username only. */
            continue;
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(settings->username, sizeof(settings->username), "%s",
                           previous);
        }
        return action;
    }
}

static enum tt_action tt_step_hostname(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Hostname");
    char previous[64];

    (void)snprintf(previous, sizeof(previous), "%s", settings->hostname);
    if (revisit && settings->hostname[0] != '\0') {
        enum tt_action action = tt_confirm_step("hostname", settings->hostname, true);
        if (action != TT_ACTION_RESTART) {
            return action;
        }
    }
    for (;;) {
        const char *default_hostname = settings->hostname[0] != '\0'
            ? settings->hostname : settings->username;
        if (default_hostname[0] == '\0') {
            ui_printf("  Username must be set before the hostname.\n");
            return TT_ACTION_ERROR;
        }
        char answer[64];
        char prompt[128];
        (void)snprintf(prompt, sizeof(prompt), "  Hostname [%s]: ", default_hostname);
        if (tt_read_wizard_line(prompt, answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (answer[0] == '\0') {
            (void)snprintf(settings->hostname, sizeof(settings->hostname), "%s",
                           default_hostname);
        } else {
            size_t host_length = strlen(answer);
            bool valid = host_length > 0U && host_length <= 63U &&
                ((answer[0] >= 'a' && answer[0] <= 'z') ||
                 (answer[0] >= '0' && answer[0] <= '9'));
            for (size_t index = 1U; valid && index < host_length; index++) {
                char character = answer[index];
                if (!((character >= 'a' && character <= 'z') ||
                      (character >= '0' && character <= '9') ||
                      character == '-')) {
                    valid = false;
                }
            }
            if (valid && answer[host_length - 1U] == '-') {
                valid = false;
            }
            if (!valid) {
                ui_printf("  Use up to 63 lowercase letters, digits, or internal hyphens.\n");
                continue;
            }
            (void)snprintf(settings->hostname, sizeof(settings->hostname), "%s", answer);
        }
        enum tt_action action = tt_confirm_step("hostname", settings->hostname, true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask the hostname only. */
            continue;
        }
        if (action == TT_ACTION_BACK) {
            (void)snprintf(settings->hostname, sizeof(settings->hostname), "%s",
                           previous);
        }
        return action;
    }
}

static enum tt_action tt_step_password(struct tt_install_settings *settings, bool revisit)
{
    tui_step_start("Password");
    if (revisit && settings->password[0] != '\0') {
        enum tt_action action = tt_confirm_step("password", "********", true);
        if (action == TT_ACTION_NEXT) {
            return TT_ACTION_NEXT;
        }
        if (action == TT_ACTION_BACK) {
            (void)memset(settings->password, 0, sizeof(settings->password));
            return TT_ACTION_BACK;
        }
        /* Re-enter: forget the stored password and ask for a new one below. */
        (void)memset(settings->password, 0, sizeof(settings->password));
    }
    for (;;) {
        char password[256];
        char password_again[256];
        struct termios terminal_state;
        bool echo_disabled = false;
        bool password_ok = false;

        (void)memset(settings->password, 0, sizeof(settings->password));
        (void)memset(password, 0, sizeof(password));
        (void)memset(password_again, 0, sizeof(password_again));
        if (tcgetattr(STDIN_FILENO, &terminal_state) == 0) {
            struct termios hidden_state = terminal_state;
            hidden_state.c_lflag &= (tcflag_t)~ECHO;
            if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden_state) == 0) {
                echo_disabled = true;
            }
        }
        unsigned int attempts = 0U;
        while (!password_ok) {
            bool first = tt_read_wizard_line("  Password (8+ characters): ", password,
                                             sizeof(password)) == 0;
            ui_printf("\n");
            if (!first) {
                if (echo_disabled) {
                    (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &terminal_state);
                }
                (void)memset(password, 0, sizeof(password));
                (void)memset(password_again, 0, sizeof(password_again));
                return TT_ACTION_CANCEL;
            }
            if (password[0] == '\0') {
                /* An empty answer is not a failed attempt; ask again. */
                ui_printf("  Enter a password with at least 8 characters.\n");
                continue;
            }
            bool second = tt_read_wizard_line("  Confirm password: ", password_again,
                                              sizeof(password_again)) == 0;
            ui_printf("\n");
            if (!second) {
                if (echo_disabled) {
                    (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &terminal_state);
                }
                (void)memset(password, 0, sizeof(password));
                (void)memset(password_again, 0, sizeof(password_again));
                return TT_ACTION_CANCEL;
            }
            password_ok = strlen(password) >= 8U &&
                strcmp(password, password_again) == 0 &&
                strchr(password, ':') == NULL && strchr(password, '\t') == NULL;
            if (!password_ok) {
                attempts++;
                ui_printf("  Passwords must match, contain at least 8 characters, and not contain a colon.\n");
                if (attempts >= 3U) {
                    break;
                }
                (void)memset(password, 0, sizeof(password));
                (void)memset(password_again, 0, sizeof(password_again));
            }
        }
        if (echo_disabled) {
            (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &terminal_state);
        }
        if (!password_ok) {
            (void)memset(password, 0, sizeof(password));
            (void)memset(password_again, 0, sizeof(password_again));
            return TT_ACTION_ERROR;
        }
        (void)snprintf(settings->password, sizeof(settings->password), "%s", password);
        (void)memset(password, 0, sizeof(password));
        (void)memset(password_again, 0, sizeof(password_again));
        enum tt_action action = tt_confirm_step("password", "********", true);
        if (action == TT_ACTION_RESTART) {
            /* Re-ask the password only; the next loop clears the old value. */
            continue;
        }
        if (action == TT_ACTION_BACK) {
            (void)memset(settings->password, 0, sizeof(settings->password));
        }
        return action;
    }
}

static void tt_print_review(const struct tt_install_settings *settings)
{
    char size_text[32];
    char disk_value[192];
    tt_format_disk_size(settings->disk_size_bytes, size_text, sizeof(size_text));
    (void)snprintf(disk_value, sizeof(disk_value),
                   "/dev/%s (%s)  ALL DATA WILL BE ERASED",
                   settings->disk_name, size_text);
    ui_section("Review installation");
    ui_field("disk", disk_value);
    const char *profile_text = "Minimal";
    if (strcmp(settings->profile, "desktop") == 0) {
        profile_text = "TD Desktop";
    } else if (strcmp(settings->profile, "server") == 0) {
        profile_text = "Server";
    }
    ui_field("type", profile_text);
    if (strcmp(settings->profile, "desktop") == 0) {
        ui_field("graphics", tt_gpu_display(settings->gpu));
        if (strcmp(settings->gpu, "intel") == 0) {
            ui_field("wi-fi", settings->wifi);
            ui_field("bluetooth", settings->bluetooth);
        }
    }
    if (strcmp(settings->profile, "server") == 0) {
        ui_field("tmgit", settings->tmgit);
    } else {
        ui_field("tmgit", "-");
    }
    ui_field("name", settings->full_name);
    ui_field("username", settings->username);
    ui_field("hostname", settings->hostname);
    ui_field("password", "********");
}

static enum tt_action tt_step_review(struct tt_install_settings *settings)
{
    tui_step_start("Review and install");
    char answer[16];

    tt_print_review(settings);
    for (;;) {
        if (tt_read_wizard_line("  [Y] install  [b] back to password: ",
                         answer, sizeof(answer)) != 0) {
            return TT_ACTION_CANCEL;
        }
        if (strcasecmp(answer, "y") == 0 || strcasecmp(answer, "yes") == 0) {
            return TT_ACTION_INSTALL;
        }
        if (strcasecmp(answer, "b") == 0 || strcasecmp(answer, "back") == 0) {
            return TT_ACTION_BACK;
        }
        ui_printf("  Enter y to install or b to go back.\n");
    }
}

static int tt_run_installation(struct tt_install_settings *settings)
{
    char password_path[] = "/run/tmos-install-password.XXXXXX";
    int password_fd = mkstemp(password_path);
    if (password_fd < 0 || fchmod(password_fd, S_IRUSR | S_IWUSR) != 0) {
        if (password_fd >= 0) {
            (void)close(password_fd);
            (void)unlink(password_path);
        }
        ui_printf("  Could not securely save installation credentials.\n");
        return EXIT_FAILURE;
    }
    FILE *password_file = fdopen(password_fd, "w");
    bool password_saved = password_file != NULL;
    if (password_file == NULL) {
        (void)close(password_fd);
    }
    if (password_saved && fprintf(password_file, "%s\n", settings->password) < 0) {
        password_saved = false;
    }
    if (password_file != NULL && fclose(password_file) != 0) {
        password_saved = false;
    }
    if (!password_saved) {
        (void)unlink(password_path);
        ui_printf("  Could not securely save installation credentials.\n");
        return EXIT_FAILURE;
    }
    char device_path[160];
    int path_length = snprintf(device_path, sizeof(device_path), "/dev/%s",
                               settings->disk_name);
    if (path_length < 0 || (size_t)path_length >= sizeof(device_path)) {
        (void)unlink(password_path);
        ui_printf("  Could not construct target device path; no disk was changed.\n");
        return EXIT_FAILURE;
    }
    char gpu_option[24];
    char wifi_option[24];
    char bluetooth_option[24];
    char tmgit_option[24];
    (void)snprintf(gpu_option, sizeof(gpu_option), "--gpu=%s", settings->gpu);
    (void)snprintf(wifi_option, sizeof(wifi_option), "--wifi=%s", settings->wifi);
    (void)snprintf(bluetooth_option, sizeof(bluetooth_option), "--bluetooth=%s",
                   settings->bluetooth);
    (void)snprintf(tmgit_option, sizeof(tmgit_option), "--tmgit=%s", settings->tmgit);
    char *install_argv[] = {"/usr/libexec/tt-install-target", device_path, TT_VERSION,
                            settings->profile, settings->full_name, settings->username,
                            settings->hostname, password_path, gpu_option, wifi_option,
                            bluetooth_option, tmgit_option, NULL};
    (void)setenv("TT_INSTALL_PROFILE", settings->profile, 1);
    (void)setenv("TT_INSTALL_GPU", settings->gpu, 1);
    (void)setenv("TT_INSTALL_WIFI", settings->wifi, 1);
    (void)setenv("TT_INSTALL_BLUETOOTH", settings->bluetooth, 1);
    (void)setenv("TT_INSTALL_TMGIT", settings->tmgit, 1);
    /* The setup form can contain personal details. Remove it before opening the
     * live progress UI, rather than leaving the completed form behind it. */
    clear_install_screen();
    if (!isatty(STDOUT_FILENO)) {
        ui_printf("  Starting installation...\n");
        (void)fflush(stdout);
    }
    int command_status = run_install_target(install_argv);
    (void)unlink(password_path);
    if (command_status != 0) {
        ui_printf("  Installation failed with status %d.\n", command_status);
        return command_status;
    }
    return EXIT_SUCCESS;
}

static int configure_installation(void)
{
    struct tt_install_settings settings;
    enum tt_step step = TT_STEP_DISK;
    bool revisit_mode = false;
    struct sigaction ignore_int = {0};

    /* Ctrl+C must not abandon the form in the middle of an entry. End of input
     * (Ctrl+D) is the only key that aborts; when no disk is attached the disk
     * step offers a rescan instead of cancelling. */
    ignore_int.sa_handler = SIG_IGN;
    (void)sigemptyset(&ignore_int.sa_mask);
    (void)sigaction(SIGINT, &ignore_int, NULL);

    /* The unit starts while the live system is still bringing services up, and
     * their "[ OK ] Started ..." status lines land on tty1 after the early
     * clear. Wait for systemd to settle (bounded) and wipe the console again so
     * the first wizard screen is not mixed with the boot log. */
    (void)system("timeout 20 systemctl is-system-running --wait >/dev/null 2>&1");
    clear_install_screen();

    tt_settings_defaults(&settings);
    for (;;) {
        enum tt_action action = TT_ACTION_ERROR;
        switch (step) {
        case TT_STEP_DISK:
            action = tt_step_disk(&settings, revisit_mode);
            break;
        case TT_STEP_PROFILE:
            action = tt_step_profile(&settings, revisit_mode);
            break;
        case TT_STEP_GPU:
            action = tt_step_gpu(&settings, revisit_mode);
            break;
        case TT_STEP_WIFI:
            action = tt_step_switch("Wi-Fi support", "wi-fi", "Off", "On",
                                    settings.wifi, sizeof(settings.wifi),
                                    revisit_mode);
            break;
        case TT_STEP_BLUETOOTH:
            action = tt_step_switch("Intel Bluetooth support", "bluetooth",
                                    "Off", "On", settings.bluetooth,
                                    sizeof(settings.bluetooth), revisit_mode);
            break;
        case TT_STEP_TMGIT:
            action = tt_step_switch("TMGit", "tmgit", "Off", "On",
                                    settings.tmgit, sizeof(settings.tmgit),
                                    revisit_mode);
            break;
        case TT_STEP_NAME:
            action = tt_step_name(&settings, revisit_mode);
            break;
        case TT_STEP_USERNAME:
            action = tt_step_username(&settings, revisit_mode);
            break;
        case TT_STEP_HOSTNAME:
            action = tt_step_hostname(&settings, revisit_mode);
            break;
        case TT_STEP_PASSWORD:
            action = tt_step_password(&settings, revisit_mode);
            break;
        case TT_STEP_REVIEW:
            action = tt_step_review(&settings);
            break;
        case TT_STEP_COUNT:
            action = TT_ACTION_ERROR;
            break;
        }
        if (action == TT_ACTION_NEXT) {
            step = tt_step_next(step, &settings);
            if (step == TT_STEP_COUNT) {
                (void)memset(&settings, 0, sizeof(settings));
                return EXIT_FAILURE;
            }
        } else if (action == TT_ACTION_BACK) {
            /* From now on, steps already answered show their stored value and
             * offer [Y] next / [r] re-enter / [b] back instead of re-asking. */
            revisit_mode = true;
            step = tt_step_prev(step, &settings);
        } else if (action == TT_ACTION_RESTART) {
            /* Steps re-ask their own field, so a restart never discards the
             * rest of the form. Re-run the same step as a safe fallback. */
        } else if (action == TT_ACTION_CANCEL) {
            (void)memset(&settings, 0, sizeof(settings));
            ui_printf("  Installation cancelled; no disk was changed.\n");
            return EXIT_SUCCESS;
        } else if (action == TT_ACTION_INSTALL) {
            if (strcmp(settings.profile, "desktop") == 0 && !tt_gpu_is_valid(settings.gpu)) {
                ui_printf("  TD Desktop requires a graphics target (AMD, Intel N100, or VM).\n");
                step = TT_STEP_GPU;
                continue;
            }
            int status = tt_run_installation(&settings);
            (void)memset(&settings, 0, sizeof(settings));
            return status;
        } else {
            (void)memset(&settings, 0, sizeof(settings));
            return EXIT_FAILURE;
        }
    }
}

static int preview_disk_selection(void)
{
    return configure_installation();
}

static void print_help(const char *program)
{
    (void)printf("Usage: %s [--help|--version|--check]\n", program);
    (void)puts("TMOS (Time Mini OS) text installer using Fedora Everything repositories.");
}

static int preflight(void)
{
    bool root_ok = has_root_privileges();
    bool uefi_ok = has_uefi_firmware();
    bool arch_ok = has_supported_architecture();

    ui_section("System check");
    ui_field("architecture", arch_ok ? "x86_64" : "unsupported (requires x86_64)");
    ui_field("firmware", uefi_ok ? "UEFI" : "unsupported (requires UEFI)");
    ui_field("privileges", root_ok ? "root" : "not root");
    show_devices("storage", "/sys/block", "");
    show_installation_media();

    if (!arch_ok || !uefi_ok || !root_ok) {
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int run_installation_workflow(void)
{
    return preview_disk_selection();
}

int main(int argc, char **argv)
{
    (void)setlocale(LC_ALL, "");
    (void)setvbuf(stdout, NULL, _IOLBF, 0U);

    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        print_help(argv[0]);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        (void)printf("TMOS Installer %s\n", TT_VERSION);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "--check") == 0) {
        return preflight();
    }
    if (argc != 1) {
        print_help(argv[0]);
        return EXIT_FAILURE;
    }

    ui_rule('=');
    ui_printf("  TMOS Installer\n");
    ui_rule('=');
    ui_field("version", TT_VERSION);
    if (preflight() != EXIT_SUCCESS) {
        return EXIT_FAILURE;
    }
    return run_installation_workflow();
}
