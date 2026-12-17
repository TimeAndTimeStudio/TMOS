#define main tt_embedded_program_main
#include "../src/main.c"
#undef main

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <pty.h>
#include <sys/ioctl.h>

static void replace_stdin_with_text(const char *text)
{
    int descriptors[2];
    size_t remaining = strlen(text);
    const char *cursor = text;

    assert(pipe(descriptors) == 0);
    while (remaining > 0U) {
        ssize_t written = write(descriptors[1], cursor, remaining);
        assert(written > 0);
        cursor += (size_t)written;
        remaining -= (size_t)written;
    }
    assert(close(descriptors[1]) == 0);
    assert(dup2(descriptors[0], STDIN_FILENO) == STDIN_FILENO);
    assert(close(descriptors[0]) == 0);
    clearerr(stdin);
}

static void test_safe_tokens(void)
{
    assert(tt_is_safe_token("disk-1", 16U));
    assert(tt_is_safe_token("root_0.ext4", 16U));
    assert(!tt_is_safe_token("", 16U));
    assert(!tt_is_safe_token("/dev/sda", 16U));
    assert(!tt_is_safe_token("two words", 16U));
    assert(!tt_is_safe_token("too-long", 3U));
    assert(!tt_is_safe_token(NULL, 16U));
}

static void test_bounded_input(void)
{
    char buffer[16];

    replace_stdin_with_text("hello\n");
    assert(tt_read_line("", buffer, sizeof(buffer)) == 0);
    assert(strcmp(buffer, "hello") == 0);

    replace_stdin_with_text("123456789012345\n");
    assert(tt_read_line("", buffer, sizeof(buffer)) == 0);
    assert(strcmp(buffer, "123456789012345") == 0);

    replace_stdin_with_text("12345678901234567890\n");
    assert(tt_read_line("", buffer, sizeof(buffer)) == -1);
    assert(errno == EMSGSIZE);

    replace_stdin_with_text("");
    assert(tt_read_line("", buffer, sizeof(buffer)) == -1);
}

