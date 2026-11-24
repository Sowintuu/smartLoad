/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Turnaround state machine (docs/SPEC.md, section 6): owns the loadsheet and
 * the loading engine and reacts to commands and to the flight phase.
 */
#ifndef SL_TURN_H
#define SL_TURN_H

#include "engine.h"
#include "load.h"
#include "log.h"
#include "phase.h"

typedef enum sl_state {
    SL_STATE_IDLE = 0,
    SL_STATE_PLANNED,
    SL_STATE_LOADING,
    SL_STATE_PAUSED,
    SL_STATE_LOADED,
    SL_STATE_DEPARTED,
    SL_STATE_ARRIVED,
    SL_STATE_UNLOADING
} sl_state;

/* code is a stable identifier (e.g. "BOARDING_COMPLETE"). */
typedef void (*sl_event_cb)(void *user, sl_log_level level, const char *code,
                            const char *message);

typedef struct sl_turn_options {
    sl_engine_options engine;
    double arrival_debounce_s;
    int continue_when_paused;  /* keep loading while the sim is paused */
    int block_above_limits;    /* refuse start if the target exceeds limits */
} sl_turn_options;

typedef struct sl_turn {
    sl_state state;
    sl_turn_options opt;
    sl_engine engine;
    sl_engine_inputs doors;  /* door fields, set by sl_turn_set_doors() */
    sl_loadsheet sheet;
    int has_sheet;
    int sheet_pending;   /* stored, applied when possible */
    int time_factor;     /* 1, 2, 5, 10; 0 = instant */
    double arrival_timer;
    int hold_arrival;    /* arrival rule waits (pushback, set by caller) */
    const char *blocked[SL_OP_COUNT];  /* last reported block reasons */
    int fuel_belt_warning;  /* fuelling, pax on board, seat belt signs on */
    sl_event_cb on_event;
    void *user;
} sl_turn;

void sl_turn_default_options(sl_turn_options *opt);

void sl_turn_init(sl_turn *t, const sl_layout *layout,
                  const sl_turn_options *opt, unsigned long long seed,
                  sl_event_cb on_event, void *user);

/*
 * (Re)starts with the given load, e.g. after an aircraft was loaded:
 * IDLE on the ground with engines off, DEPARTED otherwise.
 */
void sl_turn_reset(sl_turn *t, const sl_load *current,
                   const sl_phase *phase);

/*
 * Commands. Return NULL on success or an error code ("no_loadsheet",
 * "not_on_ground", "aircraft_departed", "busy_unloading",
 * "nothing_to_unload", "invalid_state", "limit_exceeded").
 */
const char *sl_turn_set_loadsheet(sl_turn *t, const sl_loadsheet *sheet);
const char *sl_turn_start(sl_turn *t, int mask, const sl_phase *phase);
const char *sl_turn_pause(sl_turn *t);
const char *sl_turn_resume(sl_turn *t);
const char *sl_turn_abort(sl_turn *t);
const char *sl_turn_deboard(sl_turn *t, const sl_phase *phase);
const char *sl_turn_finish_now(sl_turn *t);
void sl_turn_set_time_factor(sl_turn *t, int factor);
void sl_turn_set_options(sl_turn *t, const sl_turn_options *opt);

/* Takes fuel per tank from the sim while no fuel op is moving fuel. */
void sl_turn_sync_fuel(sl_turn *t, const double *fuel_kg);

/* Advances by dt real seconds. */
void sl_turn_tick(sl_turn *t, double dt, const sl_phase *phase,
                  int sim_paused);

/* Effective limits for the current loadsheet. */
void sl_turn_limits(const sl_turn *t, sl_limits *out);
/* Weights of the current (target = 0) or target (target = 1) load. */
void sl_turn_weights(const sl_turn *t, int target, sl_weights *out);
/* SL_LIMIT_* bits exceeded by the target load. */
int sl_turn_target_exceeded(const sl_turn *t);

/* Warning text for an op (e.g. seat belt signs while fuelling), or NULL.
 * The op continues; this is information for the crew. */
const char *sl_turn_op_warning(const sl_turn *t, sl_op_kind kind);

/* 1 while the engine is paused by the user. */
int sl_turn_paused(const sl_turn *t);

const char *sl_state_name(sl_state state);

/*
 * The aircraft's load was changed outside smartLoad (docs/SPEC.md, 7.7):
 * running operations pause, the new load becomes the current load.
 * delta_kg (payload + fuel difference) is only for the message.
 */
void sl_turn_external_change(sl_turn *t, const sl_load *load,
                             double delta_kg);

/* Door state for the next ticks (only the door fields of in are used). */
void sl_turn_set_doors(sl_turn *t, const sl_engine_inputs *in);

#endif /* SL_TURN_H */
