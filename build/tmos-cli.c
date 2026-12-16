#define _XOPEN_SOURCE 700
#include "cli_core.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_STAGES 256
#define MAX_PHASES 16
#define FIELD 512
#define EVENT_LINE 4096

struct phase {
    char id[96];
    char label[160];
    char unit[24];
    char source[64];
    unsigned long long completed;
    unsigned long long total;
    unsigned int weight;
    bool registered;
    bool automatic;
};

struct stage {
    char id[96];
    char parent[96];
    char label[FIELD];
    char state[16];
    char reason[FIELD];
    bool synthetic;
    bool planned;
    unsigned long serial;
    int last_plain_percent;
    char last_plain_state[16];
    struct phase phases[MAX_PHASES];
    size_t phase_count;
};

struct model {
    struct stage stages[MAX_STAGES];
    size_t count;
    unsigned long serial;
    bool prompt;
    pid_t prompt_group;
    bool plan_locked;
    size_t plan_errors;
    char last_plan_error[FIELD];
    bool replay;
    char title[FIELD];
};

static const char *events_file;
static const char *mirror_events_file;
static const char *plan_log_file;
static volatile sig_atomic_t caught_signal;
static volatile sig_atomic_t interrupt_count;
static volatile long interrupt_at;
static pid_t child_group = -1;

static void on_signal(int signal_number)
{
    caught_signal = signal_number;
    if (signal_number == SIGINT) {
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) interrupt_at = (long)ts.tv_sec;
        interrupt_count++;
    }
    if (child_group > 0) (void)kill(-child_group, signal_number);
}

/* Signal the child and every process that descends from it. Nested tmos-cli
 * `command` wrappers start their own process groups, so signalling only the
 * direct group can leave a grandchild (a hung worker, QEMU, dnf…) alive as an
 * orphan that still holds the log pipe open and would keep the run box frozen.
 * Descendants are resolved from /proc; if /proc is unavailable only the child
 * and its process group are signalled. Intended for the main loop only — it
 * does file I/O and must never run inside a signal handler. */
static void signal_tree(pid_t root, int sig)
{
    if (child_group > 0) (void)kill(-child_group, sig);
    if (root <= 0) return;
    (void)kill(root, sig);
    DIR *dp = opendir("/proc");
    if (dp == NULL) return;
    enum { MAXTREE = 8192 };
    pid_t tree_pid[MAXTREE];
    pid_t tree_ppid[MAXTREE];
    bool tree_hit[MAXTREE];
    size_t tree_count = 0U;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL && tree_count < MAXTREE) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char proc_path[64], statbuf[512];
        int made = snprintf(proc_path, sizeof(proc_path), "/proc/%s/stat", de->d_name);
        if (made <= 0 || (size_t)made >= sizeof(proc_path)) continue;
        FILE *stat = fopen(proc_path, "r");
        if (stat == NULL) continue;
        size_t got = fread(statbuf, 1U, sizeof(statbuf) - 1U, stat);
        (void)fclose(stat);
        statbuf[got] = '\0';
        char *close_paren = strrchr(statbuf, ')');
        if (close_paren == NULL || close_paren[1] == '\0') continue;
        unsigned long parent = 0UL;
        if (sscanf(close_paren + 1, " %*c %lu", &parent) != 1 || parent == 0UL) continue;
        tree_pid[tree_count] = (pid_t)strtoul(de->d_name, NULL, 10);
        tree_ppid[tree_count] = (pid_t)parent;
        tree_hit[tree_count] = (tree_ppid[tree_count] == root);
        tree_count++;
    }
    (void)closedir(dp);
    /* Breadth-first expansion through the pid->ppid table. */
    bool changed;
    do {
        changed = false;
        for (size_t i = 0U; i < tree_count; i++) {
            if (tree_hit[i]) continue;
            for (size_t j = 0U; j < tree_count; j++) {
                if (tree_hit[j] && tree_ppid[i] == tree_pid[j]) {
                    tree_hit[i] = true;
                    changed = true;
                    break;
                }
            }
        }
    } while (changed);
    for (size_t i = 0U; i < tree_count; i++)
        if (tree_hit[i]) (void)kill(tree_pid[i], sig);
}

struct signal_handlers {
    struct sigaction old_int;
    struct sigaction old_term;
    struct sigaction old_hup;
    bool handle_hup;
};

static void install_signal_handlers(struct signal_handlers *handlers, bool handle_hup)
{
    struct sigaction action = {0};
    action.sa_handler = on_signal;
    (void)sigemptyset(&action.sa_mask);
    (void)sigaction(SIGINT, &action, &handlers->old_int);
    (void)sigaction(SIGTERM, &action, &handlers->old_term);
    if (handle_hup) (void)sigaction(SIGHUP, &action, &handlers->old_hup);
    handlers->handle_hup = handle_hup;
}

static void restore_signal_handlers(const struct signal_handlers *handlers)
{
    (void)sigaction(SIGINT, &handlers->old_int, NULL);
    (void)sigaction(SIGTERM, &handlers->old_term, NULL);
    if (handlers->handle_hup) (void)sigaction(SIGHUP, &handlers->old_hup, NULL);
}

static void assign_child_group(pid_t group)
{
    child_group = group;
    /* A signal can arrive after handlers are installed but before fork/setpgid.
     * Remember it and forward it as soon as the child's group is known. */
    sig_atomic_t pending = caught_signal;
    if (group > 0 && pending != 0) (void)kill(-group, (int)pending);
}

static void usage(void)
{
    (void)fputs("Usage: tmos-cli run --title TITLE --root ROOT [--sudo=none|required] -- COMMAND [ARG...]\n"
                "       tmos-cli scope --events FILE [--parent ID] --entry PATH -- COMMAND [ARG...]\n"
                "       tmos-cli event --events FILE --kind stage|progress|phase|prompt|artifact|job ...\n", stderr);
}

static void json_escape(FILE *out, const char *text)
{
    const unsigned char *p = (const unsigned char *)(text == NULL ? "" : text);
    while (*p != 0U) {
        switch (*p) {
        case '"': (void)fputs("\\\"", out); break;
        case '\\': (void)fputs("\\\\", out); break;
        case '\n': (void)fputs("\\n", out); break;
        case '\r': (void)fputs("\\r", out); break;
        case '\t': (void)fputs("\\t", out); break;
        default:
            if (*p < 0x20U) (void)fprintf(out, "\\u%04x", *p);
            else (void)fputc((int)*p, out);
        }
        p++;
    }
}

static int append_event(const char *path, const char *json)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX) != 0) { (void)close(fd); return -1; }
    size_t left = strlen(json);
    const char *p = json;
    while (left > 0U) {
        ssize_t n = write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { (void)flock(fd, LOCK_UN); (void)close(fd); return -1; }
        p += n;
        left -= (size_t)n;
    }
    if (write(fd, "\n", 1U) != 1) { (void)flock(fd, LOCK_UN); (void)close(fd); return -1; }
    (void)flock(fd, LOCK_UN);
    (void)close(fd);
    return 0;
}

static void event_v(const char *path, const char *kind, ...)
{
    char json[8192];
    FILE *stream = fmemopen(json, sizeof(json), "w");
    if (stream == NULL) return;
    (void)fprintf(stream, "{\"kind\":\"%s\"", kind);
    va_list args;
    va_start(args, kind);
    const char *key;
    while ((key = va_arg(args, const char *)) != NULL) {
        const char *value = va_arg(args, const char *);
        if (strcmp(key, "synthetic") == 0 || strcmp(key, "automatic") == 0) {
            (void)fprintf(stream, ",\"%s\":%s", key, value);
        } else if (strcmp(key, "completed") == 0 || strcmp(key, "total") == 0 ||
                   strcmp(key, "weight") == 0 || strcmp(key, "exit_code") == 0 ||
                   strcmp(key, "pgid") == 0) {
            (void)fprintf(stream, ",\"%s\":%s", key, value);
        } else {
            (void)fprintf(stream, ",\"%s\":\"", key);
            json_escape(stream, value);
            (void)fputc('"', stream);
        }
    }
    va_end(args);
    (void)fputs("}", stream);
    (void)fclose(stream);
    (void)append_event(path, json);
    if (mirror_events_file != NULL && path != NULL &&
        strcmp(path, mirror_events_file) != 0)
        (void)append_event(mirror_events_file, json);
}

static bool json_get_bool(const char *line, const char *key)
{
    char needle[128];
    (void)snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(line, needle);
    if (p == NULL) return false;
    p = strchr(p, ':');
    if (p == NULL) return false;
    while (*++p == ' ' || *p == '\t') {}
    return strncmp(p, "true", 4U) == 0;
}

static struct stage *find_stage(struct model *model, const char *id, bool create)
{
    if (id == NULL || *id == '\0') return NULL;
    for (size_t i = 0U; i < model->count; i++)
        if (strcmp(model->stages[i].id, id) == 0) return &model->stages[i];
    if (!create || model->count >= MAX_STAGES) return NULL;
    struct stage *stage = &model->stages[model->count++];
    (void)memset(stage, 0, sizeof(*stage));
    (void)snprintf(stage->id, sizeof(stage->id), "%s", id);
    (void)snprintf(stage->state, sizeof(stage->state), "TODO");
    return stage;
}

static struct phase *find_phase(struct stage *stage, const char *id, bool create)
{
    if (stage == NULL || id == NULL || *id == '\0') return NULL;
    for (size_t i = 0U; i < stage->phase_count; i++)
        if (strcmp(stage->phases[i].id, id) == 0) return &stage->phases[i];
    if (!create || stage->phase_count >= MAX_PHASES) return NULL;
    struct phase *phase = &stage->phases[stage->phase_count++];
    (void)memset(phase, 0, sizeof(*phase));
    (void)snprintf(phase->id, sizeof(phase->id), "%s", id);
    phase->weight = 1U;
    return phase;
}

static void record_plan_error(struct model *model, const char *message)
{
    model->plan_errors++;
    (void)snprintf(model->last_plan_error, sizeof(model->last_plan_error), "%s", message);
    if (model->replay) return;
    if (plan_log_file != NULL) {
        int fd = open(plan_log_file, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd >= 0) {
            (void)dprintf(fd, "CLI plan error: %s\n", message);
            (void)close(fd);
        }
    }
    if (events_file != NULL)
        event_v(events_file, "plan_error", "message", message, NULL);
}

static bool stage_is_under_plan(struct model *model, const char *parent_id)
{
    char parent[96];
    (void)snprintf(parent, sizeof(parent), "%s", parent_id == NULL ? "" : parent_id);
    for (size_t hops = 0U; parent[0] != '\0' && hops < MAX_STAGES; hops++) {
        struct stage *item = find_stage(model, parent, false);
        if (item == NULL) return false;
        if (item->planned) return true;
        (void)snprintf(parent, sizeof(parent), "%s", item->parent);
    }
    return false;
}

static bool terminal_state(const char *state)
{
    return strcmp(state, "DONE") == 0 || strcmp(state, "SKIP") == 0 ||
           strcmp(state, "FAIL") == 0;
}

static void set_stage_state(struct stage *stage, const char *state, const char *reason)
{
    (void)snprintf(stage->state, sizeof(stage->state), "%s", state);
    if (reason != NULL && reason[0] != '\0')
        (void)snprintf(stage->reason, sizeof(stage->reason), "%s", reason);
}