static void test_clear_screen_is_silent_without_tty(void)
{
    int saved_stdout = dup(STDOUT_FILENO);
    int capture[2];
    char output[32];
    assert(saved_stdout >= 0 && pipe(capture) == 0);
    (void)fflush(stdout);
    assert(dup2(capture[1], STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(capture[1]) == 0);
    clear_install_screen();
    (void)fflush(stdout);
    assert(dup2(saved_stdout, STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(saved_stdout) == 0);
    assert(read(capture[0], output, sizeof(output)) == 0);
    assert(close(capture[0]) == 0);
}

static void test_subprocess_status(void)
{
    char *success_argv[] = {"/bin/true", NULL};
    char *failure_argv[] = {"/bin/false", NULL};
    char *missing_argv[] = {"/definitely/not/a/real/tmos-command", NULL};
    char *invalid_argv[] = {NULL};

    assert(tt_run_command(success_argv) == 0);
    assert(tt_run_command(failure_argv) == 1);
    assert(tt_run_command(missing_argv) == 127);
    assert(tt_run_command(invalid_argv) == -1);
    assert(errno == EINVAL);
}

static void test_install_event_tracking(void)
{
    struct tt_install_ui ui = {.interactive = true};
    char declared[] = "{\"kind\":\"plan_stage\",\"id\":\"gnome-profile-action\",\"label\":\"Installing GNOME\"}";
    char ssh_declared[] = "{\"kind\":\"plan_stage\",\"id\":\"ssh-package-check\",\"label\":\"Checking system SSH packages\"}";
    char boot_declared[] = "{\"kind\":\"plan_stage\",\"id\":\"initramfs-build\",\"label\":\"Building initramfs\"}";
    char locked[] = "{\"kind\":\"plan_lock\"}";
    char running[] = "{\"kind\":\"stage\",\"id\":\"gnome-profile-action\",\"label\":\"Installing GNOME\",\"state\":\"RUN\",\"reason\":\"Running.\"}";
    char phase[] = "{\"kind\":\"phase\",\"stage_id\":\"gnome-profile-action\",\"phase_id\":\"dnf\",\"weight\":1}";
    char progress[] = "{\"kind\":\"progress\",\"stage_id\":\"gnome-profile-action\",\"phase_id\":\"dnf\",\"completed\":3,\"total\":4,\"unit\":\"packages\",\"source\":\"dnf5\"}";
    char transfer_phase[] = "{\"kind\":\"phase\",\"stage_id\":\"gnome-profile-action\",\"phase_id\":\"transfer\",\"weight\":100}";
    char transfer_progress[] = "{\"kind\":\"progress\",\"stage_id\":\"gnome-profile-action\",\"phase_id\":\"transfer\",\"completed\":8,\"total\":100,\"unit\":\"bytes\",\"source\":\"test\"}";
    char finished[] = "{\"kind\":\"stage\",\"id\":\"gnome-profile-action\",\"label\":\"\",\"state\":\"DONE\",\"reason\":\"Step completed.\"}";
    char skipped[] = "{\"kind\":\"stage\",\"id\":\"ssh-package-check\",\"label\":\"Checking system SSH packages\",\"state\":\"SKIP\",\"reason\":\"No system OpenSSH packages were present.\"}";

    handle_install_event(&ui, declared);
    handle_install_event(&ui, ssh_declared);
    handle_install_event(&ui, boot_declared);
    handle_install_event(&ui, locked);
    handle_install_event(&ui, running);
    assert(ui.step_count == 3U);
    assert(strcmp(ui.steps[0].name, "Installing GNOME") == 0);
    assert(strcmp(ui.steps[0].id, "gnome-profile-action") == 0);
    assert(strcmp(ui.steps[0].state, "RUN") == 0);
    handle_install_event(&ui, phase);
    handle_install_event(&ui, progress);
    assert(install_step_progress(&ui.steps[0]) == 75);
    handle_install_event(&ui, transfer_phase);
    handle_install_event(&ui, transfer_progress);
    assert(install_step_progress(&ui.steps[0]) == 75);
    char regressed[] = "{\"kind\":\"progress\",\"stage_id\":\"gnome-profile-action\",\"phase_id\":\"dnf\",\"completed\":1,\"total\":4,\"unit\":\"packages\",\"source\":\"regression-fixture\"}";
    handle_install_event(&ui, regressed);
    assert(install_step_progress(&ui.steps[0]) == 75);
    handle_install_event(&ui, finished);
    assert(ui.step_count == 3U);
    assert(strcmp(ui.steps[0].state, "DONE") == 0);
    assert(strcmp(ui.steps[0].name, "Installing GNOME") == 0);
    handle_install_event(&ui, skipped);
    assert(ui.step_count == 3U);
    assert(strcmp(ui.steps[1].state, "SKIP") == 0);
    char unknown[] = "{\"kind\":\"stage\",\"id\":\"unplanned\",\"label\":\"Made up row\",\"state\":\"RUN\"}";
    handle_install_event(&ui, unknown);
    assert(ui.step_count == 3U);
    assert(ui.plan_errors == 1U);
    char failed[] = "{\"kind\":\"stage\",\"id\":\"initramfs-build\",\"label\":\"Building initramfs\",\"state\":\"FAIL\",\"reason\":\"Failed with exit 1.\"}";
    handle_install_event(&ui, failed);
    assert(strcmp(ui.error, "Failed with exit 1.") == 0);
    assert(strcmp(ui.failed_step, "Building initramfs") == 0);
}

static void test_install_plan_first_frame_waits_for_lock(void)
{
    int master = -1, slave = -1;
    int saved_stdin = dup(STDIN_FILENO), saved_stdout = dup(STDOUT_FILENO);
    struct winsize size = {.ws_row = 24, .ws_col = 80};
    char first[] = "{\"kind\":\"plan_stage\",\"id\":\"one\",\"label\":\"First TODO row\"}";
    char second[] = "{\"kind\":\"plan_stage\",\"id\":\"two\",\"label\":\"Second TODO row\"}";
    char lock[] = "{\"kind\":\"plan_lock\"}";
    char running[] = "{\"kind\":\"stage\",\"id\":\"one\",\"label\":\"First TODO row\",\"state\":\"RUN\"}";
    char output[4096] = {0};
    ssize_t count;
    struct tt_install_ui ui = {.interactive = true, .terminal_active = true, .started = 1};

    assert(saved_stdin >= 0 && saved_stdout >= 0);
    assert(openpty(&master, &slave, NULL, NULL, &size) == 0);
    assert(dup2(slave, STDIN_FILENO) == STDIN_FILENO);
    assert(dup2(slave, STDOUT_FILENO) == STDOUT_FILENO);
    assert(fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK) == 0);
    handle_install_event(&ui, first);
    handle_install_event(&ui, second);
    count = read(master, output, sizeof(output));
    assert(count <= 0);

    handle_install_event(&ui, lock);
    size_t used = 0U;
    do {
        count = read(master, output + used, sizeof(output) - 1U - used);
        if (count > 0) used += (size_t)count;
    } while (count > 0 && used < sizeof(output) - 1U);
    count = (ssize_t)used;
    assert(count > 0);
    output[used] = '\0';
    assert(strstr(output, "First TODO row") != NULL);
    assert(strstr(output, "Second TODO row") != NULL);
    assert(strstr(output, "TODO") != NULL);
    assert(strstr(output, "RUN") == NULL);
    char *hide_cursor = strstr(output, "\033[?25l");
    char *first_position = strstr(output, "\033[H");
    assert(hide_cursor != NULL && first_position != NULL && hide_cursor < first_position);
    /* The cursor stays hidden while the box owns the screen and is restored
     * only when the install screen closes (see restore_install_terminal).
     * Re-showing it after each frame made the cursor blink at the bottom
     * row for the whole install. */
    assert(strstr(output, "\033[?25h") == NULL);
    assert(ui.plan_lock_frame_drawn);

    handle_install_event(&ui, running);
    count = read(master, output, sizeof(output));
    assert(count <= 0);
    assert(strcmp(ui.steps[0].state, "RUN") == 0);

    (void)fflush(stdout);
    assert(dup2(saved_stdin, STDIN_FILENO) == STDIN_FILENO);
    assert(dup2(saved_stdout, STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(saved_stdin) == 0);
    assert(close(saved_stdout) == 0);
    assert(close(master) == 0);
    assert(close(slave) == 0);
}

static void test_predeclared_install_step_keeps_its_row_after_done(void)
{
    struct tt_install_ui ui = {.interactive = true};
    char profile[] = "{\"kind\":\"plan_stage\",\"id\":\"profile-install\",\"label\":\"Installing the GNOME profile\"}";
    char ssh[] = "{\"kind\":\"plan_stage\",\"id\":\"ssh-check\",\"label\":\"Checking system SSH packages\"}";
    char locked[] = "{\"kind\":\"plan_lock\"}";
    char running[] = "{\"kind\":\"stage\",\"id\":\"profile-install\",\"label\":\"Installing the GNOME profile\",\"state\":\"RUN\"}";
    char finished[] = "{\"kind\":\"stage\",\"id\":\"profile-install\",\"label\":\"\",\"state\":\"DONE\"}";
    char next_running[] = "{\"kind\":\"stage\",\"id\":\"ssh-check\",\"label\":\"Checking system SSH packages\",\"state\":\"RUN\"}";

    handle_install_event(&ui, profile);
    handle_install_event(&ui, ssh);
    handle_install_event(&ui, locked);
    const size_t initial_count = ui.step_count;
    handle_install_event(&ui, running);
    handle_install_event(&ui, finished);
    handle_install_event(&ui, next_running);

    assert(ui.step_count == initial_count);
    size_t previous = find_install_step(&ui, "profile-install");
    size_t current = find_install_step(&ui, "ssh-check");
    assert(previous != current);
    assert(strcmp(ui.steps[previous].name, "Installing the GNOME profile") == 0);
    assert(strcmp(ui.steps[previous].state, "DONE") == 0);
    assert(strcmp(ui.steps[current].name, "Checking system SSH packages") == 0);
    assert(strcmp(ui.steps[current].state, "RUN") == 0);
}

static void test_install_process_event_pipe(void)
{
    char *const argv[] = {
        "/bin/bash", "-c",
        "printf '{\\\"kind\\\":\\\"plan_stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf '{\\\"kind\\\":\\\"plan_lock\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf '{\\\"kind\\\":\\\"stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\",\\\"state\\\":\\\"RUN\\\",\\\"reason\\\":\\\"Starting.\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf 'mock install log line\\n'; "
        "printf '{\\\"kind\\\":\\\"stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\",\\\"state\\\":\\\"DONE\\\",\\\"reason\\\":\\\"Finished.\\\"}\\n' >&\"$INSTALL_EVENT_FD\"",
        NULL,
    };
    int saved_stdout = dup(STDOUT_FILENO);
    int capture[2];
    char output[2048] = {0};
    ssize_t count;
    assert(saved_stdout >= 0 && pipe(capture) == 0);
    (void)fflush(stdout);
    assert(dup2(capture[1], STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(capture[1]) == 0);
    assert(run_install_target(argv) == 0);
    (void)fflush(stdout);
    assert(dup2(saved_stdout, STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(saved_stdout) == 0);
    count = read(capture[0], output, sizeof(output) - 1U);
    assert(count >= 0);
    output[(size_t)count] = '\0';
    assert(strstr(output, "Mock installer step") != NULL);
    assert(strstr(output, "mock install log line") == NULL);
    assert(close(capture[0]) == 0);
}

static void test_install_process_preserves_failure_status(void)
{
    char *const argv[] = {
        "/bin/bash", "-c",
        "printf '{\\\"kind\\\":\\\"plan_stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf '{\\\"kind\\\":\\\"plan_lock\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf '{\\\"kind\\\":\\\"stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\",\\\"state\\\":\\\"RUN\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "printf '{\\\"kind\\\":\\\"stage\\\",\\\"id\\\":\\\"mock-step\\\",\\\"label\\\":\\\"Mock installer step\\\",\\\"state\\\":\\\"FAIL\\\",\\\"reason\\\":\\\"Mock command failed with exit 42.\\\"}\\n' >&\"$INSTALL_EVENT_FD\"; "
        "exit 42",
        NULL,
    };

    assert(run_install_target(argv) == 42);
}

static void test_confirm_step_parsing(void)
{
    replace_stdin_with_text("y\nr\nb\nb\ny\nn\ny\n\n");
    assert(tt_confirm_step("test", "value", true) == TT_ACTION_NEXT);
    assert(tt_confirm_step("test", "value", true) == TT_ACTION_RESTART);
    assert(tt_confirm_step("test", "value", true) == TT_ACTION_BACK);
    /* b is not an option when allow_back is false: it must be rejected, then
     * the following y advances. */
    assert(tt_confirm_step("test", "value", false) == TT_ACTION_NEXT);
    /* n is never an action; y still advances. */
    assert(tt_confirm_step("test", "value", true) == TT_ACTION_NEXT);
    /* Enter accepts the displayed value. */
    assert(tt_confirm_step("test", "value", false) == TT_ACTION_NEXT);
}

static void test_step_visibility(void)
{
    struct tt_install_settings settings;
    tt_settings_defaults(&settings);

    assert(tt_step_visible(TT_STEP_DISK, &settings));
    assert(tt_step_visible(TT_STEP_PROFILE, &settings));
    assert(tt_step_visible(TT_STEP_NAME, &settings));
    assert(tt_step_visible(TT_STEP_USERNAME, &settings));
    assert(tt_step_visible(TT_STEP_HOSTNAME, &settings));
    assert(tt_step_visible(TT_STEP_PASSWORD, &settings));
    assert(tt_step_visible(TT_STEP_REVIEW, &settings));
    assert(!tt_step_visible(TT_STEP_GPU, &settings));
    assert(!tt_step_visible(TT_STEP_WIFI, &settings));
    assert(!tt_step_visible(TT_STEP_BLUETOOTH, &settings));
    assert(!tt_step_visible(TT_STEP_TMGIT, &settings));

    (void)snprintf(settings.profile, sizeof(settings.profile), "server");
    assert(tt_step_visible(TT_STEP_TMGIT, &settings));
    assert(!tt_step_visible(TT_STEP_GPU, &settings));

    (void)snprintf(settings.profile, sizeof(settings.profile), "desktop");
    (void)snprintf(settings.gpu, sizeof(settings.gpu), "amd");
    assert(tt_step_visible(TT_STEP_GPU, &settings));
    assert(!tt_step_visible(TT_STEP_WIFI, &settings));
    assert(!tt_step_visible(TT_STEP_BLUETOOTH, &settings));

    (void)snprintf(settings.gpu, sizeof(settings.gpu), "intel");
    assert(tt_step_visible(TT_STEP_WIFI, &settings));
    assert(tt_step_visible(TT_STEP_BLUETOOTH, &settings));
}

static void test_step_next_prev_skip_conditionals(void)
{
    struct tt_install_settings settings;
    tt_settings_defaults(&settings);

    assert(tt_step_next(TT_STEP_NAME, &settings) == TT_STEP_USERNAME);
    assert(tt_step_prev(TT_STEP_NAME, &settings) == TT_STEP_PROFILE);

    (void)snprintf(settings.profile, sizeof(settings.profile), "server");
    assert(tt_step_next(TT_STEP_PROFILE, &settings) == TT_STEP_TMGIT);
    assert(tt_step_prev(TT_STEP_NAME, &settings) == TT_STEP_TMGIT);

    (void)snprintf(settings.profile, sizeof(settings.profile), "desktop");
    (void)snprintf(settings.gpu, sizeof(settings.gpu), "amd");
    assert(tt_step_next(TT_STEP_PROFILE, &settings) == TT_STEP_GPU);
    assert(tt_step_next(TT_STEP_GPU, &settings) == TT_STEP_NAME);
    assert(tt_step_prev(TT_STEP_NAME, &settings) == TT_STEP_GPU);

    (void)snprintf(settings.gpu, sizeof(settings.gpu), "intel");
    assert(tt_step_next(TT_STEP_GPU, &settings) == TT_STEP_WIFI);
    assert(tt_step_next(TT_STEP_WIFI, &settings) == TT_STEP_BLUETOOTH);
    assert(tt_step_next(TT_STEP_BLUETOOTH, &settings) == TT_STEP_NAME);
    assert(tt_step_prev(TT_STEP_NAME, &settings) == TT_STEP_BLUETOOTH);
}

static void test_back_from_password_clears_password(void)
{
    struct tt_install_settings settings;
    tt_settings_defaults(&settings);
    (void)snprintf(settings.password, sizeof(settings.password), "oldpassword");

    replace_stdin_with_text("newpass12\nnewpass12\nb\n");
    assert(tt_step_password(&settings, false) == TT_ACTION_BACK);
    assert(settings.password[0] == '\0');
}

static void test_revisit_name_keeps_value_and_advances(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.full_name, sizeof(settings.full_name), "Time");
    /* y accepts the stored value without asking for it again. */
    replace_stdin_with_text("y\n");
    assert(tt_step_name(&settings, true) == TT_ACTION_NEXT);
    assert(strcmp(settings.full_name, "Time") == 0);
}

static void test_revisit_username_reenter_falls_through_to_entry(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    /* r asks for the username only, then the new value is confirmed. */
    replace_stdin_with_text("r\nnewuser\ny\n");
    assert(tt_step_username(&settings, true) == TT_ACTION_NEXT);
    assert(strcmp(settings.username, "newuser") == 0);
}

static void test_revisit_hostname_back_keeps_value_for_later_entry(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    (void)snprintf(settings.hostname, sizeof(settings.hostname), "tmos");
    /* b goes further back; the stored hostname is restored untouched. */
    replace_stdin_with_text("b\n");
    assert(tt_step_hostname(&settings, true) == TT_ACTION_BACK);
    assert(strcmp(settings.hostname, "tmos") == 0);
}

static void test_revisit_profile_keeps_graphics_choice(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.profile, sizeof(settings.profile), "desktop");
    (void)snprintf(settings.gpu, sizeof(settings.gpu), "intel");
    replace_stdin_with_text("y\n");
    assert(tt_step_profile(&settings, true) == TT_ACTION_NEXT);
    assert(strcmp(settings.profile, "desktop") == 0);
    assert(strcmp(settings.gpu, "intel") == 0);
}

static void test_revisit_switch_keeps_value(void)
{
    struct tt_install_settings settings;
    char wifi[8];

    tt_settings_defaults(&settings);
    (void)snprintf(wifi, sizeof(wifi), "on");
    replace_stdin_with_text("y\n");
    assert(tt_step_switch("Wi-Fi support", "wi-fi", "Off", "On",
                          wifi, sizeof(wifi), true) == TT_ACTION_NEXT);
    assert(strcmp(wifi, "on") == 0);
}

static void test_revisit_password_keeps_or_clears_value(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.password, sizeof(settings.password), "secret123");
    /* y keeps the stored password without echoing or re-asking it. */
    replace_stdin_with_text("y\n");
    assert(tt_step_password(&settings, true) == TT_ACTION_NEXT);
    assert(strcmp(settings.password, "secret123") == 0);

    /* b leaves the password step backwards and forgets the value. */
    replace_stdin_with_text("b\n");
    assert(tt_step_password(&settings, true) == TT_ACTION_BACK);
    assert(settings.password[0] == '\0');

    /* r clears the stored value and asks for a new one. */
    (void)snprintf(settings.password, sizeof(settings.password), "oldpass12");
    replace_stdin_with_text("r\nnewpass12\nnewpass12\ny\n");
    assert(tt_step_password(&settings, true) == TT_ACTION_NEXT);
    assert(strcmp(settings.password, "newpass12") == 0);
}

static void test_disk_number_prompt_repeats_on_empty(void)
{
    size_t selected = 99U;

    /* Without a current disk, Enter is not a cancel: it re-prompts and then
     * accepts the next valid number. */
    replace_stdin_with_text("\n\n2\n");
    assert(tt_prompt_disk_number(3U, 3U, &selected) == 0);
    assert(selected == 1U);

    /* With a current disk, Enter keeps it. */
    selected = 99U;
    replace_stdin_with_text("\n");
    assert(tt_prompt_disk_number(3U, 1U, &selected) == 0);
    assert(selected == 1U);

    /* Out-of-range input re-prompts too. */
    selected = 99U;
    replace_stdin_with_text("9\n0\n1\n");
    assert(tt_prompt_disk_number(3U, 3U, &selected) == 0);
    assert(selected == 0U);
}

static void test_profile_restart_only_reasks_profile(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.full_name, sizeof(settings.full_name), "Time");
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    /* GNOME, re-enter this field, Server, next. */
    replace_stdin_with_text("2\nr\n3\ny\n");
    assert(tt_step_profile(&settings, false) == TT_ACTION_NEXT);
    assert(strcmp(settings.profile, "server") == 0);
    assert(strcmp(settings.full_name, "Time") == 0);
    assert(strcmp(settings.username, "time") == 0);
}

