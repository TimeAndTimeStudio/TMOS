#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int master = -1;
    int slave = -1;
    pid_t child;
    struct winsize size;
    int status = 1;
    struct timespec resize_at = {0, 0};
    unsigned short resized_rows = 0;
    unsigned short resized_columns = 0;
    bool resize_pending = false;
    if (argc != 4 && argc != 5) {
        (void)fprintf(stderr, "usage: pty-fixture ROWS COLUMNS COMMAND [RESIZE_ROWSxCOLUMNS]\n");
        return 2;
    }
    memset(&size, 0, sizeof(size));
    size.ws_row = (unsigned short)strtoul(argv[1], NULL, 10);
    size.ws_col = (unsigned short)strtoul(argv[2], NULL, 10);
    if (argc == 5) {
        char *separator = strchr(argv[4], 'x');
        if (separator == NULL) return 2;
        resized_rows = (unsigned short)strtoul(argv[4], NULL, 10);
        resized_columns = (unsigned short)strtoul(separator + 1, NULL, 10);
        if (resized_rows == 0U || resized_columns == 0U) return 2;
        resize_pending = true;
    }
    if (openpty(&master, &slave, NULL, NULL, &size) != 0) {
        perror("openpty");
        return 1;
    }
    child = fork();
    if (child < 0) {
        perror("fork");
        return 1;
    }
    if (child == 0) {
        (void)close(master);
        if (setsid() < 0 || ioctl(slave, TIOCSCTTY, 0) < 0) _exit(126);
        if (dup2(slave, STDIN_FILENO) < 0 || dup2(slave, STDOUT_FILENO) < 0 ||
            dup2(slave, STDERR_FILENO) < 0) _exit(126);
        if (slave > STDERR_FILENO) (void)close(slave);
        execl("/bin/sh", "sh", "-c", argv[3], (char *)NULL);
        _exit(127);
    }
    (void)close(slave);
    (void)signal(SIGPIPE, SIG_IGN);
    if (resize_pending) {
        (void)clock_gettime(CLOCK_MONOTONIC, &resize_at);
        resize_at.tv_nsec += 250000000L;
        if (resize_at.tv_nsec >= 1000000000L) {
            resize_at.tv_sec++;
            resize_at.tv_nsec -= 1000000000L;
        }
    }
    for (;;) {
        struct pollfd fds[2] = {
            {.fd = master, .events = POLLIN | POLLHUP},
            {.fd = STDIN_FILENO, .events = POLLIN | POLLHUP},
        };
        int ready = poll(fds, 2, resize_pending ? 50 : -1);
        if (resize_pending) {
            struct timespec now;
            (void)clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec > resize_at.tv_sec ||
                (now.tv_sec == resize_at.tv_sec && now.tv_nsec >= resize_at.tv_nsec)) {
                struct winsize resized = {0};
                resized.ws_row = resized_rows;
                resized.ws_col = resized_columns;
                if (ioctl(master, TIOCSWINSZ, &resized) != 0) {
                    perror("resize pty");
                    break;
                }
                (void)kill(-child, SIGWINCH);
                resize_pending = false;
            }
        }
        if (ready == 0) continue;
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            break;
        }
        if (fds[0].revents & (POLLIN | POLLHUP)) {
            char buffer[8192];
            ssize_t count = read(master, buffer, sizeof(buffer));
            if (count > 0) {
                ssize_t offset = 0;
                while (offset < count) {
                    ssize_t written = write(STDOUT_FILENO, buffer + offset,
                                            (size_t)(count - offset));
                    if (written < 0 && errno == EINTR) continue;
                    if (written <= 0) goto done;
                    offset += written;
                }
            } else if (count == 0 || (count < 0 && errno == EIO)) {
                break;
            } else if (errno != EINTR) {
                perror("read pty");
                break;
            }
        }
        if (fds[1].revents & POLLIN) {
            char buffer[1024];
            ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count <= 0) (void)close(STDIN_FILENO);
            else {
                ssize_t offset = 0;
                while (offset < count) {
                    ssize_t written = write(master, buffer + offset,
                                            (size_t)(count - offset));
                    if (written < 0 && errno == EINTR) continue;
                    if (written <= 0) goto done;
                    offset += written;
                }
            }
        }
        if (fds[1].revents & POLLHUP) (void)close(STDIN_FILENO);
    }
done:
    (void)close(master);
    if (waitpid(child, &status, 0) < 0) {
        perror("waitpid");
        return 1;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 1;
}
