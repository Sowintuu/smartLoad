/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Development host: runs the plugin core outside X-Plane with a mock
 * simulator, so the UI can be tested against the real C code.
 *
 *   smartload_devhost [--port N] [--lan] [--debug]
 *
 * Commands on stdin change the simulated aircraft (type "help").
 */
#include "app.h"
#include "config.h"
#include "log.h"
#include "sim_io_mock.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ENGINES "sim/flightmodel/engine/ENGN_running"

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

static void print_help(void)
{
    fputs("commands:\n"
          "  engines 0|1   all engines off / running\n"
          "  gs <kt>       ground speed\n"
          "  ground 0|1    in the air / on the ground\n"
          "  brake 0|1     parking brake\n"
          "  beacon 0|1    beacon light\n"
          "  belts 0|1     seat belt signs\n"
          "  pause 0|1     simulator pause\n"
          "  fuel <kg>     set the fuel of every tank (fuel burn)\n"
          "  extpwr 0|1    EXT PWR switch in the cockpit (generic: gpu_on)\n"
          "  brakepress 0|1 brake accumulator empty / full\n"
          "  cmd <name>    run an X-Plane command, e.g. cmd chocks_toggle\n"
          "  opensam       add openSAM (jetway status 1, then 'reload')\n"
          "  jwstatus <n>  openSAM jetway status: -1 moving, 0 none, 1, 2\n"
          "  bp <step>     Better Pushback: add (then found within 5 s),\n"
          "                start (started by hand in BP), connect, lift,\n"
          "                route (route drawn in the late plan),\n"
          "                done (route finished), away (disconnected),\n"
          "                pin (driver shows the pin), gone (drove away),\n"
          "                off (plugin disabled)\n"
          "  arrive        on ground, stopped, brake set, engines and\n"
          "                beacon off\n"
          "  depart        engines running, beacon on, brake released\n"
          "  reload        set up the aircraft again (e.g. new profile)\n"
          "  status        show the simulated values\n",
          stderr);
}

static void set_engines(sl_sim_mock *mock, float value)
{
    sl_sim_mock_set(mock, ENGINES, 0, value);
    sl_sim_mock_set(mock, ENGINES, 1, value);
}

static void print_status(const sl_sim_mock *m)
{
    fprintf(stderr,
            "ground %.0f, gs %.1f kt, engines %.0f, brake %.1f, beacon %.0f,"
            " paused %d, fuel %.0f/%.0f/%.0f kg, payload %.0f kg,"
            " ext pwr %.0f, gpu volts %.0f, chocks %.0f,"
            " jetway toggles %d, opensam status %.0f,"
            " bp started %.0f connected %.0f lift %.1f route %.0f"
            " complete %.0f pin %.0f (calls %d, planner %d,"
            " disconnects %d)\n",
            sl_sim_mock_get(m, "sim/flightmodel/failures/onground_any", 0),
            sl_sim_mock_get(m, "sim/flightmodel/position/groundspeed", 0)
                / 0.514444,
            sl_sim_mock_get(m, ENGINES, 0),
            sl_sim_mock_get(m, "sim/flightmodel/controls/parkbrake",
                            0),
            sl_sim_mock_get(m, "sim/cockpit2/switches/beacon_on", 0),
            m->paused,
            sl_sim_mock_get(m, "sim/flightmodel/weight/m_fuel", 0),
            sl_sim_mock_get(m, "sim/flightmodel/weight/m_fuel", 1),
            sl_sim_mock_get(m, "sim/flightmodel/weight/m_fuel", 2),
            sl_sim_mock_get(m, "sim/flightmodel/weight/m_fixed", 0),
            sl_sim_mock_get(m, "sim/cockpit/electrical/gpu_on", 0),
            sl_sim_mock_get(m, "sim/cockpit2/electrical/GPU_generator_volts",
                            0),
            sl_sim_mock_get(m, "sim/flightmodel2/gear/is_chocked", 0),
            sl_sim_mock_command_count(m, "sim/ground_ops/jetway"),
            sl_sim_mock_get(m, "opensam/jetway/status", 0),
            sl_sim_mock_get(m, "bp/started", 0),
            sl_sim_mock_get(m, "bp/connected", 0),
            sl_sim_mock_get(m, "bp/anim/lift", 0),
            sl_sim_mock_get(m, "bp/plan_complete", 0),
            sl_sim_mock_get(m, "bp/op_complete", 0),
            sl_sim_mock_get(m, "bp/anim/clear_signal", 0),
            sl_sim_mock_command_count(m, "BetterPushback/connect_first"),
            sl_sim_mock_command_count(m, "BetterPushback/start"),
            sl_sim_mock_command_count(m, "BetterPushback/disconnect"));
}