static void test_password_restart_only_reenters_password(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    replace_stdin_with_text("oldpass12\noldpass12\nr\nnewpass12\nnewpass12\ny\n");
    assert(tt_step_password(&settings, false) == TT_ACTION_NEXT);
    assert(strcmp(settings.password, "newpass12") == 0);
    assert(strcmp(settings.username, "time") == 0);
}

static void test_password_empty_enter_reasks_without_failing(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    /* Four empty Enters exceed the old three-attempt limit; the form must keep
     * asking, then accept a valid password. */
    replace_stdin_with_text("\n\n\n\nnewpass12\nnewpass12\ny\n");
    assert(tt_step_password(&settings, false) == TT_ACTION_NEXT);
    assert(strcmp(settings.password, "newpass12") == 0);
}

static void test_review_requires_explicit_yes(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.disk_name, sizeof(settings.disk_name), "nvme0n1");
    settings.disk_size_bytes = UINT64_C(500) * TT_GIB;
    (void)snprintf(settings.full_name, sizeof(settings.full_name), "Time");
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    (void)snprintf(settings.hostname, sizeof(settings.hostname), "tmos");
    (void)snprintf(settings.password, sizeof(settings.password), "secret123");
    /* Enter alone must not start the installation; y does. */
    replace_stdin_with_text("\ny\n");
    assert(tt_step_review(&settings) == TT_ACTION_INSTALL);
}

