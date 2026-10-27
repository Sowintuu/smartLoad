/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Ground services: chocks, GPU and automatic deboarding
 * (docs/SPEC.md, section 8). Pure logic; the caller writes the result to the
 * aircraft through the adapter.
 */
#ifndef SL_GROUND_H
#define SL_GROUND_H

#include "phase.h"
#include "rng.h"
#include "turn.h"

typedef struct sl_ground_options {
    int arrival_chocks;
    int arrival_gpu;
    int auto_deboard;
    double deboard_delay_s;
    int departure_gpu;     /* GPU off when EXT PWR is switched off */
    int departure_chocks;  /* chocks off when the parking brake is set */
    int remove_on_beacon;  /* chocks and GPU off when the beacon goes on */
    int session_start;     /* chocks and GPU on when starting at a gate */
    int loaded_chocks;     /* loading complete: chocks on, brake released */
} sl_ground_options;

typedef enum sl_ground_kind {
    SL_GROUND_CHOCKS = 0,
    SL_GROUND_GPU,
    SL_GROUND_COUNT
} sl_ground_kind;

typedef struct sl_ground_item {
    int on;
    int pending;   /* -1 nothing, 0 remove, 1 place */
    double timer;  /* s until the pending action */
} sl_ground_item;

typedef struct sl_ground {
    sl_ground_options opt;
    sl_ground_item items[SL_GROUND_COUNT];
    int ready;              /* "ready for departure" pressed */
    double deboard_timer;   /* s until auto-deboarding, < 0 = not armed */
    sl_state last_state;
    int last_brake;
    int last_beacon;
    int last_ext_pwr;       /* -1 unknown */
    int chocks_wait_brake;  /* chocks removal waits for the parking brake */
    int release_brake;      /* release the parking brake once chocked */
    int changed;            /* items changed; caller writes, then clears */
    sl_rng rng;
    sl_event_cb on_event;
    void *user;
} sl_ground;

typedef struct sl_ground_inputs {
    sl_state state;      /* turnaround state after this tick */
    sl_phase phase;
    int ext_pwr;         /* aircraft EXT PWR switch: -1 unknown, 0, 1 */
    int has_payload;     /* something to deboard */
} sl_ground_inputs;

/* Result bits of sl_ground_step(). */
#define SL_GROUND_DEBOARD_NOW 1
/* Chocks are in place after loading: release the parking brake. */
#define SL_GROUND_RELEASE_BRAKE 2

void sl_ground_default_options(sl_ground_options *opt);

void sl_ground_init(sl_ground *g, const sl_ground_options *opt,
                    unsigned long long seed, sl_event_cb on_event,
                    void *user);

/*
 * New aircraft or session: everything removed; parked at a gate (IDLE) with
 * session_start: chocks and GPU placed at once.
 */
void sl_ground_reset(sl_ground *g, sl_state state, const sl_phase *phase);

/* Manual change, applied at once; cancels a pending automatic action. */
void sl_ground_set(sl_ground *g, sl_ground_kind kind, int on);

/* Enables the departure rules before loading is complete. */
void sl_ground_ready(sl_ground *g);

/* 1 if the departure rules are active in this state. */
int sl_ground_departure_armed(const sl_ground *g, sl_state state);

/*
 * Advances by dt simulated seconds (dt < 0: do pending actions at once).
 * Returns SL_GROUND_* bits.
 */
int sl_ground_step(sl_ground *g, double dt, const sl_ground_inputs *in);

const char *sl_ground_kind_name(sl_ground_kind kind);

#endif /* SL_GROUND_H */
