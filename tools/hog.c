#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "realtime.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

int main(int argc, char **argv)
{
    char *end;
    unsigned long duration;
    uint64_t cycles_per_second = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    uint64_t started;
    uint64_t now;
    volatile uint64_t work = 0u;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <duration-seconds>\n", argv[0]);
        return 2;
    }
    errno = 0;
    duration = strtoul(argv[1], &end, 10);
    if (errno != 0 || argv[1][0] == '\0' || *end != '\0' ||
        duration == 0ul || duration > 3600ul ||
        cycles_per_second == 0u ||
        (uint64_t)duration > UINT64_MAX / cycles_per_second) {
        fprintf(stderr, "invalid duration or QNX clock rate\n");
        return 2;
    }
    /* SCHED_FIFO applies the requested priority-20 CPU load. */
    if (!tracklock_set_fifo_priority(20)) {
        return 1;
    }
    /* ClockCycles is measured against the verified qtime frequency. */
    started = ClockCycles();
    do {
        now = ClockCycles();
        ++work;
    } while (now - started < (uint64_t)duration * cycles_per_second);

    printf("hog complete: priority=20 duration=%lu s work=%llu\n", duration,
           (unsigned long long)work);
    if (fflush(stdout) != 0) {
        perror("fflush");
        return 1;
    }
    return 0;
}
