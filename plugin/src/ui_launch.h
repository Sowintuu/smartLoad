/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Starts the control window from the plugin (docs/SPEC.md, 12.6): the
 * bundled app in <plugin folder>/ui/, or the command from smartLoad.json.
 * No XPLM calls, so it is tested with real processes.
 */
#ifndef SL_UI_LAUNCH_H
#define SL_UI_LAUNCH_H

#include <stddef.h>
#include <stdint.h>

/* Seconds after a flight is loaded before the automatic start, so that a
 * window that is already open can reconnect first. */
#define SL_UI_AUTO_DELAY_S 5.0

/* Started processes that are tracked (a second start only raises the
 * running window and exits, see the UI's single-instance guard). */
#define SL_UI_MAX_PROCS 4

/* Output of the control window (Linux, macOS), overwritten on each start. */
#define SL_UI_LOG_FILE "smartLoad-UI.log"

typedef struct sl_ui_launcher {
    char plugin_dir[1024];
    char command[1024];  /* "" = bundled app */
    uint16_t port;
    double auto_in;      /* > 0: automatic start pending */
#if defined(_WIN32)
    void *procs[SL_UI_MAX_PROCS];  /* process HANDLEs, NULL = free */
#else
    long procs[SL_UI_MAX_PROCS];   /* pids, 0 = free */
#endif
} sl_ui_launcher;

/* command may be NULL or "" (bundled app). */
void sl_ui_init(sl_ui_launcher *l, const char *plugin_dir,
                const char *command, uint16_t port);

/*
 * Starts the control window. Returns 0 on success; otherwise -1 with a
 * reason in err. Does not wait for the program.
 */
int sl_ui_start(sl_ui_launcher *l, char *err, size_t err_size);

/* 1 while a started process runs (also reaps finished ones). */
int sl_ui_running(sl_ui_launcher *l);

/* A flight was loaded: schedules the automatic start. */
void sl_ui_flight_loaded(sl_ui_launcher *l);

/*
 * Call every flight loop. Returns 1 once when the automatic start is due
 * and should happen: enabled, no started window running and no client
 * connected (a window that is already open is not started again).
 */
int sl_ui_auto_due(sl_ui_launcher *l, double dt, int enabled, int clients);

/* Forgets the processes; they keep running (the window shows offline). */
void sl_ui_release(sl_ui_launcher *l);

/* Path of the bundled app's executable. Returns 0, or -1 if too long. */
int sl_ui_bundled_path(const char *plugin_dir, char *out, size_t size);

/*
 * 0 if an environment entry ("NAME=value") must not be passed on: library
 * and Python/Qt paths of X-Plane's environment (e.g. the Steam runtime's
 * LD_LIBRARY_PATH and LD_PRELOAD) break the bundled Qt.
 */
int sl_ui_env_keep(const char *entry);

#endif /* SL_UI_LAUNCH_H */
