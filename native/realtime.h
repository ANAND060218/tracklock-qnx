#ifndef TRACKLOCK_REALTIME_H
#define TRACKLOCK_REALTIME_H

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>

static inline int tracklock_set_fifo_priority(int priority)
{
    struct sched_param parameters;
    int error;

    parameters.sched_priority = priority;
    error = pthread_setschedparam(pthread_self(), SCHED_FIFO, &parameters);
    if (error != 0) {
        errno = error;
        perror("pthread_setschedparam SCHED_FIFO");
        return 0;
    }
    return 1;
}

#endif