static void apply_event(struct model *model, const char *line)
{
    char kind[64], id[96], state[16], parent[96], label[FIELD], reason[FIELD];
        (void)tmos_cli_json_get_string(line, "kind", kind, sizeof(kind));
    if (strcmp(kind, "job") == 0) {
        tmos_cli_json_get_string(line, "title", model->title, sizeof(model->title));
        return;
    }
    if (strcmp(kind, "plan_stage") == 0) {
        (void)tmos_cli_json_get_string(line, "id", id, sizeof(id));
        (void)tmos_cli_json_get_string(line, "label", label, sizeof(label));
        (void)tmos_cli_json_get_string(line, "parent", parent, sizeof(parent));
        if (model->plan_locked) {
            record_plan_error(model, "plan_stage received after plan_lock");
            return;
        }
        if (id[0] == '\0' || label[0] == '\0' || find_stage(model, id, false) != NULL) {
            record_plan_error(model, "plan_stage has an empty or duplicate ID/name");
            return;
        }
        struct stage *planned = find_stage(model, id, true);
        if (planned == NULL) {
            record_plan_error(model, "plan_stage list is full");
            return;
        }
        (void)snprintf(planned->label, sizeof(planned->label), "%s", label);
        (void)snprintf(planned->parent, sizeof(planned->parent), "%s", parent);
        planned->planned = true;
        return;
    }
    if (strcmp(kind, "plan_lock") == 0) {
        if (model->plan_locked) {
            record_plan_error(model, "duplicate plan_lock event");
            return;
        }
        size_t planned = 0U;
        for (size_t i = 0U; i < model->count; i++) if (model->stages[i].planned) planned++;
        if (planned == 0U) {
            record_plan_error(model, "plan_lock received without declared stages");
            return;
        }
        model->plan_locked = true;
        return;
    }
    if (strcmp(kind, "stage") == 0) {
        (void)tmos_cli_json_get_string(line, "id", id, sizeof(id));
        (void)tmos_cli_json_get_string(line, "state", state, sizeof(state));
        (void)tmos_cli_json_get_string(line, "parent", parent, sizeof(parent));
        (void)tmos_cli_json_get_string(line, "label", label, sizeof(label));
        (void)tmos_cli_json_get_string(line, "reason", reason, sizeof(reason));
        struct stage *stage = find_stage(model, id, false);
        if (stage == NULL) {
            if (model->plan_locked && !stage_is_under_plan(model, parent)) {
                char message[FIELD];
                (void)snprintf(message, sizeof(message), "unknown stage ID '%s' outside locked plan", id);
                record_plan_error(model, message);
                return;
            }
            stage = find_stage(model, id, true);
        }
        if (stage == NULL) return;
        if (stage->planned) {
            if (!model->plan_locked) {
                record_plan_error(model, "planned stage started before plan_lock");
                return;
            }
            if (label[0] != '\0' && strcmp(label, stage->label) != 0) {
                record_plan_error(model, "planned stage label changed after declaration");
                return;
            }
            if (parent[0] != '\0' && strcmp(parent, stage->parent) != 0) {
                record_plan_error(model, "planned stage parent changed after declaration");
                return;
            }
        }
        if (terminal_state(stage->state) && strcmp(state, stage->state) != 0) {
            record_plan_error(model, "terminal stage state cannot be reopened or changed");
            return;
        }
        if (parent[0] != '\0') (void)snprintf(stage->parent, sizeof(stage->parent), "%s", parent);
        if (label[0] != '\0') (void)snprintf(stage->label, sizeof(stage->label), "%s", label);
        if (reason[0] != '\0') (void)snprintf(stage->reason, sizeof(stage->reason), "%s", reason);
        if (strstr(line, "\"synthetic\"") != NULL)
            stage->synthetic = json_get_bool(line, "synthetic");
        if (state[0] != '\0') set_stage_state(stage, state, reason);
        if (strcmp(state, "RUN") == 0) stage->serial = ++model->serial;
        return;
    }
    if (strcmp(kind, "phase") == 0 || strcmp(kind, "progress") == 0) {
        (void)tmos_cli_json_get_string(line, "stage_id", id, sizeof(id));
        struct stage *stage = find_stage(model, id, false);
        if (stage == NULL) {
            char message[FIELD];
            (void)snprintf(message, sizeof(message), "progress event references unknown stage ID '%s'", id);
            record_plan_error(model, message);
            return;
        }
        char phase_id[96];
        (void)tmos_cli_json_get_string(line, "phase_id", phase_id, sizeof(phase_id));
        struct phase *phase = find_phase(stage, phase_id, true);
        if (phase == NULL) {
            record_plan_error(model, "stage progress phase capacity exceeded");
            return;
        }
        if (strcmp(kind, "phase") == 0) {
            (void)tmos_cli_json_get_string(line, "label", phase->label, sizeof(phase->label));
            phase->weight = (unsigned int)tmos_cli_json_get_number(line, "weight");
            if (phase->weight == 0U) phase->weight = 1U;
            phase->registered = true;
            /* Older event logs used the reserved cmd- prefix for implicit
             * command phases, before the explicit automatic flag existed. */
            phase->automatic = json_get_bool(line, "automatic") ||
                               strncmp(phase_id, "cmd-", 4U) == 0;
        } else {
            phase->completed = tmos_cli_json_get_number(line, "completed");
            phase->total = tmos_cli_json_get_number(line, "total");
            (void)tmos_cli_json_get_string(line, "unit", phase->unit, sizeof(phase->unit));
            (void)tmos_cli_json_get_string(line, "source", phase->source, sizeof(phase->source));
        }
        return;
    }
    if (strcmp(kind, "prompt") == 0) {
        (void)tmos_cli_json_get_string(line, "state", state, sizeof(state));
        model->prompt = strcmp(state, "RUN") == 0;
        unsigned long long group = tmos_cli_json_get_number(line, "pgid");
        model->prompt_group = group > 0ULL && group <= (unsigned long long)INT_MAX
            ? (pid_t)group : 0;
        return;
    }
    if (strcmp(kind, "scope_end") == 0) {
        (void)tmos_cli_json_get_string(line, "id", id, sizeof(id));
        unsigned long long code = tmos_cli_json_get_number(line, "exit_code");
        struct stage *scope = find_stage(model, id, false);
        if (scope == NULL) return;
        for (size_t i = 0U; i < model->count; i++) {
            struct stage *item = &model->stages[i];
            if (strcmp(item->state, "RUN") != 0 || item == scope) continue;
            char p[96];
            (void)snprintf(p, sizeof(p), "%s", item->parent);
            for (size_t hops = 0U; p[0] != '\0' && hops < MAX_STAGES; hops++) {
                if (strcmp(p, id) == 0) {
                    reason[0] = '\0';
                    if (code != 0ULL) (void)snprintf(reason, sizeof(reason), "scope exit %llu", code);
                    set_stage_state(item, code == 0ULL ? "DONE" : "FAIL", reason);
                    break;
                }
                struct stage *ancestor = find_stage(model, p, false);
                if (ancestor == NULL) break;
                (void)snprintf(p, sizeof(p), "%s", ancestor->parent);
            }
        }
        if (strcmp(scope->state, "RUN") == 0) {
            reason[0] = '\0';
            if (code != 0ULL) (void)snprintf(reason, sizeof(reason), "exit %llu", code);
            set_stage_state(scope, code == 0ULL ? "DONE" : "FAIL", reason);
        }
    }
}

static void model_refresh(struct model *model, off_t *offset)
{
    if (events_file == NULL) return;
    FILE *file = fopen(events_file, "r");
    if (file == NULL) return;
    if (fseeko(file, *offset, SEEK_SET) != 0) { (void)fclose(file); return; }
    char line[EVENT_LINE];
    while (fgets(line, sizeof(line), file) != NULL) {
        if (line[strlen(line) - 1U] != '\n') break;
        *offset = ftello(file);
        apply_event(model, line);
    }
    (void)fclose(file);
}

static void model_read_all(struct model *model, const char *path)
{
    model->replay = true;
    FILE *file = fopen(path, "r");
    if (file == NULL) return;
    char line[EVENT_LINE];
    while (fgets(line, sizeof(line), file) != NULL) apply_event(model, line);
    (void)fclose(file);
}

static bool is_descendant(struct model *model, struct stage *stage, const char *ancestor_id)
{
    char parent[96];
    (void)snprintf(parent, sizeof(parent), "%s", stage->parent);
    for (size_t hops = 0U; parent[0] != '\0' && hops < MAX_STAGES; hops++) {
        if (strcmp(parent, ancestor_id) == 0) return true;
        struct stage *parent_stage = find_stage(model, parent, false);
        if (parent_stage == NULL) return false;
        (void)snprintf(parent, sizeof(parent), "%s", parent_stage->parent);
    }
    return false;
}

static void close_scope_events(const char *file, const char *scope_id, const char *entry, int rc)
{
    struct model model = {0};
    model_read_all(&model, file);
    struct stage *scope = find_stage(&model, scope_id, false);
    if (scope == NULL) return;
    unsigned long causal_serial = 0UL;
    struct stage *causal = NULL;
    for (size_t i = 0U; i < model.count; i++) {
        struct stage *stage = &model.stages[i];
        if (stage->synthetic || strcmp(stage->state, "RUN") != 0 ||
            !is_descendant(&model, stage, scope_id)) continue;
        if (causal == NULL || stage->serial >= causal_serial) {
            causal = stage;
            causal_serial = stage->serial;
        }
    }
    for (size_t i = 0U; i < model.count; i++) {
        struct stage *stage = &model.stages[i];
        if (strcmp(stage->state, "RUN") != 0 || stage == scope ||
            !is_descendant(&model, stage, scope_id)) continue;
        const char *state = rc == 0 ? "DONE" : "FAIL";
        char reason[128] = "";
        if (rc != 0) {
            if (stage == causal) (void)snprintf(reason, sizeof(reason), "exit %d", rc);
            else (void)snprintf(reason, sizeof(reason), "child scope failed");
        }
        char rc_text[32]; (void)snprintf(rc_text, sizeof(rc_text), "%d", rc);
        event_v(file, "stage", "id", stage->id, "label", stage->label, "state", state,
            "parent", stage->parent, "synthetic", stage->synthetic ? "true" : "false",
            "reason", reason, NULL);
    }
    if (strcmp(scope->state, "RUN") == 0) {
        const char *state = rc == 0 ? "DONE" : "FAIL";
        char reason[64] = ""; if (rc != 0) (void)snprintf(reason, sizeof(reason), "exit %d", rc);
        event_v(file, "stage", "id", scope_id, "label", scope->label, "state", state,
            "parent", scope->parent, "synthetic", "true", "reason", reason, NULL);
    }
    char rc_text[32]; (void)snprintf(rc_text, sizeof(rc_text), "%d", rc);
    event_v(file, "scope_end", "id", scope_id, "entry", entry, "exit_code", rc_text, NULL);
}

static void stage_roots(struct model *model, struct stage **roots, size_t *count)
{
    *count = 0U;
    bool has_pending_plan = false;
    for (size_t i = 0U; i < model->count; i++)
        if (model->stages[i].planned) { has_pending_plan = true; break; }
    /* A plan arrives as several append-only events. Do not render a partial
     * TODO list while the workflow is still registering the remaining rows. */
    if (!model->plan_locked && has_pending_plan) return;
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *item = &model->stages[i];
        if (model->plan_locked) {
            if (item->planned && *count < MAX_STAGES) roots[(*count)++] = item;
            continue;
        }
        if (item->synthetic || item->label[0] == '\0') continue;
        char parent[96];
        (void)snprintf(parent, sizeof(parent), "%s", item->parent);
        bool visible_parent = false;
        for (size_t hops = 0U; parent[0] != '\0' && hops < MAX_STAGES; hops++) {
            struct stage *ancestor = find_stage(model, parent, false);
            if (ancestor == NULL) break;
            if (!ancestor->synthetic && ancestor->label[0] != '\0') { visible_parent = true; break; }
            (void)snprintf(parent, sizeof(parent), "%s", ancestor->parent);
        }
        if (!visible_parent && *count < MAX_STAGES) roots[(*count)++] = item;
    }
}

static bool stage_is_direct_child(struct model *model, const struct stage *parent,
                                 const struct stage *candidate)
{
    if (candidate == parent || candidate->synthetic || candidate->label[0] == '\0')
        return false;
    char ancestor_id[96];
    (void)snprintf(ancestor_id, sizeof(ancestor_id), "%s", candidate->parent);
    for (size_t hops = 0U; ancestor_id[0] != '\0' && hops < MAX_STAGES; hops++) {
        if (strcmp(ancestor_id, parent->id) == 0) return true;
        struct stage *ancestor = find_stage(model, ancestor_id, false);
        if (ancestor == NULL) return false;
        if (!ancestor->synthetic && ancestor->label[0] != '\0') return false;
        (void)snprintf(ancestor_id, sizeof(ancestor_id), "%s", ancestor->parent);
    }
    return false;
}