static void test_overlong_input_reprompts_instead_of_cancelling(void)
{
    struct tt_install_settings settings;
    char too_long[300];

    tt_settings_defaults(&settings);
    (void)memset(too_long, 'a', sizeof(too_long) - 1U);
    too_long[sizeof(too_long) - 1U] = '\0';
    {
        char input[400];
        int length = snprintf(input, sizeof(input), "%s\nTime\ny\n", too_long);
        assert(length > 0 && (size_t)length < sizeof(input));
        replace_stdin_with_text(input);
    }
    assert(tt_step_name(&settings, false) == TT_ACTION_NEXT);
    assert(strcmp(settings.full_name, "Time") == 0);
}

static void test_review_has_no_restart_action(void)
{
    struct tt_install_settings settings;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.disk_name, sizeof(settings.disk_name), "nvme0n1");
    settings.disk_size_bytes = UINT64_C(500) * TT_GIB;
    (void)snprintf(settings.full_name, sizeof(settings.full_name), "Time");
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    (void)snprintf(settings.hostname, sizeof(settings.hostname), "tmos");
    (void)snprintf(settings.password, sizeof(settings.password), "secret123");
    /* "r" is not an action at the review: it must be rejected, then y installs. */
    replace_stdin_with_text("r\ny\n");
    assert(tt_step_review(&settings) == TT_ACTION_INSTALL);
}