/* Scripted Better Pushback steps (the mock has no tug). */
static int run_bp(sl_sim_mock *mock, const char *step)
{
    if (strcmp(step, "add") == 0) {
        sl_sim_mock_add_better_pushback(mock);
    } else if (strcmp(step, "off") == 0) {
        sl_sim_mock_set_plugin(mock, "skiselkov.BetterPushback", 0);
    } else if (strcmp(step, "start") == 0) {
        sl_sim_mock_set(mock, "bp/started", 0, 1.0f);
    } else if (strcmp(step, "connect") == 0) {
        sl_sim_mock_set(mock, "bp/connected", 0, 1.0f);
        sl_sim_mock_set(mock, "bp/anim/lift", 0, 0.0f);
    } else if (strcmp(step, "lift") == 0) {
        sl_sim_mock_set(mock, "bp/anim/lift", 0, 1.0f);
    } else if (strcmp(step, "route") == 0) {
        sl_sim_mock_set(mock, "bp/plan_complete", 0, 1.0f);
    } else if (strcmp(step, "done") == 0) {
        sl_sim_mock_set(mock, "bp/op_complete", 0, 1.0f);
    } else if (strcmp(step, "away") == 0) {
        sl_sim_mock_set(mock, "bp/connected", 0, 0.0f);
    } else if (strcmp(step, "pin") == 0) {
        sl_sim_mock_set(mock, "bp/anim/clear_signal", 0, 1.0f);
    } else if (strcmp(step, "gone") == 0) {
        sl_sim_mock_set(mock, "bp/started", 0, 0.0f);
        sl_sim_mock_set(mock, "bp/connected", 0, 0.0f);
        sl_sim_mock_set(mock, "bp/op_complete", 0, 0.0f);
        sl_sim_mock_set(mock, "bp/plan_complete", 0, 0.0f);
        sl_sim_mock_set(mock, "bp/anim/clear_signal", 0, 0.0f);
    } else {
        return -1;
    }
    return 0;
}

/* "cmd chocks_toggle" -> sl_command */
static int run_app_command(sl_app *app, const char *name)
{
    char full[64];
    int i;

    snprintf(full, sizeof(full), "smartLoad/%s", name);
    for (i = 0; i < SL_CMD_COUNT; i++) {
        if (strcmp(full, sl_command_name((sl_command)i)) == 0) {
            sl_app_run_command(app, (sl_command)i);
            return 0;
        }
    }
    fputs("commands:", stderr);
    for (i = 0; i < SL_CMD_COUNT; i++) {
        fprintf(stderr, " %s", sl_command_name((sl_command)i) + 10);
    }
    fputc('\n', stderr);
    return -1;
}