static bool stage_has_detail_progress(struct model *model, struct stage *stage,
                                      size_t depth)
{
    if (depth >= MAX_STAGES) return false;
    for (size_t i = 0U; i < stage->phase_count; i++) {
        if (stage->phases[i].registered && !stage->phases[i].automatic)
            return true;
        if (stage->phases[i].source[0] != '\0' &&
            strcmp(stage->phases[i].source, "subtask") != 0) return true;
    }
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *child = &model->stages[i];
        if (stage_is_direct_child(model, stage, child) &&
            stage_has_detail_progress(model, child, depth + 1U)) return true;
    }
    return false;
}

static int stage_progress_depth(struct model *model, struct stage *stage, size_t depth)
{
    if (strcmp(stage->state, "DONE") == 0) return 100;
    if (strcmp(stage->state, "TODO") == 0) return 0;
    if (strcmp(stage->state, "SKIP") == 0) return -1;
    if (depth >= MAX_STAGES) return 0;

    /* An explicit phase plan already includes the work performed by nested
     * scripts. Its fixed denominator is authoritative even before its first
     * counter arrives; adding child stages would count the same work twice
     * and make progress fall whenever another helper starts. */
    unsigned long long planned_sum = 0ULL, planned_weight = 0ULL;
    for (size_t i = 0U; i < stage->phase_count; i++) {
        const struct phase *phase = &stage->phases[i];
        if (!phase->registered || phase->automatic) continue;
        planned_sum += (phase->total == 0ULL ? 0U :
            tmos_cli_percent(phase->completed, phase->total)) * phase->weight;
        planned_weight += phase->weight;
    }
    if (planned_weight > 0ULL) {
        unsigned long long percent = planned_sum / planned_weight;
        return percent > 99ULL ? 99 : (int)percent;
    }

    size_t child_count = 0U;
    for (size_t i = 0U; i < model->count; i++)
        if (stage_is_direct_child(model, stage, &model->stages[i])) child_count++;

    bool child_has_detail = false;
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *child = &model->stages[i];
        if (stage_is_direct_child(model, stage, child) &&
            stage_has_detail_progress(model, child, depth + 1U)) {
            child_has_detail = true;
            break;
        }
    }
    bool wrapper_has_parser_progress = false;
    for (size_t i = 0U; i < stage->phase_count; i++) {
        const struct phase *phase = &stage->phases[i];
        if (phase->source[0] != '\0' && strcmp(phase->source, "subtask") != 0 &&
            strcmp(phase->source, "counter") != 0) wrapper_has_parser_progress = true;
    }
    bool use_wrapper_progress = child_count > 0U && !child_has_detail &&
                                wrapper_has_parser_progress;

    unsigned long long sum = 0ULL;
    unsigned long long total_weight = 0ULL;
    for (size_t i = 0U; i < stage->phase_count; i++) {
            const struct phase *phase = &stage->phases[i];
        /* Wrapper/script output can mirror the child-stage work. Prefer the
         * child breakdown in that case instead of counting the same command
         * both as a parser phase and as its detailed stages. */
        bool shell_wrapper = strcmp(phase->label, "bash") == 0 ||
                             strcmp(phase->label, "sh") == 0;
        if (child_count > 0U &&
            (strcmp(phase->source, "subtask") == 0 ||
             (shell_wrapper && child_has_detail))) continue;
        sum += (phase->total == 0ULL ? 0U :
            tmos_cli_percent(phase->completed, phase->total)) * phase->weight;
        total_weight += phase->weight;
    }
    for (size_t i = 0U; i < model->count && !use_wrapper_progress; i++) {
        struct stage *child = &model->stages[i];
        if (!stage_is_direct_child(model, stage, child)) continue;
        int percent = stage_progress_depth(model, child, depth + 1U);
        sum += (percent < 0 ? 100ULL : (unsigned long long)percent);
        total_weight++;
    }
    if (total_weight == 0ULL) return 0;
    unsigned int pct = (unsigned int)(sum / total_weight);
    return pct > 99U ? 99 : (int)pct;
}

static int stage_progress(struct model *model, struct stage *stage)
{
    return stage_progress_depth(model, stage, 0U);
}

static bool utf8_terminal(void)
{
    const char *locale_name = setlocale(LC_CTYPE, "");
    return locale_name != NULL && (strstr(locale_name, "UTF-8") != NULL ||
                                   strstr(locale_name, "utf8") != NULL ||
                                   strstr(locale_name, "UTF8") != NULL);
}

static void term_size(size_t *rows, size_t *cols)
{
    struct winsize size = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row > 0U && size.ws_col > 0U) {
        *rows = size.ws_row; *cols = size.ws_col;
    } else { *rows = 24U; *cols = 80U; }
}

static void clear_box_screen(void)
{
    (void)fflush(stdout);
    (void)fputs("\033[H\033[2J", stdout);
    (void)fflush(stdout);
}

static void draw_compact_line(const char *text, size_t columns, bool utf8)
{
    char clipped[FIELD * 2];
    size_t width = tmos_cli_clip(text, columns, clipped, sizeof(clipped), utf8);
    (void)fputs(clipped, stdout);
    for (size_t i = width; i < columns; i++) (void)fputc(' ', stdout);
    (void)fputc('\n', stdout);
}

static void draw_compact_centered_line(size_t row, const char *text,
                                       size_t columns, bool utf8)
{
    char clipped[FIELD * 2];
    size_t width = tmos_cli_clip(text, columns, clipped, sizeof(clipped), utf8);
    size_t left = columns > width ? (columns - width) / 2U : 0U;
    (void)printf("\033[%zu;%zuH\033[2K", row, left + 1U);
    (void)fputs(clipped, stdout);
}

static void draw_compact_box(struct model *model, struct timespec started,
                             const char *notice)
{
    size_t rows, columns;
    term_size(&rows, &columns);
    bool utf8 = utf8_terminal();
    struct stage *roots[MAX_STAGES];
    size_t root_count = 0U;
    stage_roots(model, roots, &root_count);
    struct stage *active = NULL;
    for (size_t i = 0U; i < root_count; i++)
        if (strcmp(roots[i]->state, "RUN") == 0 &&
            (active == NULL || roots[i]->serial >= active->serial)) active = roots[i];
    (void)started;
    char line[FIELD * 2];
    (void)snprintf(line, sizeof(line), "%s",
        model->title[0] == '\0' ? "TMOS BUILD" : model->title);
    (void)fputs("\033[?25l", stdout);
    (void)fputs("\033[H", stdout);
    if (rows > 0U) draw_compact_line(line, columns, utf8);
    if (rows > 1U) {
        if (active != NULL)
            (void)snprintf(line, sizeof(line), "[%s] %s %d%%", active->state,
                           active->label, stage_progress(model, active));
        else (void)snprintf(line, sizeof(line), "No active build step");
        draw_compact_line(line, columns, utf8);
    }
    if (rows > 2U && notice != NULL && notice[0] != '\0')
        draw_compact_centered_line(3U, notice, columns, utf8);
    (void)printf("\033[%zu;1H", rows);
    (void)fflush(stdout);
}

/* When the build controller enables smooth progress, walk the displayed
 * percentage toward the real one a few points per frame instead of letting a
 * completed sub-phase jump the bar by its whole weight. Real progress remains
 * authoritative: the animation never overshoots the target and never runs
 * backwards. */
static bool box_anim_pending = false;

static void draw_box(struct model *model, struct timespec started, bool no_attr,
                    const char *notice)
{
    struct stage *roots[MAX_STAGES];
    struct tmos_cli_stage_view view[MAX_STAGES];
    size_t root_count = 0U, rows, cols;
    static int display_percent[MAX_STAGES];
    static char display_id[MAX_STAGES][96];
    static bool display_valid[MAX_STAGES];
    const char *smooth_env = getenv("TMOS_CLI_SMOOTH_PROGRESS");
    bool smooth = smooth_env != NULL && strcmp(smooth_env, "0") != 0;
    stage_roots(model, roots, &root_count);
    term_size(&rows, &cols);
    box_anim_pending = false;
    for (size_t i = 0U; i < root_count; i++) {
        int target = stage_progress(model, roots[i]);
        if (!smooth || !display_valid[i] || strcmp(display_id[i], roots[i]->id) != 0) {
            display_valid[i] = true;
            (void)snprintf(display_id[i], sizeof(display_id[i]), "%s", roots[i]->id);
            display_percent[i] = target;
        } else if (display_percent[i] < target) {
            int remaining = target - display_percent[i];
            int step = (remaining + 3) / 4;
            if (step < 1) step = 1;
            display_percent[i] += step;
            if (display_percent[i] > target) display_percent[i] = target;
            box_anim_pending = display_percent[i] < target;
        } else if (display_percent[i] > target) {
            display_percent[i] = target;
        }
        if (strcmp(roots[i]->state, "DONE") == 0) display_percent[i] = 100;
        view[i].label = roots[i]->label;
        view[i].state = roots[i]->state;
        view[i].percent = display_percent[i];
        view[i].serial = roots[i]->serial;
    }
    if (!tmos_cli_draw_progress_box(rows, cols, utf8_terminal(), no_attr,
        model->title[0] == '\0' ? "TMOS BUILD" : model->title, "",
        view, root_count, notice))
        draw_compact_box(model, started, notice);
}

/* A previous full-screen command can leave origin mode or a restricted
 * scrolling region enabled. Reset both after entering the alternate screen so
 * the box is always drawn against the complete terminal grid. */
static void enter_box_screen(void)
{
    (void)fputs("\033[?1049h\033[?6l\033[r\033[H\033[2J\033[?12l", stdout);
    (void)fflush(stdout);
}

static void leave_box_screen(void)
{
    /* Leave the user's terminal in a usable default state, even if a command
     * before the build had left a custom scroll region/origin mode behind. */
    (void)fputs("\033[?6l\033[r\033[?25h\033[?12h\033[?1049l", stdout);
    (void)fflush(stdout);
}

static bool filter_terminal_input(int tty_fd, const struct termios *original)
{
    struct termios filtered = *original;
    filtered.c_lflag &= (tcflag_t)~(ICANON | ECHO | ECHONL | ISIG | IEXTEN);
    filtered.c_iflag &= (tcflag_t)~(IXON | IXOFF | ICRNL | INLCR | IGNCR);
    filtered.c_cc[VMIN] = 1;
    filtered.c_cc[VTIME] = 0;
    return tcsetattr(tty_fd, TCSAFLUSH, &filtered) == 0;
}

static void restore_terminal_input(int tty_fd, const struct termios *original,
                                   bool *filtered)
{
    if (!*filtered) return;
    (void)tcsetattr(tty_fd, TCSAFLUSH, original);
    *filtered = false;
}

static void wait_for_enter(int tty_fd)
{
    if (tty_fd < 0) return;
    for (;;) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(tty_fd, &read_set);
        int ready = select(tty_fd + 1, &read_set, NULL, NULL, NULL);
        if (ready < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (ready == 0 || !FD_ISSET(tty_fd, &read_set)) continue;
        unsigned char input[256];
        ssize_t count = read(tty_fd, input, sizeof(input));
        if (count <= 0) continue;
        for (ssize_t i = 0; i < count; i++)
            if (input[i] == '\r' || input[i] == '\n' || input[i] == 0x03) return;
    }
}

static void print_run_summary(const char *title, int status, long duration,
                              const char *failed_label, const char *events_path,
                              const char *log_path)
{
    (void)printf("%s: %s (%lds), exit %d\n", title,
        status == 0 ? "complete" : status == 130 ? "interrupted" : "failed", duration, status);
    if (status == 130) (void)printf("Interrupted during: %s\n",
        failed_label[0] != '\0' ? failed_label : "command");
    else if (status != 0) (void)printf("Failed step: %s (exit %d)\n",
        failed_label[0] != '\0' ? failed_label : "command", status);
    FILE *events = fopen(events_path, "r");
    if (events != NULL) {
        char line[EVENT_LINE], kind[64], artifact[FIELD];
        while (fgets(line, sizeof(line), events) != NULL) {
            tmos_cli_json_get_string(line, "kind", kind, sizeof(kind));
            if (strcmp(kind, "artifact") == 0) {
                tmos_cli_json_get_string(line, "path", artifact, sizeof(artifact));
                    size_t length = strlen(artifact);
                    if (length >= 4U && strcmp(artifact + length - 4U, ".img") == 0)
                        (void)printf("Image: %s\n", artifact);
            }
        }
        (void)fclose(events);
    }
    (void)printf("Full log: %s\n", log_path);
}