static void test_review_hides_password(void)
{
    struct tt_install_settings settings;
    int saved_stdout = dup(STDOUT_FILENO);
    int capture[2];
    char output[4096] = {0};
    ssize_t count;

    tt_settings_defaults(&settings);
    (void)snprintf(settings.disk_name, sizeof(settings.disk_name), "nvme0n1");
    settings.disk_size_bytes = UINT64_C(500) * TT_GIB;
    (void)snprintf(settings.profile, sizeof(settings.profile), "desktop");
    (void)snprintf(settings.gpu, sizeof(settings.gpu), "intel");
    (void)snprintf(settings.wifi, sizeof(settings.wifi), "on");
    (void)snprintf(settings.bluetooth, sizeof(settings.bluetooth), "off");
    (void)snprintf(settings.full_name, sizeof(settings.full_name), "Time And Time");
    (void)snprintf(settings.username, sizeof(settings.username), "time");
    (void)snprintf(settings.hostname, sizeof(settings.hostname), "tmos");
    (void)snprintf(settings.password, sizeof(settings.password), "supersecret");

    assert(saved_stdout >= 0 && pipe(capture) == 0);
    (void)fflush(stdout);
    assert(dup2(capture[1], STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(capture[1]) == 0);
    tt_print_review(&settings);
    (void)fflush(stdout);
    assert(dup2(saved_stdout, STDOUT_FILENO) == STDOUT_FILENO);
    assert(close(saved_stdout) == 0);
    count = read(capture[0], output, sizeof(output) - 1U);
    assert(count > 0);
    output[(size_t)count] = '\0';
    assert(strstr(output, "supersecret") == NULL);
    assert(strstr(output, "********") != NULL);
    assert(strstr(output, "ALL DATA WILL BE ERASED") != NULL);
    assert(strstr(output, "Time And Time") != NULL);
    assert(close(capture[0]) == 0);
}

static unsigned int count_password_files(void)
{
    DIR *directory = opendir("/run");
    unsigned int count = 0U;

    if (directory == NULL) {
        return 0U;
    }
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, "tmos-install-password.", 22U) == 0) {
            count++;
        }
    }
    (void)closedir(directory);
    return count;
}