static void run_command(sl_sim_mock *mock, sl_app *app, char *line)
{
    char cmd[32];
    char arg[48];
    double value = 0.0;
    int n = sscanf(line, "%31s %lf", cmd, &value);

    if (n < 1) {
        return;
    }
    if (strcmp(cmd, "cmd") == 0) {
        if (sscanf(line, "%31s %47s", cmd, arg) == 2) {
            run_app_command(app, arg);
        } else {
            run_app_command(app, "");
        }
        return;
    }
    if (strcmp(cmd, "bp") == 0) {
        if (sscanf(line, "%31s %47s", cmd, arg) != 2
            || run_bp(mock, arg) != 0) {
            print_help();
            return;
        }
        print_status(mock);
        return;
    }
    if (strcmp(cmd, "extpwr") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/cockpit/electrical/gpu_on", 0,
                        (float)value);
    } else if (strcmp(cmd, "brakepress") == 0 && n == 2) {
        sl_sim_mock_set(mock,
                        "sim/cockpit2/hydraulics/indicators/"
                        "brake_accumulator_pressure_ratio",
                        0, (float)value);
    } else if (strcmp(cmd, "engines") == 0 && n == 2) {
        set_engines(mock, (float)value);
    } else if (strcmp(cmd, "gs") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/flightmodel/position/groundspeed", 0,
                        (float)(value * 0.514444));
    } else if (strcmp(cmd, "ground") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/flightmodel/failures/onground_any", 0,
                        (float)value);
    } else if (strcmp(cmd, "brake") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/flightmodel/controls/parkbrake", 0,
                        (float)value);
    } else if (strcmp(cmd, "belts") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/cockpit2/switches/fasten_seat_belts", 0,
                        (float)value);
    } else if (strcmp(cmd, "beacon") == 0 && n == 2) {
        sl_sim_mock_set(mock, "sim/cockpit2/switches/beacon_on", 0,
                        (float)value);
    } else if (strcmp(cmd, "pause") == 0 && n == 2) {
        mock->paused = value != 0.0;
    } else if (strcmp(cmd, "fuel") == 0 && n == 2) {
        int i;
        for (i = 0; i < 3; i++) {
            sl_sim_mock_set(mock, "sim/flightmodel/weight/m_fuel", i,
                            (float)value);
        }
    } else if (strcmp(cmd, "arrive") == 0) {
        sl_sim_mock_set(mock, "sim/flightmodel/failures/onground_any", 0, 1);
        sl_sim_mock_set(mock, "sim/flightmodel/position/groundspeed", 0, 0);
        sl_sim_mock_set(mock, "sim/flightmodel/controls/parkbrake", 0,
                        1);
        sl_sim_mock_set(mock, "sim/cockpit2/switches/beacon_on", 0, 0);
        set_engines(mock, 0);
    } else if (strcmp(cmd, "depart") == 0) {
        sl_sim_mock_set(mock, "sim/flightmodel/controls/parkbrake", 0,
                        0);
        sl_sim_mock_set(mock, "sim/cockpit2/switches/beacon_on", 0, 1);
        set_engines(mock, 1);
    } else if (strcmp(cmd, "opensam") == 0) {
        sl_sim_mock_add_opensam(mock);
    } else if (strcmp(cmd, "jwstatus") == 0 && n == 2) {
        sl_sim_mock_set(mock, "opensam/jetway/status", 0, (float)value);
    } else if (strcmp(cmd, "reload") == 0) {
        sl_app_aircraft_changed(app);
    } else if (strcmp(cmd, "status") == 0) {
        /* printed below */
    } else {
        print_help();
        return;
    }
    print_status(mock);
}

/* Reads complete lines from non-blocking stdin. */
static void poll_stdin(sl_sim_mock *mock, sl_app *app)
{
    static char buf[256];
    static size_t len;
    ssize_t n;

    while ((n = read(STDIN_FILENO, buf + len, sizeof(buf) - 1 - len)) > 0) {
        char *nl;
        len += (size_t)n;
        buf[len] = '\0';
        while ((nl = strchr(buf, '\n')) != NULL) {
            *nl = '\0';
            run_command(mock, app, buf);
            len -= (size_t)(nl + 1 - buf);
            memmove(buf, nl + 1, len + 1);
        }
        if (len == sizeof(buf) - 1) {
            len = 0; /* overlong line */
        }
    }
}

int main(int argc, char **argv)
{
    sl_config cfg;
    sl_sim_mock mock;
    sl_sim_io sim;
    sl_app *app;
    char cfg_path[1024] = "";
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
        } else if (strcmp(argv[i], "--dir") == 0 && i + 1 < argc) {
            /* Plugin folder: smartLoad.json, profiles/, exports/. */
            snprintf(cfg_path, sizeof(cfg_path), "%s/smartLoad.json",
                     argv[++i]);
        } else {
            fprintf(stderr,
                    "usage: %s [--port N] [--lan] [--debug] [--dir FOLDER]\n",
                    argv[0]);
            return 2;
        }
    }

    sl_log_init(log_to_stderr, NULL, cfg.log_level);
    sim = sl_sim_mock_init(&mock);
    snprintf(mock.aircraft.description, sizeof(mock.aircraft.description),
             "Dev host aircraft");

    app = sl_app_create(&cfg, &sim, cfg_path[0] != '\0' ? cfg_path : NULL);
    if (app == NULL) {
        return 1;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    SL_INFO("dev host running, press Ctrl+C to stop, type help for commands");
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL, 0) | O_NONBLOCK);

    last = now_s();
    while (!g_stop) {
        struct timespec delay = {0, 100 * 1000 * 1000};
        double t;

        nanosleep(&delay, NULL);
        poll_stdin(&mock, app);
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