static bool plain_mode(int tty_fd)
{
    const char *mode = getenv("TMOS_CLI_MODE");
    if (mode != NULL && strcmp(mode, "plain") == 0) return true;
    if (tty_fd < 0 || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        (getenv("TERM") != NULL && strcmp(getenv("TERM"), "dumb") == 0)) return true;
    size_t rows, cols; term_size(&rows, &cols);
    return rows < 14U || cols < 64U;
}

static void plain_transitions(struct model *model, size_t *last_seen, const char *events_path)
{
    (void)last_seen;
    (void)events_path;
    static struct timespec last_progress_emit = {0};
    struct stage *roots[MAX_STAGES]; size_t count = 0U;
    stage_roots(model, roots, &count);
    struct timespec now;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    for (size_t i = 0U; i < count; i++) {
        struct stage *stage = roots[i];
        const char *marker = strcmp(stage->state, "DONE") == 0 ? "[+]" :
            strcmp(stage->state, "FAIL") == 0 ? "[x]" :
            strcmp(stage->state, "RUN") == 0 ? "[-]" :
            strcmp(stage->state, "SKIP") == 0 ? "[-]" : "[ ]";
        int pct = stage_progress(model, stage);
        bool state_changed = strcmp(stage->last_plain_state, stage->state) != 0;
        bool progress_changed = stage->last_plain_percent != pct;
        long elapsed_ns = (now.tv_sec - last_progress_emit.tv_sec) * 1000000000L +
            (now.tv_nsec - last_progress_emit.tv_nsec);
        if (state_changed || (progress_changed && elapsed_ns >= 1000000000L)) {
            if (pct < 0)
                (void)printf("%s %-40.40s --%% %s\n", marker, stage->label, stage->state);
            else
                (void)printf("%s %-40.40s %3d%% %s\n", marker, stage->label, pct, stage->state);
            (void)snprintf(stage->last_plain_state, sizeof(stage->last_plain_state), "%s", stage->state);
            stage->last_plain_percent = pct;
            if (progress_changed && !state_changed) last_progress_emit = now;
        }
    }
    (void)fflush(stdout);
}

static int make_dir(const char *path)
{
    if (mkdir(path, 0755) == 0 || errno == EEXIST) return 0;
    return -1;
}

static int path_join(char *target, size_t capacity, const char *base, const char *leaf)
{
    size_t base_len = strlen(base), leaf_len = strlen(leaf);
    if (base_len + leaf_len + 2U > capacity) { errno = ENAMETOOLONG; return -1; }
    (void)memcpy(target, base, base_len);
    target[base_len] = '/';
    (void)memcpy(target + base_len + 1U, leaf, leaf_len + 1U);
    return 0;
}

static void strip_controls(FILE *out, const unsigned char *bytes, size_t length,
                           int *escape_state, bool *pending_cr)
{
    for (size_t i = 0U; i < length; i++) {
        unsigned char c = bytes[i];
        if (*escape_state == 1) {
            if (c == '[') *escape_state = 2;
            else if (c == ']') *escape_state = 3;
            else *escape_state = 0;
            continue;
        }
        if (*escape_state == 2) {
            if (c >= '@' && c <= '~') *escape_state = 0;
            continue;
        }
        if (*escape_state == 3) {
            if (c == '\a') *escape_state = 0;
            else if (c == 0x1b) *escape_state = 4;
            continue;
        }
        if (*escape_state == 4) { *escape_state = c == '\\' ? 0 : 3; continue; }
        if (c == 0x1b) { *escape_state = 1; continue; }
        if (*pending_cr) {
            (void)fputc('\n', out); *pending_cr = false;
            if (c == '\n') continue;
        }
        if (c == '\r') *pending_cr = true;
        else if (c == '\n' || c == '\t' || c >= 0x20U) (void)fputc((int)c, out);
    }
}

static void write_metadata_lists(FILE *meta, const char *path)
{
    FILE *events = fopen(path, "r");
    char line[EVENT_LINE], kind[64], value[FIELD];
    bool comma = false;
    (void)fputs(",\"artifacts\":[", meta);
    if (events != NULL) {
        while (fgets(line, sizeof(line), events) != NULL) {
            tmos_cli_json_get_string(line, "kind", kind, sizeof(kind));
            if (strcmp(kind, "artifact") != 0) continue;
            tmos_cli_json_get_string(line, "path", value, sizeof(value));
            if (value[0] == '\0') continue;
            if (comma) (void)fputc(',', meta);
            (void)fputs("\"", meta); json_escape(meta, value); (void)fputc('"', meta);
            comma = true;
        }
        (void)fclose(events);
    }
    (void)fputs("],\"scopes\":[", meta);
    comma = false;
    events = fopen(path, "r");
    if (events != NULL) {
        while (fgets(line, sizeof(line), events) != NULL) {
            tmos_cli_json_get_string(line, "kind", kind, sizeof(kind));
            if (strcmp(kind, "scope_end") != 0) continue;
            char id[96], entry[FIELD];
            tmos_cli_json_get_string(line, "id", id, sizeof(id));
            tmos_cli_json_get_string(line, "entry", entry, sizeof(entry));
            unsigned long long code = tmos_cli_json_get_number(line, "exit_code");
            if (comma) (void)fputc(',', meta);
            (void)fputs("{\"id\":\"", meta); json_escape(meta, id);
            (void)fputs("\",\"entry\":\"", meta); json_escape(meta, entry);
            (void)fprintf(meta, "\",\"exit_code\":%llu}", code);
            comma = true;
        }
        (void)fclose(events);
    }
    (void)fputs("]", meta);
}

static void close_run_stages(struct model *model, const char *path, int status,
                             char failed_label[FIELD])
{
    struct stage *roots[MAX_STAGES]; size_t root_count = 0U;
    stage_roots(model, roots, &root_count);
    struct stage *cause = NULL;
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *stage = &model->stages[i];
        if (strcmp(stage->state, "FAIL") == 0 &&
            (cause == NULL || stage->serial >= cause->serial)) cause = stage;
        if (status != 0 && strcmp(stage->state, "RUN") == 0 && !stage->synthetic &&
            (cause == NULL || stage->serial >= cause->serial)) cause = stage;
    }
    if (cause != NULL && cause->label[0] != '\0')
        (void)snprintf(failed_label, FIELD, "%s", cause->label);
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *stage = &model->stages[i];
        if (strcmp(stage->state, "RUN") != 0 || strcmp(stage->id, "cli-job") == 0) continue;
        bool root = false;
        for (size_t r = 0U; r < root_count; r++) if (roots[r] == stage) root = true;
        const char *state = status == 0 ? "DONE" :
            (stage == cause || root || stage->synthetic) ? "FAIL" : "DONE";
        char reason[64] = "";
        if (strcmp(state, "FAIL") == 0) (void)snprintf(reason, sizeof(reason), "exit %d", status);
        event_v(path, "stage", "id", stage->id, "label", stage->label, "state", state,
                "parent", stage->parent, "synthetic", stage->synthetic ? "true" : "false",
                "reason", reason, NULL);
        (void)snprintf(stage->state, sizeof(stage->state), "%s", state);
    }
}

static void validate_locked_plan(struct model *model)
{
    if (!model->plan_locked) {
        record_plan_error(model, "workflow finished without locking its stage plan");
        return;
    }
    for (size_t i = 0U; i < model->count; i++) {
        struct stage *stage = &model->stages[i];
        if (!stage->planned) continue;
        if (strcmp(stage->state, "TODO") == 0 || strcmp(stage->state, "RUN") == 0) {
            char message[FIELD];
            (void)snprintf(message, sizeof(message), "planned stage '%s' ended in %s",
                           stage->id, stage->state);
            record_plan_error(model, message);
        }
    }
}

/* The runner becomes a background group while a nested sudo prompt owns
 * the terminal. Block SIGTTOU when taking it back, otherwise the runner stops. */
static int terminal_foreground(int fd, pid_t group)
{
    sigset_t mask, previous;
    (void)sigemptyset(&mask);
    (void)sigaddset(&mask, SIGTTOU);
    if (sigprocmask(SIG_BLOCK, &mask, &previous) != 0) return -1;
    int result = tcsetpgrp(fd, group);
    (void)sigprocmask(SIG_SETMASK, &previous, NULL);
    return result;
}

struct sudo_renewal {
    bool enabled;
    pid_t worker;
    time_t started;
    time_t next;
};

static void sudo_renewal_tick(struct sudo_renewal *renewal, time_t now)
{
    if (!renewal->enabled) return;
    if (renewal->worker > 0) {
        int status;
        pid_t result = waitpid(renewal->worker, &status, WNOHANG);
        if (result == renewal->worker || (result < 0 && errno == ECHILD)) {
            renewal->worker = 0;
        } else if (now - renewal->started >= 10) {
            (void)kill(renewal->worker, SIGKILL);
            while (waitpid(renewal->worker, &status, 0) < 0 && errno == EINTR) {}
            renewal->worker = 0;
        }
    }
    if (renewal->worker > 0 || now < renewal->next) return;
    renewal->next = now + 30;
    pid_t worker = fork();
    if (worker == 0) {
        (void)setpgid(0, 0);
        int null_fd = open("/dev/null", O_RDWR);
        if (null_fd < 0) _exit(126);
        (void)dup2(null_fd, STDIN_FILENO);
        (void)dup2(null_fd, STDOUT_FILENO);
        (void)dup2(null_fd, STDERR_FILENO);
        if (null_fd > STDERR_FILENO) (void)close(null_fd);
        execlp("sudo", "sudo", "-n", "-v", (char *)NULL);
        _exit(127);
    }
    if (worker > 0) {
        renewal->worker = worker;
        renewal->started = now;
    }
}

static void sudo_renewal_stop(struct sudo_renewal *renewal)
{
    if (renewal->worker > 0) {
        int status;
        (void)kill(renewal->worker, SIGKILL);
        while (waitpid(renewal->worker, &status, 0) < 0 && errno == EINTR) {}
        renewal->worker = 0;
    }
}