static void test_cancel_before_password_file(void)
{
    unsigned int before = count_password_files();
    replace_stdin_with_text("");
    assert(configure_installation() == EXIT_SUCCESS);
    assert(count_password_files() == before);
}

static void test_ctrl_d_does_not_cancel_on_a_terminal(void)
{
    struct tt_install_settings settings;
    int master = -1;
    int slave = -1;
    int saved_stdin = dup(STDIN_FILENO);
    struct winsize size = {.ws_row = 24, .ws_col = 80};

    tt_settings_defaults(&settings);
    assert(saved_stdin >= 0);
    assert(openpty(&master, &slave, NULL, NULL, &size) == 0);
    assert(dup2(slave, STDIN_FILENO) == STDIN_FILENO);
    assert(close(slave) == 0);
    /* Ctrl+D on an empty line reports end-of-input once; the wizard must
     * re-prompt instead of abandoning the form, then accept the real value. */
    assert(write(master, "\004", 1) == 1);
    assert(write(master, "Time\n", 5) == 5);
    assert(write(master, "y\n", 2) == 2);
    assert(tt_step_name(&settings, false) == TT_ACTION_NEXT);
    assert(strcmp(settings.full_name, "Time") == 0);
    assert(close(master) == 0);
    assert(dup2(saved_stdin, STDIN_FILENO) == STDIN_FILENO);
    assert(close(saved_stdin) == 0);
}

