/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "log.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define SL_LOG_LINE_MAX 1024

static sl_log_sink g_sink;
static FILE *g_file;
static sl_log_level g_min_level = SL_LOG_INFO;

static const char *level_name(sl_log_level level)
{
    switch (level) {
    case SL_LOG_DEBUG:
        return "DEBUG";
    case SL_LOG_INFO:
        return "INFO";
    case SL_LOG_WARN:
        return "WARN";
    case SL_LOG_ERROR:
        return "ERROR";
    }
    return "?";
}

void sl_log_init(sl_log_sink sink, const char *file_path,
                 sl_log_level min_level)
{
    sl_log_shutdown();
    g_sink = sink;
    g_min_level = min_level;
    if (file_path != NULL) {
        g_file = fopen(file_path, "w");
    }
}

void sl_log_shutdown(void)
{
    if (g_file != NULL) {
        fclose(g_file);
        g_file = NULL;
    }
    g_sink = NULL;
}

void sl_log_set_level(sl_log_level min_level)
{
    g_min_level = min_level;
}

void sl_log(sl_log_level level, const char *fmt, ...)
{
    char msg[SL_LOG_LINE_MAX];
    char line[SL_LOG_LINE_MAX + 32];
    va_list args;

    if (level < g_min_level) {
        return;
    }

    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    if (g_sink != NULL) {
        snprintf(line, sizeof(line), "smartLoad: [%s] %s\n",
                 level_name(level), msg);
        g_sink(line);
    }
    if (g_file != NULL) {
        char stamp[32];
        time_t now = time(NULL);
        struct tm tm_now;
#if defined(_WIN32)
        localtime_s(&tm_now, &now);
#else
        localtime_r(&now, &tm_now);
#endif
        strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm_now);
        fprintf(g_file, "%s [%s] %s\n", stamp, level_name(level), msg);
        fflush(g_file);
    }
}

static int equals_nocase(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == *b;
}

sl_log_level sl_log_level_from_string(const char *name,
                                      sl_log_level fallback)
{
    if (name == NULL) {
        return fallback;
    }
    if (equals_nocase(name, "debug")) {
        return SL_LOG_DEBUG;
    }
    if (equals_nocase(name, "info")) {
        return SL_LOG_INFO;
    }
    if (equals_nocase(name, "warn") || equals_nocase(name, "warning")) {
        return SL_LOG_WARN;
    }
    if (equals_nocase(name, "error")) {
        return SL_LOG_ERROR;
    }
    return fallback;
}
