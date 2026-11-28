/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Core application: owns the TCP server and dispatches protocol messages.
 * Contains no XPLM calls; the plugin and the dev host drive it.
 */
#ifndef SL_APP_H
#define SL_APP_H

#include "config.h"
#include "sim_io.h"

#include <stddef.h>
#include <stdint.h>

#define SL_PROTOCOL_VERSION 1

#ifndef SL_VERSION
#define SL_VERSION "0.0.0-dev"
#endif

typedef struct sl_app sl_app;

/*
 * Creates the application, sets up the user aircraft and starts the server.
 * If the port cannot be opened, the app still works and retries
 * periodically. cfg_path is where changed options are saved (NULL = not
 * saved). Returns NULL only if out of memory. cfg and sim are copied.
 */
sl_app *sl_app_create(const sl_config *cfg, const sl_sim_io *sim,
                      const char *cfg_path);
void sl_app_destroy(sl_app *app);

/* Runs one step. dt is the real time in seconds since the last call. */
void sl_app_tick(sl_app *app, double dt);

/* Sets up the user aircraft again now (menu "Reset smartLoad"). */
void sl_app_aircraft_changed(sl_app *app);

/*
 * X-Plane loaded the user aircraft or started a new flight. The setup is
 * done after SL_APP_SETTLE_S seconds of ticks: at the time of the message
 * the aircraft is not yet placed on the ground and X-Plane has not yet
 * applied the payload and fuel of the flight.
 */
#define SL_APP_SETTLE_S 3.0
/* new_aircraft: another aircraft (PLANE_LOADED), not only a new flight. */
void sl_app_aircraft_loaded(sl_app *app, int new_aircraft);

/*
 * Dataref probe of the active adapter: logged, and returned as JSON
 * (caller frees; NULL without adapter).
 */
cJSON *sl_app_probe(sl_app *app);

/*
 * Writes a profile skeleton of the current aircraft to
 * <plugin folder>/exports/. Returns 0 and the file in path_out.
 */
int sl_app_export_profile(sl_app *app, char *path_out, size_t size);

/* Commands for X-Plane key bindings and the menu (docs/SPEC.md, 5.4). */
typedef enum sl_command {
    SL_CMD_START = 0,
    SL_CMD_PAUSE_TOGGLE,
    SL_CMD_DEBOARD,
    SL_CMD_INSTANT,
    SL_CMD_CHOCKS_TOGGLE,
    SL_CMD_GPU_TOGGLE,
    SL_CMD_JETWAY_TOGGLE,
    SL_CMD_READY,
    SL_CMD_PUSHBACK_REQUEST,
    SL_CMD_PUSHBACK_PLAN,
    SL_CMD_PUSHBACK_CANCEL,
    SL_CMD_COUNT
} sl_command;

/* "smartLoad/start", ... */
const char *sl_command_name(sl_command cmd);
const char *sl_command_description(sl_command cmd);
/* Runs a command; problems are reported as warning events. */
void sl_app_run_command(sl_app *app, sl_command cmd);

/* Values published as datarefs (docs/SPEC.md, 5.5). */
typedef struct sl_status {
    int state;           /* sl_state */
    int pax_on_board;
    int pax_target;
    float cargo_kg;      /* bags and freight on board */
    float fuel_target_kg;
    float progress;      /* 0..1 */
    int chocks;
    int gpu;
    int jetway;          /* docked or docking */
} sl_status;

void sl_app_status(const sl_app *app, sl_status *out);

/* Port the server listens on, 0 if it is not running. */
uint16_t sl_app_port(const sl_app *app);

/* Connected clients (also before the handshake). */
int sl_app_client_count(const sl_app *app);

/* Current configuration (options can change while running). */
const sl_config *sl_app_config(const sl_app *app);

#endif /* SL_APP_H */
