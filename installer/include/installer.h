#ifndef TMOS_INSTALLER_H
#define TMOS_INSTALLER_H

#include <stdbool.h>
#include <stddef.h>

/* Runs argv directly with execvp; no shell parses arguments. Returns exit status. */
int tt_run_command(char *const argv[]);

/* Reads one bounded input line; returns -1 on EOF, invalid arguments, or overflow. */
int tt_read_line(const char *prompt, char *buffer, size_t capacity);

/* Accepts only nonempty ASCII alphanumeric, underscore, hyphen, and dot tokens. */
bool tt_is_safe_token(const char *value, size_t maximum_length);

#endif
