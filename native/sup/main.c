#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "realtime.h"
#include "tracklock_log.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <spawn.h>
#include <signal.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

extern char **environ;

typedef struct {
    const char *name;
    char path[PATH_MAX];
    pid_t pid;
    int role;
    unsigned int epoch;
    unsigned int respawns;
    time_t window_start;
} child_t;

static int write_epoch(const char *letter, unsigned int epoch)
{
    char command[32];
    int fd = -1;
    int length;
    ssize_t written;
    unsigned int attempt;

    for (attempt = 0u; attempt < 100u; ++attempt) {
        fd = open("/dev/interlock", O_WRONLY);
        if (fd != -1) {
            break;
        }
        if (errno != ENOENT && errno != EACCES) {
            perror("open /dev/interlock");
            return 0;
        }
        {
            struct timespec delay = {0, 50000000L};
            if (nanosleep(&delay, NULL) == -1 && errno != EINTR) {
                perror("nanosleep waiting for /dev/interlock");
                return 0;
            }
        }
    }
    if (fd == -1) {
        perror("open /dev/interlock");
        return 0;
    }
    length = snprintf(command, sizeof(command), "epoch %s %u", letter, epoch);
    written = write(fd, command, (size_t)length);
    if (written != length) {
        if (written == -1) {
            perror("write epoch");
        } else {
            fprintf(stderr, "short write updating epoch %s\n", letter);
        }
        (void)close(fd);
        return 0;
    }
    if (close(fd) == -1) {
        perror("close /dev/interlock");
        return 0;
    }
    return 1;
}

static int spawn_child(child_t *child, unsigned int epoch_a,
                       unsigned int epoch_b)
{
    char epoch_text[16];
    char epoch_a_text[16];
    char epoch_b_text[16];
    char *arguments[4];
    int error;

    arguments[0] = child->path;
    if (child->role == 0) {
        (void)snprintf(epoch_a_text, sizeof(epoch_a_text), "%u", epoch_a);
        (void)snprintf(epoch_b_text, sizeof(epoch_b_text), "%u", epoch_b);
        arguments[1] = epoch_a_text;
        arguments[2] = epoch_b_text;
        arguments[3] = NULL;
    } else if (child->role == 1 || child->role == 2) {
        (void)snprintf(epoch_text, sizeof(epoch_text), "%u", child->epoch);
        arguments[1] = epoch_text;
        arguments[2] = NULL;
    } else {
        arguments[1] = NULL;
    }
    error = posix_spawn(&child->pid, child->path, NULL, NULL, arguments,
                        environ);
    if (error != 0) {
        errno = error;
        perror(child->path);
        return 0;
    }
    if (child->role == 1 || child->role == 2) {
        fprintf(stderr, "spawned %s pid=%ld epoch=%u\n", child->name,
                (long)child->pid, child->epoch);
    } else {
        fprintf(stderr, "spawned %s pid=%ld\n", child->name,
                (long)child->pid);
    }
    return 1;
}

static int set_child_path(child_t *child, const char *directory)
{
    int length = snprintf(child->path, sizeof(child->path), "%s/%s",
                          directory, child->name);
    return length > 0 && (size_t)length < sizeof(child->path);
}

static int log_recovery(FILE *log, const child_t *child,
                        uint64_t started, uint64_t cycles_per_second)
{
    uint64_t recovered = ClockCycles();
    uint64_t recovery_us =
        (recovered - started) * UINT64_C(1000000) / cycles_per_second;

    if (fprintf(log, "recovery child=%s epoch=%u recovery_us=%llu\n",
                child->name, child->epoch,
                (unsigned long long)recovery_us) < 0 ||
        fflush(log) == EOF) {
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    child_t children[4] = {
        {"ilk_vote", "", -1, 0, 1u, 0u, 0},
        {"ilk_a", "", -1, 1, 1u, 0u, 0},
        {"ilk_b", "", -1, 2, 1u, 0u, 0},
        {"ilk_io", "", -1, 3, 1u, 0u, 0}
    };
    char directory[PATH_MAX];
    char *slash;
    FILE *recovery_log;
    unsigned int index;

    if (argc != 1 || strlen(argv[0]) >= sizeof(directory)) {
        fprintf(stderr, "usage: %s\n", argv[0]);
        return 2;
    }
    if (!tracklock_set_fifo_priority(40)) {
        return 1;
    }
    tracklock_slog_init("tracklock_sup");
    tracklock_slog(SLOG2_INFO, "sup started");
    recovery_log = fopen("/tmp/tracklock-recovery.log", "w");
    if (recovery_log == NULL) {
        perror("open recovery timing log");
    }
    strcpy(directory, argv[0]);
    slash = strrchr(directory, '/');
    if (slash == NULL) {
        strcpy(directory, ".");
    } else if (slash == directory) {
        slash[1] = '\0';
    } else {
        *slash = '\0';
    }
    for (index = 0u; index < 4u; ++index) {
        if (!set_child_path(&children[index], directory) ||
            !spawn_child(&children[index], children[1].epoch,
                         children[2].epoch)) {
            unsigned int cleanup_index;
            for (cleanup_index = 0u; cleanup_index < index;
                 ++cleanup_index) {
                (void)kill(children[cleanup_index].pid, SIGTERM);
            }
            return 1;
        }
    }

    for (;;) {
        int status;
        pid_t exited;
        child_t *child = NULL;
        time_t now;
        uint64_t recovery_started = 0u;
        uint64_t cycles_per_second = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

        exited = waitpid(-1, &status, 0);
        if (exited == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("waitpid");
            return 1;
        }
        for (index = 0u; index < 4u; ++index) {
            if (children[index].pid == exited) {
                child = &children[index];
                break;
            }
        }
        if (child == NULL) {
            fprintf(stderr, "reaped untracked child pid=%ld\n", (long)exited);
            continue;
        }
        if ((child->role == 1 || child->role == 2) &&
            cycles_per_second == 0u) {
            fprintf(stderr, "QNX clock rate unavailable for recovery timing\n");
            return 1;
        }
        if (child->role == 1 || child->role == 2) {
            /* ClockCycles starts the measured channel recovery interval. */
            recovery_started = ClockCycles();
        }
        now = time(NULL);
        if (now - child->window_start >= 10) {
            child->window_start = now;
            child->respawns = 0u;
        }
        if (++child->respawns > 5u) {
            fprintf(stderr, "%s exceeded five respawns in ten seconds\n",
                    child->name);
            child->pid = -1;
            continue;
        }
        fprintf(stderr, "child %s exit status=%d\n", child->name, status);
        if (child->role == 1 || child->role == 2) {
            ++child->epoch;
            if (child->epoch == 0u) {
                fprintf(stderr, "%s epoch overflow\n", child->name);
                return 1;
            }
            tracklock_slog(SLOG2_WARNING,
                           "respawning child=%s status=%d new_epoch=%u",
                           child->name, status, child->epoch);
        }
        if (!spawn_child(child, children[1].epoch, children[2].epoch)) {
            child->pid = -1;
            continue;
        }
        if (child->role == 1 || child->role == 2) {
            if (!write_epoch(child->name + 4, child->epoch)) {
                fprintf(stderr, "epoch update failed for %s\n", child->name);
            } else if (recovery_log == NULL) {
                fprintf(stderr, "recovery timing log unavailable\n");
            } else if (!log_recovery(recovery_log, child,
                                     recovery_started,
                                     cycles_per_second)) {
                fprintf(stderr, "failed to write recovery timing log\n");
            }
        }
    }
}
