/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Time-based loading engine: moves the current load towards the target load
 * with realistic rates (docs/SPEC.md, section 7). Pure logic, no sim access.
 * All times are simulated seconds (already multiplied by the time factor).
 */
#ifndef SL_ENGINE_H
#define SL_ENGINE_H

#include "load.h"
#include "rng.h"

typedef enum sl_op_kind {
    SL_OP_PAX = 0,  /* boarding / deboarding */
    SL_OP_CARGO,    /* bags and freight */
    SL_OP_FUEL,     /* fuelling / defuelling */
    SL_OP_COUNT
} sl_op_kind;

#define SL_OP_BIT(kind) (1 << (kind))
#define SL_OPS_ALL ((1 << SL_OP_COUNT) - 1)

typedef enum sl_op_status {
    SL_OP_IDLE = 0,  /* not requested */
    SL_OP_WAITING,   /* requested, waiting for its turn */
    SL_OP_SETUP,     /* crew or vehicle getting ready */
    SL_OP_RUNNING,
    SL_OP_DONE
} sl_op_status;

typedef struct sl_engine_options {
    int parallel;               /* start everything at once */
    int fuel_with_pax;          /* boarding may start before fuel is done */
    int unload_parallel;        /* holds unloaded while pax deboard */
    double boarding_delay_s;    /* latest boarding start after "start" */
    int doors;                  /* passenger doors in use */
    double board_rate_min;      /* pax/min per door */
    double board_rate_max;
    double deboard_rate_min;
    double deboard_rate_max;
    double fuel_rate_kg_min;
    double freight_rate_kg_min;
    double bag_rate_min;        /* bags per minute */
    double pax_setup_s;
    double cargo_setup_s;
    double fuel_setup_s;
    int block_fuel_engines;     /* no fuelling while engines run */
    int fuel_overfill;          /* end slightly above the ordered fuel */
} sl_engine_options;

typedef struct sl_op {
    sl_op_status status;
    int direction;             /* +1 load, -1 unload, 0 nothing to do */
    double setup_left;         /* s */
    double rate;               /* drawn base rate for this run */
    double next_event;         /* s until the next pax / bag */
    double run_time;           /* s in RUNNING (fuel ramp-up) */
    double initial_remaining;  /* for progress */
    const char *blocked;       /* reason, NULL if not blocked */
} sl_op;

typedef struct sl_engine_inputs {
    int moving;
    int engines_running;
    /* Doors (docs/SPEC.md, 7.2): boarding speed of the open pax doors in
     * use, in default doors (0 = keep the last value); 1 = all doors of
     * the operation known to be closed. */
    double pax_door_factor;
    int pax_doors_closed;
    int cargo_doors_closed;
    /* The jetway is moving (docking / retracting, docs/SPEC.md, 8.7):
     * passengers wait. */
    int pax_wait_jetway;
} sl_engine_inputs;

typedef struct sl_engine {
    sl_layout layout;
    sl_engine_options opt;
    sl_load current;
    sl_load target;
    double pax_weight_kg;
    double bag_weight_kg;
    sl_op ops[SL_OP_COUNT];
    int active;           /* between start and stop */
    int paused;
    int load_changed;     /* set when current changed; caller clears */
    double run_time;      /* s since start, without pauses */
    double door_factor;   /* boarding speed in default doors */
    double fuel_extra;    /* overfill of this fuelling, kg */
    /* Bags: share checked in before boarding, delay of the late bags after
     * the last passenger, time boarding ended (< 0: not yet). */
    double bags_checked_in;
    double late_bags_delay;
    double pax_done_at;
    double fuel_goal[SL_MAX_TANKS]; /* target fuel + overfill per tank */
    double freight_noise; /* rate factor, renewed every minute */
    double noise_left;
    sl_rng rng;
} sl_engine;

void sl_engine_default_options(sl_engine_options *opt);

void sl_engine_init(sl_engine *e, const sl_layout *layout,
                    const sl_engine_options *opt, unsigned long long seed);

/* Replaces the current load (e.g. synced from the sim). */
void sl_engine_set_current(sl_engine *e, const sl_load *current);

/*
 * Sets the target. Running ops adapt; finished ops of an active engine
 * restart if their part of the target changed.
 */
void sl_engine_set_target(sl_engine *e, const sl_load *target,
                          double pax_weight_kg, double bag_weight_kg);

/* Starts the ops in mask (SL_OP_BIT), others become idle. */
void sl_engine_start(sl_engine *e, int mask);
/* Starts operations (mask) that have not run yet while others run. */
void sl_engine_add(sl_engine *e, int mask);

/* Stops everything, keeping the current load. */
void sl_engine_stop(sl_engine *e);
void sl_engine_set_paused(sl_engine *e, int paused);

/* Advances by dt. Returns the mask of ops that finished in this step. */
int sl_engine_step(sl_engine *e, double dt, const sl_engine_inputs *in);

/*
 * Completes all requested, not blocked ops at once. Returns the mask of
 * finished ops.
 */
int sl_engine_finish(sl_engine *e);

/* 1 if any op is waiting, in setup or running. */
int sl_engine_busy(const sl_engine *e);

/*
 * Overfill for an uplift: random between 20 % and 100 % of
 * 0.5 % of the uplift + 20 kg, at most 250 kg.
 */
double sl_engine_overfill_max(double uplift_kg);

/* Remaining amount of an op: pax, kg (cargo incl. bags) or kg fuel. */
double sl_engine_remaining(const sl_engine *e, sl_op_kind kind);
/* 0..1 */
double sl_engine_progress(const sl_engine *e, sl_op_kind kind);
/* Estimated simulated seconds until the op is done, -1 if not active. */
double sl_engine_eta(const sl_engine *e, sl_op_kind kind);

const char *sl_op_kind_name(sl_op_kind kind);
const char *sl_op_status_name(sl_op_status status);

#endif /* SL_ENGINE_H */