static int run_sudo_auth(const char *mode)
{
    bool prompt = strcmp(mode, "prompt") == 0;
    int tty_fd = prompt ? open("/dev/tty", O_RDWR | O_CLOEXEC) : open("/dev/null", O_RDWR | O_CLOEXEC);
    if (tty_fd < 0) {
        (void)fprintf(stderr, "tmos-cli: this workflow requires sudo, but no terminal is available\n");
        return 1;
    }
    pid_t child = fork();
    if (child < 0) { (void)close(tty_fd); return 1; }
    if (child == 0) {
        (void)dup2(tty_fd, STDIN_FILENO);
        (void)dup2(tty_fd, STDOUT_FILENO);
        (void)dup2(tty_fd, STDERR_FILENO);
        (void)close(tty_fd);
        if (!prompt)
            execlp("sudo", "sudo", "-n", "-v", (char *)NULL);
        else
            execlp("sudo", "sudo", "-v", (char *)NULL);
        _exit(127);
    }
    (void)close(tty_fd);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

static int command_run(int argc, char **argv)
{
    const char *title = "TMOS BUILD", *root = NULL, *legacy = NULL, *sudo_policy = "none";
    int at = 2;
    while (at < argc && strcmp(argv[at], "--") != 0) {
        if (strcmp(argv[at], "--title") == 0 && at + 1 < argc) { title = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--root") == 0 && at + 1 < argc) { root = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--legacy") == 0 && at + 1 < argc) { legacy = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--sudo") == 0 && at + 1 < argc) { sudo_policy = argv[at + 1]; at += 2; }
        else if (strncmp(argv[at], "--sudo=", 7U) == 0) { sudo_policy = argv[at] + 7U; at++; }
        else { usage(); return 2; }
    }
    if (at < argc && strcmp(argv[at], "--") == 0) at++;
    if (root == NULL || at >= argc ||
        (strcmp(sudo_policy, "none") != 0 && strcmp(sudo_policy, "required") != 0)) { usage(); return 2; }
    (void)legacy;
    if (strcmp(sudo_policy, "required") == 0 && geteuid() != 0) {
        if (run_sudo_auth("check") != 0) {
            (void)fputs("\nAdministrator authentication is required before this workflow starts.\n", stderr);
            if (run_sudo_auth("prompt") != 0) return 1;
        }
        (void)setenv("TMOS_CLI_KEEP_SUDO", "1", 1);
    } else {
        (void)unsetenv("TMOS_CLI_KEEP_SUDO");
    }
    char run_dir[PATH_MAX], log_path[PATH_MAX], meta_path[PATH_MAX], events_path[PATH_MAX];
    time_t now = time(NULL); struct tm local_time;
    (void)localtime_r(&now, &local_time);
    char stamp[64]; (void)strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local_time);
    char data_root_storage[PATH_MAX], logs_root[PATH_MAX], owner_dir[PATH_MAX];
    char logs_dir[PATH_MAX], run_leaf[128];
    const char *data_root = getenv("TMOS_DATA_ROOT");
    if (data_root == NULL || *data_root == '\0') {
        const char *slash = strrchr(root, '/');
        if (slash == NULL) (void)snprintf(data_root_storage, sizeof(data_root_storage), "%s-data", root);
        else (void)snprintf(data_root_storage, sizeof(data_root_storage), "%.*s/TMOS-data",
                            (int)(slash - root), root);
        data_root = data_root_storage;
    }
    const char *owner = getenv("TMOS_CLI_OWNER");
    if (owner == NULL || *owner == '\0') owner = "TMOS";
    const char *operation = getenv("TMOS_CLI_OPERATION");
    if (operation == NULL || *operation == '\0') operation = "build";
    if (path_join(logs_root, sizeof(logs_root), data_root, "log") != 0 ||
        path_join(owner_dir, sizeof(owner_dir), logs_root, owner) != 0 ||
        path_join(logs_dir, sizeof(logs_dir), owner_dir, operation) != 0) {
        perror("tmos-cli: build path"); return 1;
    }
    (void)snprintf(run_leaf, sizeof(run_leaf), "%s-%ld", stamp, (long)getpid());
    if (path_join(run_dir, sizeof(run_dir), logs_dir, run_leaf) != 0) {
        perror("tmos-cli: run path"); return 1;
    }
    if (make_dir(data_root) != 0 && errno != EEXIST) { perror("tmos-cli: create data root"); return 1; }
    if (make_dir(logs_root) != 0 && errno != EEXIST) { perror("tmos-cli: create logs root"); return 1; }
    if (make_dir(owner_dir) != 0 && errno != EEXIST) { perror("tmos-cli: create owner logs"); return 1; }
    if (make_dir(logs_dir) != 0 && errno != EEXIST) { perror("tmos-cli: create operation logs"); return 1; }
    if (make_dir(run_dir) != 0) { perror("tmos-cli: create run directory"); return 1; }
    if (path_join(log_path, sizeof(log_path), run_dir, "output.log") != 0 ||
        path_join(meta_path, sizeof(meta_path), run_dir, "metadata.json") != 0 ||
        path_join(events_path, sizeof(events_path), run_dir, "events.jsonl") != 0) {
        perror("tmos-cli: run files"); return 1;
    }
    FILE *meta = fopen(meta_path, "w");
    if (meta != NULL) {
        (void)fputs("{\"owner\":\"", meta); json_escape(meta, owner);
        (void)fputs("\",\"operation\":\"", meta); json_escape(meta, operation);
        (void)fputs("\",\"run_id\":\"", meta); json_escape(meta, run_leaf);
        (void)fputs("\",\"title\":\"", meta); json_escape(meta, title);
        (void)fputs("\",\"entrypoint\":\"", meta); json_escape(meta, argv[at]);
        (void)fprintf(meta, "\",\"started_at\":%lld,\"status\":\"running\",\"log\":\"", (long long)now);
        json_escape(meta, log_path); (void)fputs("\",\"artifacts\":[],\"stages\":[]}\n", meta);
        (void)fclose(meta);
    }
    struct model model = {0}; (void)snprintf(model.title, sizeof(model.title), "%s", title);
    events_file = events_path;
    mirror_events_file = getenv("TMOS_CLI_MIRROR_EVENT_FILE");
    plan_log_file = log_path;
    event_v(events_path, "job", "title", title, NULL);
    event_v(events_path, "stage", "id", "cli-job", "label", title, "state", "RUN",
            "parent", "", "synthetic", "true", NULL);

    char cwd[PATH_MAX]; (void)getcwd(cwd, sizeof(cwd));
    int tty_fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
    bool box = !plain_mode(tty_fd);
    struct timespec started; (void)clock_gettime(CLOCK_MONOTONIC, &started);
    char started_iso[64]; struct tm start_tm;
    (void)localtime_r(&now, &start_tm);
    (void)strftime(started_iso, sizeof(started_iso), "%Y-%m-%dT%H:%M:%S%z", &start_tm);
    (void)setenv("TMOS_CLI_SESSION", "1", 1);
    (void)setenv("TMOS_CLI_TITLE", title, 1);
    (void)setenv("TMOS_CLI_REPO_ROOT", root, 1);
    (void)setenv("TMOS_CLI_RUN_DIR", run_dir, 1);
    (void)setenv("TMOS_CLI_LOG_FILE", log_path, 1);
    (void)setenv("TMOS_CLI_EVENT_FILE", events_path, 1);
    (void)setenv("TMOS_CLI_SUDO_POLICY", sudo_policy, 1);
    char bin_path[PATH_MAX];
    if (argv[0][0] == '/') (void)snprintf(bin_path, sizeof(bin_path), "%s", argv[0]);
    else (void)snprintf(bin_path, sizeof(bin_path), "%s", "tmos-cli");
    (void)setenv("TMOS_CLI_BIN", bin_path, 1);
    (void)setenv("TMOS_CLI_PARENT_STAGE", "cli-job", 1);
    (void)setenv("TMOS_CLI_MODE_EFFECTIVE", box ? "box" : "plain", 1);

    int pipefd[2];
    if (pipe(pipefd) != 0) { perror("tmos-cli: pipe"); if (tty_fd >= 0) close(tty_fd); return 1; }
    struct signal_handlers handlers = {0};
    install_signal_handlers(&handlers, true);
    struct termios original_terminal;
    bool terminal_saved = tty_fd >= 0 && tcgetattr(tty_fd, &original_terminal) == 0;
    bool terminal_filtered = terminal_saved && filter_terminal_input(tty_fd, &original_terminal);
    pid_t child = fork();
    if (child < 0) {
        perror("tmos-cli: fork");
        restore_signal_handlers(&handlers);
        if (terminal_saved) restore_terminal_input(tty_fd, &original_terminal, &terminal_filtered);
        (void)close(pipefd[0]); (void)close(pipefd[1]);
        if (tty_fd >= 0) close(tty_fd);
        return 1;
    }
    if (child == 0) {
        restore_signal_handlers(&handlers);
        (void)setpgid(0, 0);
        if (chdir(root) != 0) {
            (void)dprintf(STDERR_FILENO, "Could not enter project root %s: %s\n", root, strerror(errno));
            _exit(126);
        }
        (void)close(pipefd[0]);
        (void)dup2(pipefd[1], STDOUT_FILENO);
        (void)dup2(pipefd[1], STDERR_FILENO);
        (void)close(pipefd[1]);
        execvp(argv[at], &argv[at]);
        (void)dprintf(STDERR_FILENO, "Could not start %s: %s\n", argv[at], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    (void)setpgid(child, child);
    assign_child_group(child);
    (void)close(pipefd[1]);
    (void)fcntl(pipefd[0], F_SETFL, fcntl(pipefd[0], F_GETFL) | O_NONBLOCK);
    int log_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    const char *mirror_path = getenv("TMOS_CLI_MIRROR_LOG_FILE");
    int mirror_fd = mirror_path != NULL && *mirror_path != '\0' && strcmp(mirror_path, log_path) != 0
        ? open(mirror_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644) : -1;
    bool box_screen_active = false;
    struct model view = {0}; (void)snprintf(view.title, sizeof(view.title), "%s", title);
    off_t event_offset = 0;
    off_t drawn_event_offset = -1;
    bool child_done = false, prompt_fg = false, pending_cr = false, mirror_pending_cr = false, screen_drawn = false;
    struct timespec last_draw = {0};
    size_t drawn_rows = 0U, drawn_cols = 0U;
    int wait_status = 0, escape_state = 0, mirror_escape_state = 0;
    unsigned char buffer[65536];
    int status = 1;
    bool output_open = true;
    const char *keep_sudo = getenv("TMOS_CLI_KEEP_SUDO");
    struct sudo_renewal renewal = {.enabled = keep_sudo != NULL && strcmp(keep_sudo, "1") == 0};
    while (!child_done || output_open) {
        struct timespec current; (void)clock_gettime(CLOCK_MONOTONIC, &current);
        sudo_renewal_tick(&renewal, current.tv_sec);
        /* A hung child (GUI QEMU, or a stuck ssh/dnf that catches or defers
         * SIGINT) can ignore a single SIGINT and leave this box frozen. If the
         * child tree is still alive a few seconds after the interrupt, advance
         * to SIGTERM and then SIGKILL (both reaching nested process groups) so
         * Ctrl+C always terminates the run; a second Ctrl+C immediately
         * force-quits. */
        if (!child_done && caught_signal == SIGINT && child_group > 0) {
            long since = (long)current.tv_sec - interrupt_at;
            if (interrupt_count >= 2 || since >= 8) signal_tree(child, SIGKILL);
            else if (since >= 3) signal_tree(child, SIGTERM);
        }
        model_refresh(&view, &event_offset);
        if (view.prompt && !prompt_fg && tty_fd >= 0) {
            if (terminal_saved) restore_terminal_input(tty_fd, &original_terminal, &terminal_filtered);
            if (box) {
                if (box_screen_active) leave_box_screen();
                box_screen_active = false;
            }
            (void)fflush(stdout);
            pid_t prompt_group = view.prompt_group > 0 ? view.prompt_group : child;
            if (getsid(prompt_group) != getsid(0)) prompt_group = child;
            if (terminal_foreground(tty_fd, prompt_group) == 0)
                (void)kill(-prompt_group, SIGCONT);
            prompt_fg = true;
            screen_drawn = false;
        } else if (!view.prompt && prompt_fg && tty_fd >= 0) {
            (void)terminal_foreground(tty_fd, getpgrp());
            prompt_fg = false;
            if (terminal_saved) terminal_filtered = filter_terminal_input(tty_fd, &original_terminal);
            if (box) {
                if (view.plan_locked) {
                    enter_box_screen();
                    box_screen_active = true;
                }
            }
            screen_drawn = false;
        }
        if (box && view.plan_locked && !view.prompt && !box_screen_active) {
            enter_box_screen();
            box_screen_active = true;
            screen_drawn = false;
        }
        long draw_elapsed_ns = (current.tv_sec - last_draw.tv_sec) * 1000000000L +
            (current.tv_nsec - last_draw.tv_nsec);
        size_t current_rows, current_cols;
        term_size(&current_rows, &current_cols);
        bool resized = screen_drawn && (current_rows != drawn_rows || current_cols != drawn_cols);
        bool changed = !screen_drawn || event_offset != drawn_event_offset || box_anim_pending ||
            current.tv_sec != last_draw.tv_sec || current_rows != drawn_rows || current_cols != drawn_cols;
        if (box && box_screen_active && !view.prompt && changed &&
            (!screen_drawn || draw_elapsed_ns >= 250000000L)) {
            if (resized) clear_box_screen();
            char interrupt_notice[64] = "";
            const char *notice = NULL;
            if (!child_done && caught_signal == SIGINT) {
                (void)snprintf(interrupt_notice, sizeof(interrupt_notice), "%s",
                    interrupt_count >= 2 ? "Force quitting…" :
                    "Interrupting… second press force-quits");
                notice = interrupt_notice;
            }
            draw_box(&view, started, getenv("NO_ATTR") != NULL && strcmp(getenv("NO_ATTR"), "1") == 0, notice);
            last_draw = current;
            screen_drawn = true;
            drawn_event_offset = event_offset;
            drawn_rows = current_rows;
            drawn_cols = current_cols;
        }
        else if (!box) { static size_t last_seen; plain_transitions(&view, &last_seen, events_path); }
        fd_set read_set; FD_ZERO(&read_set); FD_SET(pipefd[0], &read_set);
        bool watch_input = tty_fd >= 0 && terminal_filtered && !prompt_fg;
        int max_fd = pipefd[0];
        if (watch_input) {
            FD_SET(tty_fd, &read_set);
            if (tty_fd > max_fd) max_fd = tty_fd;
        }
        struct timeval timeout = {.tv_sec = 0, .tv_usec = 100000};
        int ready = select(max_fd + 1, &read_set, NULL, NULL, &timeout);
        if (watch_input && ready > 0 && FD_ISSET(tty_fd, &read_set)) {
            unsigned char input[4096];
            ssize_t input_size = read(tty_fd, input, sizeof(input));
            for (ssize_t i = 0; i < input_size; i++) {
                if (input[i] == 0x03U) on_signal(SIGINT);
            }
        }
        if (output_open && ready > 0 && FD_ISSET(pipefd[0], &read_set)) {
            ssize_t n = read(pipefd[0], buffer, sizeof(buffer));
            if (n > 0 && log_fd >= 0) {
                FILE *out = fdopen(dup(log_fd), "a");
                if (out != NULL) {
                    strip_controls(out, buffer, (size_t)n, &escape_state, &pending_cr);
                    (void)fclose(out);
                }
                if (mirror_fd >= 0) {
                    FILE *mirror = fdopen(dup(mirror_fd), "a");
                    if (mirror != NULL) {
                        strip_controls(mirror, buffer, (size_t)n, &mirror_escape_state, &mirror_pending_cr);
                        (void)fclose(mirror);
                    }
                }
            } else if (n == 0) output_open = false;
        }
        if (!child_done) {
            pid_t w = waitpid(child, &wait_status, WNOHANG);
            if (w == child) child_done = true;
            else if (w < 0 && errno != EINTR) { child_done = true; wait_status = 1 << 8; }
        }
    }
    sudo_renewal_stop(&renewal);
    if (pending_cr && log_fd >= 0) (void)write(log_fd, "\n", 1U);
    if (mirror_pending_cr && mirror_fd >= 0) (void)write(mirror_fd, "\n", 1U);
    if (log_fd >= 0) close(log_fd);
    if (mirror_fd >= 0) close(mirror_fd);
    (void)close(pipefd[0]);
    child_group = -1;
    if (tty_fd >= 0 && prompt_fg) (void)terminal_foreground(tty_fd, getpgrp());
    prompt_fg = false;
    status = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) :
        128 + (WIFSIGNALED(wait_status) ? WTERMSIG(wait_status) : 0);
    if (caught_signal == SIGINT) status = 130;
    model_refresh(&view, &event_offset);
    char failed_label[FIELD] = "";
    close_run_stages(&view, events_path, status, failed_label);
    if (status == 0) {
        validate_locked_plan(&view);
        if (view.plan_errors > 0U) {
            status = 2;
            (void)snprintf(failed_label, sizeof(failed_label), "%s",
                view.last_plan_error[0] == '\0' ? "locked stage plan" : view.last_plan_error);
        }
    }
    event_v(events_path, "stage", "id", "cli-job", "label", title,
            "state", status == 0 ? "DONE" : "FAIL", "parent", "",
            "synthetic", "true", "reason", status == 0 ? "" : "command failed", NULL);
    model_refresh(&view, &event_offset);
    struct timespec finished; (void)clock_gettime(CLOCK_MONOTONIC, &finished);
    long duration = finished.tv_sec - started.tv_sec;
    char finished_iso[64]; time_t finish_epoch = time(NULL);
    struct tm finish_tm; (void)localtime_r(&finish_epoch, &finish_tm);
    (void)strftime(finished_iso, sizeof(finished_iso), "%Y-%m-%dT%H:%M:%S%z", &finish_tm);
    meta = fopen(meta_path, "w");
    if (meta != NULL) {
        (void)fputs("{\"owner\":\"", meta); json_escape(meta, owner);
        (void)fputs("\",\"operation\":\"", meta); json_escape(meta, operation);
        (void)fputs("\",\"run_id\":\"", meta); json_escape(meta, run_leaf);
        (void)fputs("\",\"title\":\"", meta); json_escape(meta, title);
        (void)fputs("\",\"entrypoint\":\"", meta); json_escape(meta, argv[at]);
        (void)fprintf(meta, "\",\"started_at\":\"%s\",\"finished_at\":\"%s\",\"duration_seconds\":%ld,\"status\":\"%s\",\"exit_code\":%d,\"log\":\"",
                      started_iso, finished_iso, duration, status == 0 ? "complete" : status == 130 ? "interrupted" : "failed", status);
        json_escape(meta, log_path);
        (void)fprintf(meta, "\",\"plan_locked\":%s,\"plan_error_count\":%zu,\"plan_error\":\"",
                      view.plan_locked ? "true" : "false", view.plan_errors);
        json_escape(meta, view.last_plan_error);
        (void)fputs("\",\"stages\":[", meta);
        bool stage_comma = false;
        for (size_t i = 0U; i < view.count; i++) {
            struct stage *stage = &view.stages[i];
            if (stage->synthetic || stage->label[0] == '\0') continue;
            if (stage_comma) (void)fputc(',', meta);
            (void)fputs("{\"id\":\"", meta); json_escape(meta, stage->id);
            (void)fputs("\",\"label\":\"", meta); json_escape(meta, stage->label);
            (void)fputs("\",\"parent\":\"", meta); json_escape(meta, stage->parent);
            (void)fputs("\",\"state\":\"", meta); json_escape(meta, stage->state);
            (void)fprintf(meta, "\",\"planned\":%s,\"percent\":%d,\"phases\":[",
                          stage->planned ? "true" : "false", stage_progress(&view, stage));
            for (size_t p = 0U; p < stage->phase_count; p++) {
                const struct phase *phase = &stage->phases[p];
                if (p > 0U) (void)fputc(',', meta);
                (void)fputs("{\"id\":\"", meta); json_escape(meta, phase->id);
                (void)fputs("\",\"label\":\"", meta); json_escape(meta, phase->label);
                (void)fprintf(meta, "\",\"completed\":%llu,\"total\":%llu,\"percent\":%u,\"unit\":\"",
                              phase->completed, phase->total,
                              phase->total == 0ULL ? 0U : tmos_cli_percent(phase->completed, phase->total));
                json_escape(meta, phase->unit);
                (void)fputs("\",\"source\":\"", meta); json_escape(meta, phase->source);
                (void)fputs("\"}", meta);
            }
            (void)fputs("]}", meta);
            stage_comma = true;
        }
        (void)fputc(']', meta);
        write_metadata_lists(meta, events_path);
        (void)fputs("}\n", meta); (void)fclose(meta);
    }
    bool summary_printed = false;
    // A controlling terminal may exist even when a batch driver pipes output
    // and redirects stdin. Only an interactive invocation waits for Enter.
    if (tty_fd >= 0 && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
        if (terminal_saved && !terminal_filtered)
            terminal_filtered = filter_terminal_input(tty_fd, &original_terminal);
        (void)tcflush(tty_fd, TCIFLUSH);
        if (box) {
            if (!box_screen_active) {
                enter_box_screen();
                box_screen_active = true;
            }
            size_t final_rows, final_cols;
            term_size(&final_rows, &final_cols);
            if (screen_drawn && (final_rows != drawn_rows || final_cols != drawn_cols))
                clear_box_screen();
            draw_box(&view, started,
                getenv("NO_ATTR") != NULL && strcmp(getenv("NO_ATTR"), "1") == 0,
                "Press Enter to close this screen");
        } else {
            print_run_summary(title, status, duration, failed_label,
                              events_path, log_path);
            summary_printed = true;
            (void)fputs("\nPress Enter to close this screen.\n", stdout);
            (void)fflush(stdout);
        }
        /* termios still discards text until the Enter read below. */
        wait_for_enter(tty_fd);
    }
    if (terminal_saved) restore_terminal_input(tty_fd, &original_terminal, &terminal_filtered);
    if (box && box_screen_active) {
        leave_box_screen();
        box_screen_active = false;
    }
    restore_signal_handlers(&handlers);
    if (tty_fd >= 0) close(tty_fd);
    if (!summary_printed)
        print_run_summary(title, status, duration, failed_label,
                          events_path, log_path);
    return status;
}

static int command_scope(int argc, char **argv)
{
    const char *file = NULL, *parent = "", *entry = NULL;
    int at = 2;
    while (at < argc && strcmp(argv[at], "--") != 0) {
        if (strcmp(argv[at], "--events") == 0 && at + 1 < argc) { file = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--parent") == 0 && at + 1 < argc) { parent = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--entry") == 0 && at + 1 < argc) { entry = argv[at + 1]; at += 2; }
        else { usage(); return 2; }
    }
    if (at < argc && strcmp(argv[at], "--") == 0) at++;
    if (file == NULL || entry == NULL || at >= argc) { usage(); return 2; }
    events_file = file;
    plan_log_file = getenv("TMOS_CLI_LOG_FILE");
    char scope[128]; (void)snprintf(scope, sizeof(scope), "scope-%ld-%ld", (long)getpid(), (long)time(NULL));
    const char *base = strrchr(entry, '/'); base = base == NULL ? entry : base + 1;
    char label[FIELD]; (void)snprintf(label, sizeof(label), "%s", base);
    for (char *p = label; *p != '\0'; p++) if (*p == '_' || *p == '-') *p = ' ';
    event_v(file, "stage", "id", scope, "label", label, "state", "RUN", "parent", parent,
            "synthetic", "true", NULL);
    struct signal_handlers handlers = {0};
    install_signal_handlers(&handlers, false);
    pid_t child = fork();
    if (child < 0) { restore_signal_handlers(&handlers); return 1; }
    if (child == 0) {
        restore_signal_handlers(&handlers);
        (void)setpgid(0, 0);
        (void)setenv("TMOS_CLI_SCOPE_ENTRY", entry, 1);
        (void)setenv("TMOS_CLI_CURRENT_STAGE", scope, 1);
        (void)setenv("TMOS_CLI_PARENT_STAGE", scope, 1);
        (void)setenv("TMOS_CLI_LAST_STAGE", "", 1);
        (void)setenv("TMOS_CLI_LAST_STAGE_PARENT", "", 1);
        (void)setenv("TMOS_CLI_ACTION_STAGE", "", 1);
        (void)setenv("TMOS_CLI_STAGE_SEQ", "0", 1);
        execvp(argv[at], &argv[at]);
        _exit(errno == ENOENT ? 127 : 126);
    }
    (void)setpgid(child, child); assign_child_group(child);
    int wait_status = 0;
    while (waitpid(child, &wait_status, 0) < 0 && errno == EINTR) {}
    child_group = -1;
    restore_signal_handlers(&handlers);
    int rc = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) :
        128 + (WIFSIGNALED(wait_status) ? WTERMSIG(wait_status) : 0);
    if (caught_signal == SIGINT) rc = 130;
    close_scope_events(file, scope, entry, rc);
    if (rc == 0) {
        struct model check = {0};
        model_read_all(&check, file);
        if (check.plan_errors > 0U) rc = 2;
    }
    return rc;
}