static void test_ctrl_c_is_ignored_during_setup(void)
{
    struct sigaction state = {0};

    replace_stdin_with_text("");
    assert(configure_installation() == EXIT_SUCCESS);
    assert(sigaction(SIGINT, NULL, &state) == 0);
    assert(state.sa_handler == SIG_IGN);
}

int main(void)
{
    unsigned int values[] = {0U, 50U, 100U};
    char json_value[32];
    assert(tmos_cli_average_percent(values, 3U, 99U) == 50U);
    assert(tmos_cli_json_get_string("{\"value\":\"line\\nnext\"}", "value",
                                    json_value, sizeof(json_value)));
    assert(strcmp(json_value, "line\nnext") == 0);
    assert(tmos_cli_json_get_number("{\"value\":7}", "value") == 7U);
    test_safe_tokens();
    test_bounded_input();
    test_clear_screen_is_silent_without_tty();
    test_subprocess_status();
    test_install_event_tracking();
    test_install_plan_first_frame_waits_for_lock();
    test_predeclared_install_step_keeps_its_row_after_done();
    test_install_process_event_pipe();
    test_install_process_preserves_failure_status();
    test_confirm_step_parsing();
    test_step_visibility();
    test_step_next_prev_skip_conditionals();
    test_back_from_password_clears_password();
    test_revisit_name_keeps_value_and_advances();
    test_revisit_username_reenter_falls_through_to_entry();
    test_revisit_hostname_back_keeps_value_for_later_entry();
    test_revisit_profile_keeps_graphics_choice();
    test_revisit_switch_keeps_value();
    test_revisit_password_keeps_or_clears_value();
    test_disk_number_prompt_repeats_on_empty();
    test_profile_restart_only_reasks_profile();
    test_password_restart_only_reenters_password();
    test_password_empty_enter_reasks_without_failing();
    test_review_requires_explicit_yes();
    test_overlong_input_reprompts_instead_of_cancelling();
    test_review_has_no_restart_action();
    test_review_hides_password();
    test_cancel_before_password_file();
    test_ctrl_d_does_not_cancel_on_a_terminal();
    test_ctrl_c_is_ignored_during_setup();
    (void)puts("installer tests passed");
    return EXIT_SUCCESS;
}
