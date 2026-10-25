/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Logging to a sink (X-Plane Log.txt or stderr) and an optional own log file.
 */
#ifndef SL_LOG_H
#define SL_LOG_H

typedef enum sl_log_level {
    SL_LOG_DEBUG = 0,
    SL_LOG_INFO,
    SL_LOG_WARN,
    SL_LOG_ERROR
} sl_log_level;

/* Receives one complete line, including the trailing newline. */
typedef void (*sl_log_sink)(const char *line);

/*
 * Starts logging. sink may be NULL (no sink), file_path may be NULL (no
 * file). The file is truncated. Messages below min_level are dropped.
 */
void sl_log_init(sl_log_sink sink, const char *file_path,
                 sl_log_level min_level);
void sl_log_shutdown(void);
void sl_log_set_level(sl_log_level min_level);

#if defined(__GNUC__) || defined(__clang__)
#define SL_PRINTF_LIKE(fmt_idx, arg_idx) \
    __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define SL_PRINTF_LIKE(fmt_idx, arg_idx)
#endif

void sl_log(sl_log_level level, const char *fmt, ...) SL_PRINTF_LIKE(2, 3);

/* "debug", "info", "warn", "error" (case-insensitive); fallback otherwise. */
sl_log_level sl_log_level_from_string(const char *name,
                                      sl_log_level fallback);

#define SL_DEBUG(...) sl_log(SL_LOG_DEBUG, __VA_ARGS__)
#define SL_INFO(...) sl_log(SL_LOG_INFO, __VA_ARGS__)
#define SL_WARN(...) sl_log(SL_LOG_WARN, __VA_ARGS__)
#define SL_ERROR(...) sl_log(SL_LOG_ERROR, __VA_ARGS__)

#endif /* SL_LOG_H */
