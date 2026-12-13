#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "realtime.h"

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

extern char **environ;

typedef struct {
    const char *name;
    char path[PATH_MAX];
    pid_t pid;
    unsigned int epoch;
    unsigned int respawns;
    time_t window_start;
} child_t;

static int write_epoch(const char *letter, unsigned int epoch)
{
    char command[32];
    int fd = open("/dev/interlock", O_WRONLY);
    int length;
    ssize_t written;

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

static int spawn_child(child_t *child)
{
    char epoch_text[16];
    char *arguments[3];
    int error;

    (void)snprintf(epoch_text, sizeof(epoch_text), "%u", child->epoch);
    arguments[0] = child->path;
    arguments[1] = epoch_text;
    arguments[2] = NULL;
    error = posix_spawn(&child->pid, child->path, NULL, NULL, arguments,
                        environ);
    if (error != 0) {
        errno = error;
        perror(child->path);
        return 0;
    }
    fprintf(stderr, "spawned %s pid=%ld epoch=%u\n", child->name,
            (long)child->pid, child->epoch);
    return 1;
}

static int set_child_path(child_t *child, const char *directory)
{
    int length = snprintf(child->path, sizeof(child->path), "%s/%s",
                          directory, child->name);
    return length > 0 && (size_t)length < sizeof(child->path);
}

int main(int argc, char **argv)
{
    child_t children[2] = {
        {"ilk_a", "", -1, 1u, 0u, 0},
        {"ilk_b", "", -1, 1u, 0u, 0}
    };
    char directory[PATH_MAX];
    char *slash;
    unsigned int index;

    if (argc != 1 || strlen(argv[0]) >= sizeof(directory)) {
        fprintf(stderr, "usage: %s\n", argv[0]);
        return 2;
    }
    if (!tracklock_set_fifo_priority(40)) {
        return 1;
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
    for (index = 0u; index < 2u; ++index) {
        if (!set_child_path(&children[index], directory) ||
            !spawn_child(&children[index])) {
            return 1;
        }
    }

    for (;;) {
        int status;
        pid_t exited;
        child_t *child = NULL;
        time_t now;

        exited = waitpid(-1, &status, 0);
        if (exited == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("waitpid");
            return 1;
        }
        for (index = 0u; index < 2u; ++index) {
            if (children[index].pid == exited) {
                child = &children[index];
                break;
            }
        }
        if (child == NULL) {
            fprintf(stderr, "reaped untracked child pid=%ld\n", (long)exited);
            continue;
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
        ++child->epoch;
        if (child->epoch == 0u) {
            fprintf(stderr, "%s epoch overflow\n", child->name);
            return 1;
        }
        if (!spawn_child(child)) {
            child->pid = -1;
            continue;
        }
        if (!write_epoch(child->name + 4, child->epoch)) {
            fprintf(stderr, "epoch update failed for %s\n", child->name);
        }
    }
}