static bool parse_progress_line(const char *input, const char *parser,
                                char source[24], unsigned long long *completed,
                                unsigned long long *total)
{
    char line[EVENT_LINE];
    size_t used = 0U;
    int escape = 0;
    for (const unsigned char *p = (const unsigned char *)input; *p != 0U && used + 1U < sizeof(line); p++) {
        if (escape == 1) { escape = *p == '[' ? 2 : 0; continue; }
        if (escape == 2) { if (*p >= '@' && *p <= '~') escape = 0; continue; }
        if (*p == 0x1bU) { escape = 1; continue; }
        if (*p >= 0x20U || *p == '\t') line[used++] = (char)*p;
    }
    line[used] = '\0';
    const char *selected = parser;
    if (strcmp(parser, "auto") == 0) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[' && p[1] >= '0' && p[1] <= '9') {
            const char *close = strchr(p, ']');
            if (close != NULL) {
                const char *action = close + 1;
                while (*action == ' ' || *action == '\t') action++;
                static const char *const ninja_actions[] = {
                    "ACTION ", "CXX ", "LINK ", "CC ", "AR ", "ASM ",
                    "SOLINK ", "SOLINK_MODULE ", "PROTOC ", "STAMP ",
                    "COPY ", "OBJCOPY ", "Compiling ", "Generating ",
                    "Linking ", "Building ", "Running custom command"
                };
                for (size_t i = 0U; i < sizeof(ninja_actions) / sizeof(ninja_actions[0]); i++) {
                    if (strncmp(action, ninja_actions[i], strlen(ninja_actions[i])) == 0) {
                        selected = "ninja";
                        break;
                    }
                }
            }
        }
        if (strcmp(selected, "auto") == 0) {
            if (strstr(line, "Receiving objects:") != NULL ||
                strstr(line, "Resolving deltas:") != NULL ||
                strstr(line, "Updating files:") != NULL ||
                strstr(line, "Writing objects:") != NULL) {
                selected = "git";
            } else if (strchr(line, '%') != NULL &&
                       (strstr(line, "Fedora") != NULL || strstr(line, "DNF") != NULL ||
                        strstr(line, "dnf") != NULL || strstr(line, "Direct") != NULL ||
                        strstr(line, "KiB/s") != NULL || strstr(line, "MiB/s") != NULL ||
                        strstr(line, "B/s") != NULL)) {
                selected = "dnf5";
            } else return false;
        }
    }
    (void)snprintf(source, 24U, "%s", selected);
    if (strcmp(selected, "ninja") == 0 || strcmp(selected, "ninja-json") == 0) {
        const char *p = line;
        while (*p != '\0') {
            if (*p == '[' && p[1] >= '0' && p[1] <= '9') {
                char *end = NULL;
                unsigned long long done = strtoull(p + 1, &end, 10);
                if (end != p + 1 && *end++ == '/') {
                    unsigned long long all = strtoull(end, &end, 10);
                    if (*end == ']' && all > 0ULL && done <= all) {
                        *completed = done; *total = all; return true;
                    }
                }
            }
            p++;
        }
        return false;
    }
    if (strcmp(selected, "dnf5") == 0 || strcmp(selected, "dnf") == 0) {
        const char *p = line;
        while (*p != '\0') {
            if (*p >= '0' && *p <= '9') {
                char *end = NULL;
                unsigned long long value = strtoull(p, &end, 10);
                if (end != p && *end == '%' && value <= 100ULL) {
                    *completed = value; *total = 100ULL; return true;
                }
                if (end != p) p = end;
            } else p++;
        }
    }
    if (strcmp(selected, "percent") == 0) {
        const char *p = line;
        while (*p != '\0') {
            if (*p >= '0' && *p <= '9') {
                char *end = NULL;
                unsigned long long value = strtoull(p, &end, 10);
                if (end != p && *end == '%' && value <= 100ULL) {
                    *completed = value;
                    *total = 100ULL;
                    return true;
                }
                if (end != p) p = end;
            } else p++;
        }
    }
    if (strcmp(selected, "squashfs") == 0) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '[') return false;
        const char *bar_end = strchr(p + 1, ']');
        if (bar_end == NULL) return false;
        for (const char *bar = p + 1; bar < bar_end; bar++) {
            if (*bar != '=' && *bar != '#' && *bar != '-' && *bar != '|' &&
                *bar != '.' && *bar != ' ' && *bar != '\t') return false;
        }
        p = bar_end + 1;
        while (*p == ' ' || *p == '\t') p++;
        char *end = NULL;
        unsigned long long done = strtoull(p, &end, 10);
        if (end == p || *end != '/') return false;
        p = end + 1;
        unsigned long long all = strtoull(p, &end, 10);
        if (end == p || all == 0ULL || done > all) return false;
        p = end;
        while (*p == ' ' || *p == '\t') p++;
        unsigned long long reported = strtoull(p, &end, 10);
        if (end == p || *end != '%' || reported > 100ULL) return false;
        p = end + 1;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '\0') return false;
        /* mksquashfs prints summary ratios such as "62.76%" after this
         * progress row. Use its stable file counter, never those ratios. */
        *completed = done;
        *total = all;
        return true;
    }
    if (strcmp(selected, "items") == 0) {
        const char *p = strstr(line, "TMOS_CLI_PROGRESS ");
        if (p != NULL) {
            p += strlen("TMOS_CLI_PROGRESS ");
            char *end = NULL;
            unsigned long long done = strtoull(p, &end, 10);
            if (end != p && *end++ == '/') {
                unsigned long long all = strtoull(end, &end, 10);
                if (*end == '\0' && all > 0ULL && done <= all) {
                    *completed = done;
                    *total = all;
                    return true;
                }
            }
        }
    }
    if (strcmp(selected, "git") == 0) {
        const char *p = NULL;
        unsigned long long value = 0ULL;
        unsigned long long low = 0ULL, span = 0ULL;
        if ((p = strstr(line, "Receiving objects:")) != NULL) {
            low = 0ULL; span = 80ULL;
        } else if ((p = strstr(line, "Resolving deltas:")) != NULL) {
            low = 80ULL; span = 15ULL;
        } else if ((p = strstr(line, "Updating files:")) != NULL) {
            low = 95ULL; span = 5ULL;
        } else if ((p = strstr(line, "Writing objects:")) != NULL) {
            low = 0ULL; span = 95ULL;
        }
        if (p != NULL) {
            const char *percent = strchr(p, '%');
            if (percent != NULL) {
                const char *start = percent;
                while (start > p && start[-1] >= '0' && start[-1] <= '9') start--;
                if (start < percent) {
                    char number[8];
                    size_t digits = (size_t)(percent - start);
                    if (digits < sizeof(number)) {
                        (void)memcpy(number, start, digits);
                        number[digits] = '\0';
                        value = strtoull(number, NULL, 10);
                        if (value <= 100ULL) {
                            *completed = low + value * span / 100ULL;
                            *total = 100ULL;
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

static void parse_progress_buffer(const char *file, const char *stage_id,
                                  const char *phase_id, const char *unit,
                                  const char *parser, char line[EVENT_LINE],
                                  size_t *line_length,
                                  unsigned long long *last_total,
                                  unsigned long long *progress_count,
                                  bool *dnf_package_section,
                                  char dnf_last_package[256])
{
    if (*line_length == 0U) return;
    line[*line_length] = '\0';
    unsigned long long completed = 0ULL, total = 0ULL;
    char source[24] = "";
    if (strcmp(parser, "dnf5-packages") == 0) {
        if (strstr(line, "Downloading Packages:") != NULL) {
            *dnf_package_section = true;
            *line_length = 0U;
            return;
        }
        const char *percent = strstr(line, "100%");
        if (*dnf_package_section && percent != NULL && strchr(percent, '|') != NULL &&
            *last_total > 0ULL) {
            const char *begin = line;
            while (*begin == ' ' || *begin == '\t') begin++;
            const char *end = begin;
            while (*end != '\0' && *end != ' ' && *end != '\t') end++;
            size_t package_length = (size_t)(end - begin);
            if (package_length > 0U && package_length < 256U &&
                memchr(begin, '-', package_length) != NULL) {
                char package[256];
                (void)memcpy(package, begin, package_length);
                package[package_length] = '\0';
                if (strcmp(package, dnf_last_package) != 0) {
                    (void)snprintf(dnf_last_package, 256U, "%s", package);
                    if (*progress_count < *last_total) (*progress_count)++;
                    char c[32], t[32];
                    (void)snprintf(c, sizeof(c), "%llu", *progress_count);
                    (void)snprintf(t, sizeof(t), "%llu", *last_total);
                    event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                            "completed", c, "total", t, "unit", unit,
                            "source", "dnf5-packages", NULL);
                }
            }
        }
        *line_length = 0U;
        return;
    }
    if (strcmp(parser, "squashfs-info") == 0) {
        static const char *const entry_prefixes[] = {            "file ", "directory ", "symbolic link ", "hard link ",
            "block device ", "character device ", "fifo ", "socket "
        };
        bool entry = false;
        for (size_t i = 0U; i < sizeof(entry_prefixes) / sizeof(entry_prefixes[0]); i++) {
            if (strncmp(line, entry_prefixes[i], strlen(entry_prefixes[i])) == 0) {
                entry = true;
                break;
            }
        }
        if (entry && *last_total > 0ULL) {
            if (*progress_count < *last_total) (*progress_count)++;
            (void)snprintf(source, sizeof(source), "squashfs-info");
            char c[32], t[32];
            (void)snprintf(c, sizeof(c), "%llu", *progress_count);
            (void)snprintf(t, sizeof(t), "%llu", *last_total);
            event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                    "completed", c, "total", t, "unit", unit, "source", source, NULL);
        } else if (parse_progress_line(line, "squashfs", source, &completed, &total) &&
                   total > 0ULL && *last_total > 0ULL) {
            *progress_count = *last_total * completed / total;
            char c[32], t[32];
            (void)snprintf(c, sizeof(c), "%llu", *progress_count);
            (void)snprintf(t, sizeof(t), "%llu", *last_total);
            event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                    "completed", c, "total", t, "unit", unit, "source", "squashfs", NULL);
        }
        *line_length = 0U;
        return;
    }
    if (strcmp(parser, "dracut") == 0) {
        /* dracut prints one "*** Including module: <name>" line per module it
         * stages; count them against the pre-counted module total so initramfs
         * generation advances instead of sitting at 0% until it exits. */
        if (strstr(line, "*** Including module:") != NULL && *last_total > 0ULL) {
            if (*progress_count < *last_total) (*progress_count)++;
            char c[32], t[32];
            (void)snprintf(c, sizeof(c), "%llu", *progress_count);
            (void)snprintf(t, sizeof(t), "%llu", *last_total);
            event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                    "completed", c, "total", t, "unit", unit, "source", "dracut", NULL);
        }
        *line_length = 0U;
        return;
    }
    if (parse_progress_line(line, parser, source, &completed, &total)) {
        *last_total = total;
        char c[32], t[32];
        (void)snprintf(c, sizeof(c), "%llu", completed);
        (void)snprintf(t, sizeof(t), "%llu", total);
        event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                "completed", c, "total", t, "unit", unit, "source", source, NULL);
    }
    *line_length = 0U;
}

static int command_progress(int argc, char **argv)
{
    const char *file = NULL, *stage_id = NULL, *phase_id = NULL,
        *phase_label = "Command", *parser = "auto", *unit = "items";
    bool reuse_phase = false;
    int at = 2;
    while (at < argc && strcmp(argv[at], "--") != 0) {
        if (strcmp(argv[at], "--events") == 0 && at + 1 < argc) { file = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--stage-id") == 0 && at + 1 < argc) { stage_id = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--phase-id") == 0 && at + 1 < argc) { phase_id = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--label") == 0 && at + 1 < argc) { phase_label = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--parser") == 0 && at + 1 < argc) { parser = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--unit") == 0 && at + 1 < argc) { unit = argv[at + 1]; at += 2; }
        else if (strcmp(argv[at], "--reuse-phase") == 0) { reuse_phase = true; at++; }
        else { usage(); return 2; }
    }
    if (at < argc && strcmp(argv[at], "--") == 0) at++;
    if (file == NULL || stage_id == NULL || phase_id == NULL || at >= argc) { usage(); return 2; }
    if (strcmp(parser, "auto") == 0) {
        for (int i = at; i < argc; i++) {
            const char *base = strrchr(argv[i], '/');
            base = base == NULL ? argv[i] : base + 1;
            if (strcmp(base, "dnf5") == 0 || strcmp(base, "dnf") == 0) {
                parser = "dnf5";
                break;
            }
            if (strcmp(base, "ninja") == 0 || strcmp(base, "ninja-build") == 0) {
                parser = "ninja";
                break;
            }
            if (strcmp(base, "git") == 0) {
                parser = "git";
                break;
            }
        }
    }
    if (!reuse_phase)
        event_v(file, "phase", "stage_id", stage_id, "phase_id", phase_id,
                "label", phase_label, "weight", "1", "automatic", "true", NULL);
    unsigned long long last_total = reuse_phase ? 100ULL : 1ULL;
    unsigned long long progress_count = 0ULL;
    bool dnf_package_section = false;
    char dnf_last_package[256] = "";
    if (strcmp(parser, "dnf5-packages") == 0) {
        const char *configured_total = getenv("TMOS_CLI_PROGRESS_TOTAL");
        char *end = NULL;
        unsigned long long value = configured_total == NULL ? 0ULL :
            strtoull(configured_total, &end, 10);
        if (configured_total == NULL || end == configured_total || *end != '\0' || value == 0ULL) {
            (void)fprintf(stderr, "tmos-cli: dnf5-packages parser requires TMOS_CLI_PROGRESS_TOTAL\n");
            return 2;
        }
        last_total = value;
    }
    if (strcmp(parser, "squashfs-info") == 0 || strcmp(parser, "dracut") == 0) {
        const char *configured_total = getenv("TMOS_CLI_PROGRESS_TOTAL");
        char *end = NULL;
        unsigned long long value = configured_total == NULL ? 0ULL :
            strtoull(configured_total, &end, 10);
        if (configured_total == NULL || end == configured_total || *end != '\0' || value == 0ULL) {
            (void)fprintf(stderr, "tmos-cli: %s parser requires TMOS_CLI_PROGRESS_TOTAL\n", parser);
            return 2;
        }
        last_total = value;
    }
    char initial_total[32];
    (void)snprintf(initial_total, sizeof(initial_total), "%llu", last_total);
    event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
            "completed", "0", "total", initial_total, "unit", unit,
            "source", reuse_phase ? "counter" : "subtask", NULL);

    int stdout_pipe[2], stderr_pipe[2];
    if (pipe(stdout_pipe) != 0) return 1;
    if (pipe(stderr_pipe) != 0) {
        (void)close(stdout_pipe[0]); (void)close(stdout_pipe[1]);
        return 1;
    }
    struct signal_handlers handlers = {0};
    install_signal_handlers(&handlers, false);
    pid_t child = fork();
    if (child < 0) {
        (void)close(stdout_pipe[0]); (void)close(stdout_pipe[1]);
        (void)close(stderr_pipe[0]); (void)close(stderr_pipe[1]);
        restore_signal_handlers(&handlers);
        return 1;
    }
    if (child == 0) {
        restore_signal_handlers(&handlers);
        (void)setpgid(0, 0);
        (void)close(stdout_pipe[0]); (void)close(stderr_pipe[0]);
        (void)dup2(stdout_pipe[1], STDOUT_FILENO);
        (void)dup2(stderr_pipe[1], STDERR_FILENO);
        (void)close(stdout_pipe[1]); (void)close(stderr_pipe[1]);
        execvp(argv[at], &argv[at]);
        int exec_error = errno;
        (void)dprintf(STDERR_FILENO, "tmos-cli: cannot execute '%s': %s\n",
                      argv[at], strerror(exec_error));
        _exit(exec_error == ENOENT ? 127 : 126);
    }
    (void)setpgid(child, child);
    assign_child_group(child);
    (void)close(stdout_pipe[1]); (void)close(stderr_pipe[1]);
    (void)fcntl(stdout_pipe[0], F_SETFL, fcntl(stdout_pipe[0], F_GETFL) | O_NONBLOCK);
    (void)fcntl(stderr_pipe[0], F_SETFL, fcntl(stderr_pipe[0], F_GETFL) | O_NONBLOCK);
    char stdout_line[EVENT_LINE], stderr_line[EVENT_LINE];
    size_t stdout_length = 0U, stderr_length = 0U;
    int wait_status = 0;
    bool stdout_open = true, stderr_open = true, done_child = false;
    unsigned char block[8192];
    while (stdout_open || stderr_open || !done_child) {
        fd_set read_set; FD_ZERO(&read_set);
        int maximum_fd = -1;
        if (stdout_open) { FD_SET(stdout_pipe[0], &read_set); maximum_fd = stdout_pipe[0]; }
        if (stderr_open) { FD_SET(stderr_pipe[0], &read_set); if (stderr_pipe[0] > maximum_fd) maximum_fd = stderr_pipe[0]; }
        struct timeval timeout = {.tv_sec = 0, .tv_usec = 100000};
        int ready = select(maximum_fd + 1, &read_set, NULL, NULL, &timeout);
        if (ready > 0) {
            for (int stream_index = 0; stream_index < 2; stream_index++) {
                bool *open_stream = stream_index == 0 ? &stdout_open : &stderr_open;
                int fd = stream_index == 0 ? stdout_pipe[0] : stderr_pipe[0];
                if (!*open_stream || !FD_ISSET(fd, &read_set)) continue;
                ssize_t got = read(fd, block, sizeof(block));
                if (got == 0) {
                    *open_stream = false;
                    (void)close(fd);
                    continue;
                }
                if (got < 0) continue;
                FILE *target = stream_index == 0 ? stdout : stderr;
                (void)fwrite(block, 1U, (size_t)got, target);
                (void)fflush(target);
                char *line = stream_index == 0 ? stdout_line : stderr_line;
                size_t *line_length = stream_index == 0 ? &stdout_length : &stderr_length;
                for (ssize_t i = 0; i < got; i++) {
                    unsigned char ch = block[i];
                    if (ch == '\n' || ch == '\r')
                        parse_progress_buffer(file, stage_id, phase_id, unit, parser,
                                              line, line_length, &last_total,
                                              &progress_count, &dnf_package_section,
                                              dnf_last_package);
                    else if (*line_length + 1U < EVENT_LINE) line[(*line_length)++] = (char)ch;
                }
            }
        }
        if (!done_child) {
            pid_t waited = waitpid(child, &wait_status, WNOHANG);
            if (waited == child || (waited < 0 && errno != EINTR)) done_child = true;
        }
    }
    parse_progress_buffer(file, stage_id, phase_id, unit, parser,
                          stdout_line, &stdout_length, &last_total, &progress_count,
                          &dnf_package_section, dnf_last_package);
    parse_progress_buffer(file, stage_id, phase_id, unit, parser,
                          stderr_line, &stderr_length, &last_total, &progress_count,
                          &dnf_package_section, dnf_last_package);
    child_group = -1;
    restore_signal_handlers(&handlers);
    int rc = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) :
        128 + (WIFSIGNALED(wait_status) ? WTERMSIG(wait_status) : 0);
    if (caught_signal == SIGINT) rc = 130;
    if (rc == 0) {
        char c[32], t[32];
        (void)snprintf(c, sizeof(c), "%llu", last_total);
        (void)snprintf(t, sizeof(t), "%llu", last_total);
        event_v(file, "progress", "stage_id", stage_id, "phase_id", phase_id,
                "completed", c, "total", t, "unit", unit, "source", "completed", NULL);
    }
    return rc;
}

