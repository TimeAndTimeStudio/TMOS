/* td-log.h — leveled logger for TD modules. */
#ifndef TD_LOG_H
#define TD_LOG_H

typedef enum {
  TD_LOG_ERROR = 0,
  TD_LOG_WARN = 1,
  TD_LOG_INFO = 2,
  TD_LOG_DEBUG = 3,
} td_log_level;

/* Sink receives already-formatted text (no trailing newline). */
typedef void (*td_log_sink)(td_log_level level, const char *text, void *user);

void td_log_set_level(td_log_level level);
td_log_level td_log_get_level(void);

/* Install a custom sink (NULL restores the default stderr sink). */
void td_log_set_sink(td_log_sink sink, void *user);
void td_log_set_prefix(const char *prefix);

void td_log(td_log_level level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define td_log_error(...) td_log(TD_LOG_ERROR, __VA_ARGS__)
#define td_log_warn(...) td_log(TD_LOG_WARN, __VA_ARGS__)
#define td_log_info(...) td_log(TD_LOG_INFO, __VA_ARGS__)
#define td_log_debug(...) td_log(TD_LOG_DEBUG, __VA_ARGS__)

#endif /* TD_LOG_H */
