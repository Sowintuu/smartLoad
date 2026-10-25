/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Development host: runs the plugin core outside X-Plane with a mock
 * simulator, so the UI can be tested against the real C code.
 *
 *   smartload_devhost [--port N] [--lan] [--debug]
 */
#include "app.h"
#include "config.h"
#include "log.h"
#include "sim_io_mock.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void log_to_stderr(const char *line)
{
    fputs(line, stderr);
}

static double now_s(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    sl_config cfg;
    sl_sim_mock mock;
    sl_sim_io sim;
    sl_app *app;
    double last;
    int i;

    sl_config_defaults(&cfg);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            cfg.port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "--lan") == 0) {
            cfg.allow_lan = 1;
        } else if (strcmp(argv[i], "--debug") == 0) {
            cfg.log_level = SL_LOG_DEBUG;
        } else {
            fprintf(stderr, "usage: %s [--port N] [--lan] [--debug]\n",
                    argv[0]);
            return 2;
        }
    }

    sl_log_init(log_to_stderr, NULL, cfg.log_level);
    sim = sl_sim_mock_init(&mock);
    snprintf(mock.aircraft.description, sizeof(mock.aircraft.description),
             "Dev host aircraft");

    app = sl_app_create(&cfg, &sim);
    if (app == NULL) {
        return 1;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    SL_INFO("dev host running, press Ctrl+C to stop");

    last = now_s();
    while (!g_stop) {
        struct timespec delay = {0, 100 * 1000 * 1000};
        double t;

        nanosleep(&delay, NULL);
        t = now_s();
        mock.time += t - last;
        sl_app_tick(app, t - last);
        last = t;
    }

    sl_app_destroy(app);
    SL_INFO("dev host stopped");
    sl_log_shutdown();
    return 0;
}
