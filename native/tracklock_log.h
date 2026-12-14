#ifndef TRACKLOCK_LOG_H
#define TRACKLOCK_LOG_H

#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/slog2.h>

static slog2_buffer_t tracklock_slog_buf = NULL;

static inline void tracklock_slog_init(const char *set_name)
{
    slog2_buffer_set_config_t config;

    memset(&config, 0, sizeof(config));
    config.num_buffers = 1;
    config.buffer_set_name = set_name;
    config.verbosity_level = SLOG2_INFO;
    config.buffer_config[0].buffer_name = "events";
    config.buffer_config[0].num_pages = 1;
    if (slog2_register(&config, &tracklock_slog_buf, 0u) == -1) {
        tracklock_slog_buf = NULL;
    }
}

static inline void tracklock_slog(uint8_t severity, const char *fmt, ...)
{
    va_list args;

    if (tracklock_slog_buf == NULL) {
        return;
    }
    va_start(args, fmt);
    (void)vslog2f(tracklock_slog_buf, 0u, severity, fmt, args);
    va_end(args);
}

#endif
