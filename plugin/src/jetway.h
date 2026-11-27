/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Jetway control (docs/SPEC.md, 8.7): X-Plane 12's own jetways through
 * sim/ground_ops/jetway, or openSAM (which also handles X-Plane's jetways)
 * through its commands and status dataref. The jetway belongs to the
 * scenery, not to the aircraft, so this is not part of the adapters.
 */
#ifndef SL_JETWAY_H
#define SL_JETWAY_H

#include "sim_io.h"

typedef enum sl_jetway_provider {
    SL_JETWAY_NO_CONTROL = 0,
    SL_JETWAY_NATIVE,   /* X-Plane 12: toggle command, no status */
    SL_JETWAY_OPENSAM   /* openSAM: dock/undock commands and status */
} sl_jetway_provider;

typedef enum sl_jetway_status {
    SL_JW_UNKNOWN = 0,  /* no control */
    SL_JW_NONE,         /* no jetway at this stand (openSAM) */
    SL_JW_RETRACTED,
    SL_JW_MOVING,       /* docking or retracting */
    SL_JW_DOCKED
} sl_jetway_status;

/*
 * Time X-Plane's own jetways are assumed to move (no dataref shows it).
 * To verify in the sim.
 */
#define SL_JETWAY_NATIVE_MOVE_S 45.0
/* openSAM: a dock request gives up after these times. */
#define SL_JETWAY_NO_JETWAY_S 20.0  /* status stays "no jetway" */
#define SL_JETWAY_TIMEOUT_S 120.0   /* not docked */

/* Result bits of sl_jetway_update(): a dock request ended without a
 * docked jetway (the request is cancelled). */
#define SL_JETWAY_NO_JETWAY 1
#define SL_JETWAY_FAILED 2

typedef struct sl_jetway {
    sl_jetway_provider provider;
    const sl_sim_io *sim;
    sl_simcmd cmd_dock;    /* openSAM */
    sl_simcmd cmd_undock;  /* openSAM */
    sl_simcmd cmd_toggle;  /* X-Plane */
    sl_dataref status_ref; /* openSAM */
    int want;              /* last request: 1 docked, 0 retracted */
    /* native: s until the motion ends; openSAM: s since the request;
     * < 0 = no request under way */
    double busy_s;
} sl_jetway;

/* Jetway retracted; looks up the provider (sl_jetway_detect). */
void sl_jetway_init(sl_jetway *jw, const sl_sim_io *sim);

/*
 * Looks up openSAM (preferred) or X-Plane's command again, keeping the
 * jetway state: plugins create their commands when they start, possibly
 * after smartLoad.
 */
void sl_jetway_detect(sl_jetway *jw);

/* New flight: X-Plane places the aircraft with the jetways retracted. */
void sl_jetway_reset(sl_jetway *jw);

/* Docks (1) or retracts (0); nothing happens if already requested. */
void sl_jetway_set(sl_jetway *jw, int on);

/* Advances by dt real seconds. Returns SL_JETWAY_* bits. */
int sl_jetway_update(sl_jetway *jw, double dt);

sl_jetway_status sl_jetway_status_get(const sl_jetway *jw);

/*
 * The jetway as the stand shows it while no request of smartLoad is under
 * way (openSAM, also docked from its own menu): 1 docked, 0 not docked,
 * -1 unknown or moving.
 */
int sl_jetway_external(const sl_jetway *jw);

const char *sl_jetway_provider_name(sl_jetway_provider provider);
const char *sl_jetway_status_name(sl_jetway_status status);

#endif /* SL_JETWAY_H */