static const char *option_value(int argc, char **argv, int *at, const char *name)
{
    if (*at + 1 < argc && strcmp(argv[*at], name) == 0) { (*at)++; return argv[(*at)++]; }
    return NULL;
}

static int command_event(int argc, char **argv)
{
    mirror_events_file = getenv("TMOS_CLI_MIRROR_EVENT_FILE");
    const char *file = NULL, *kind = NULL, *id = "", *label = "", *state = "RUN",
        *parent = "", *reason = "", *path = "", *title = "", *phase_id = "",
        *unit = "", *source = "";
    bool synthetic = false;
    unsigned long long completed = 0ULL, total = 0ULL, weight = 1ULL;
    for (int i = 2; i < argc;) {
        const char *value = NULL;
        if ((value = option_value(argc, argv, &i, "--events")) != NULL) file = value;
        else if ((value = option_value(argc, argv, &i, "--kind")) != NULL) kind = value;
        else if ((value = option_value(argc, argv, &i, "--id")) != NULL) id = value;
        else if ((value = option_value(argc, argv, &i, "--label")) != NULL) label = value;
        else if ((value = option_value(argc, argv, &i, "--state")) != NULL) state = value;
        else if ((value = option_value(argc, argv, &i, "--parent")) != NULL) parent = value;
        else if ((value = option_value(argc, argv, &i, "--reason")) != NULL) reason = value;
        else if ((value = option_value(argc, argv, &i, "--path")) != NULL) path = value;
        else if ((value = option_value(argc, argv, &i, "--title")) != NULL) title = value;
        else if ((value = option_value(argc, argv, &i, "--stage-id")) != NULL) id = value;
        else if ((value = option_value(argc, argv, &i, "--phase-id")) != NULL) phase_id = value;
        else if ((value = option_value(argc, argv, &i, "--completed")) != NULL) completed = strtoull(value, NULL, 10);
        else if ((value = option_value(argc, argv, &i, "--total")) != NULL) total = strtoull(value, NULL, 10);
        else if ((value = option_value(argc, argv, &i, "--weight")) != NULL) weight = strtoull(value, NULL, 10);
        else if ((value = option_value(argc, argv, &i, "--unit")) != NULL) unit = value;
        else if ((value = option_value(argc, argv, &i, "--source")) != NULL) source = value;
        else if (strcmp(argv[i], "--synthetic") == 0) { synthetic = true; i++; }
        else { usage(); return 2; }
    }
    if (file == NULL || kind == NULL) return 2;
    if (strcmp(kind, "plan_stage") == 0)
        event_v(file, "plan_stage", "id", id, "label", label, "parent", parent, NULL);
    else if (strcmp(kind, "plan_lock") == 0)
        event_v(file, "plan_lock", NULL);
    else if (strcmp(kind, "stage") == 0)
        event_v(file, "stage", "id", id, "label", label, "state", state, "parent", parent,
                "synthetic", synthetic ? "true" : "false", "reason", reason, NULL);
    else if (strcmp(kind, "progress") == 0) {
        char a[32], b[32]; (void)snprintf(a, sizeof(a), "%llu", completed); (void)snprintf(b, sizeof(b), "%llu", total);
        event_v(file, "progress", "stage_id", id, "phase_id", phase_id, "completed", a,
                "total", b, "unit", unit, "source", source, NULL);
    } else if (strcmp(kind, "phase") == 0) {
        char w[32]; (void)snprintf(w, sizeof(w), "%llu", weight);
        event_v(file, "phase", "stage_id", id, "phase_id", phase_id, "label", label, "weight", w, NULL);
    } else if (strcmp(kind, "prompt") == 0) {
        char group[32];
        (void)snprintf(group, sizeof(group), "%ld", (long)getpgrp());
        event_v(file, "prompt", "state", state, "label", label, "pgid", group, NULL);
        /* Do not let sudo snapshot the renderer's raw/no-ISIG termios before
         * the runner has restored terminal modes and handed us foreground.
         * Merely publishing RUN and immediately spawning sudo races here. */
        if (strcmp(state, "RUN") == 0 && getenv("TMOS_CLI_MODE_EFFECTIVE") != NULL) {
            int tty = open("/dev/tty", O_RDWR | O_CLOEXEC);
            if (tty >= 0) {
                bool foreground = false;
                for (unsigned int attempt = 0U; attempt < 500U; attempt++) {
                    if (tcgetpgrp(tty) == getpgrp()) { foreground = true; break; }
                    const struct timespec pause = {.tv_sec = 0, .tv_nsec = 20000000L};
                    (void)nanosleep(&pause, NULL);
                }
                (void)close(tty);
                if (!foreground) {
                    (void)fputs("tmos-cli: administrator prompt could not acquire the terminal\n", stderr);
                    return 1;
                }
            }
        }
    }
    else if (strcmp(kind, "artifact") == 0)
        event_v(file, "artifact", "path", path, NULL);
    else if (strcmp(kind, "job") == 0)
        event_v(file, "job", "title", title, NULL);
    else return 2;
    return 0;
}

int main(int argc, char **argv)
{
    (void)setlocale(LC_ALL, "");
    if (argc < 2) { usage(); return 2; }
    if (strcmp(argv[1], "run") == 0) return command_run(argc, argv);
    if (strcmp(argv[1], "scope") == 0) return command_scope(argc, argv);
    if (strcmp(argv[1], "event") == 0) return command_event(argc, argv);
    if (strcmp(argv[1], "command") == 0) return command_progress(argc, argv);
    usage();
    return 2;
}
