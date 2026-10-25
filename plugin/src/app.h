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

/* The user aircraft was (re)loaded. */
void sl_app_aircraft_changed(sl_app *app);

/* Port the server listens on, 0 if it is not running. */
uint16_t sl_app_port(const sl_app *app);

#endif /* SL_APP_H */
