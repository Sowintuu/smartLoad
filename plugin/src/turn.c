/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "turn.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Ground speed above which the aircraft counts as moving. */
#define MOVING_MS (1.0 * SL_KT_TO_MS)
/* Ground speed below which the aircraft counts as stopped. */
#define STOPPED_MS (0.5 * SL_KT_TO_MS)

const char *sl_state_name(sl_state state)
{
    switch (state) {
    case SL_STATE_IDLE:
        return "IDLE";
    case SL_STATE_PLANNED:
        return "PLANNED";
    case SL_STATE_LOADING:
        return "LOADING";
    case SL_STATE_PAUSED:
        return "PAUSED";
    case SL_STATE_LOADED:
        return "LOADED";
    case SL_STATE_DEPARTED:
        return "DEPARTED";
    case SL_STATE_ARRIVED:
        return "ARRIVED";
    case SL_STATE_UNLOADING:
        return "UNLOADING";
    }
    return "?";
}

void sl_turn_default_options(sl_turn_options *opt)
{
    sl_engine_default_options(&opt->engine);
    opt->arrival_debounce_s = 10.0;
    opt->continue_when_paused = 0;
    opt->block_above_limits = 0;
}

static void emit(sl_turn *t, sl_log_level level, const char *code,
                 const char *fmt, ...) SL_PRINTF_LIKE(4, 5);

static void emit(sl_turn *t, sl_log_level level, const char *code,
                 const char *fmt, ...)
{
    char msg[256];
    va_list args;

    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    sl_log(level, "event %s: %s", code, msg);
    if (t->on_event != NULL) {
        t->on_event(t->user, level, code, msg);
    }
}

static void set_state(sl_turn *t, sl_state state)
{
    if (t->state != state) {
        SL_INFO("state %s -> %s", sl_state_name(t->state),
                sl_state_name(state));
        t->state = state;
    }
}

void sl_turn_init(sl_turn *t, const sl_layout *layout,
                  const sl_turn_options *opt, unsigned long long seed,
                  sl_event_cb on_event, void *user)
{
    memset(t, 0, sizeof(*t));
    t->opt = *opt;
    t->time_factor = 1;
    t->on_event = on_event;
    t->user = user;
    sl_engine_init(&t->engine, layout, &opt->engine, seed);
}

static int is_parked(const sl_phase *phase)
{
    return phase->on_ground && !phase->engines_running
           && phase->groundspeed_ms < MOVING_MS;
}

void sl_turn_reset(sl_turn *t, const sl_load *current, const sl_phase *phase)
{
    sl_engine_stop(&t->engine);
    sl_engine_set_current(&t->engine, current);
    sl_engine_set_target(&t->engine, current, t->engine.pax_weight_kg,
                         t->engine.bag_weight_kg);
    t->has_sheet = 0;
    t->sheet_pending = 0;
    t->arrival_timer = 0.0;
    memset(t->blocked, 0, sizeof(t->blocked));
    set_state(t, is_parked(phase) ? SL_STATE_IDLE : SL_STATE_DEPARTED);
}

/* The loadsheet for weights and limits, NULL if none. */
static const sl_loadsheet *active_sheet(const sl_turn *t)
{
    return t->has_sheet && !t->sheet_pending ? &t->sheet : NULL;
}

void sl_turn_limits(const sl_turn *t, sl_limits *out)
{
    sl_limits_effective(&t->engine.layout, active_sheet(t), out);
}

void sl_turn_weights(const sl_turn *t, int target, sl_weights *out)
{
    const sl_engine *e = &t->engine;

    sl_weights_compute(target ? &e->target : &e->current, &e->layout,
                       e->pax_weight_kg, e->bag_weight_kg, active_sheet(t),
                       out);
}

int sl_turn_target_exceeded(const sl_turn *t)
{
    sl_limits lim;
    sl_weights w;

    sl_turn_limits(t, &lim);
    sl_turn_weights(t, 1, &w);
    return sl_limits_exceeded(&w, sl_load_pax(&t->engine.target,
                                              &t->engine.layout),
                              &lim);
}

/* Applies the stored loadsheet as engine target. */
static void apply_sheet(sl_turn *t)
{
    sl_load target;
    int warnings = sl_load_distribute(&t->sheet, &t->engine.layout, &target);
    const sl_layout *l = &t->engine.layout;
    sl_limits lim;
    sl_weights w;
    int exceeded;

    t->sheet_pending = 0;
    sl_engine_set_target(&t->engine, &target, t->sheet.pax_weight_kg,
                         t->sheet.bag_weight_kg);

    if (warnings & SL_DIST_PAX_CLAMPED) {
        emit(t, SL_LOG_WARN, "LIMIT_SEATS",
             "Only %d seats, passengers reduced to %d", sl_layout_seats(l),
             sl_load_pax(&target, l));
    }
    if (warnings & SL_DIST_FUEL_CLAMPED) {
        emit(t, SL_LOG_WARN, "LIMIT_FUEL",
             "Tanks hold %.0f kg, fuel reduced", sl_layout_fuel_capacity(l));
    }
    if (warnings & SL_DIST_HOLD_OVERLOAD) {
        emit(t, SL_LOG_WARN, "LIMIT_HOLD", "A cargo hold is overloaded");
    }

    sl_turn_limits(t, &lim);
    sl_turn_weights(t, 1, &w);
    exceeded = sl_limits_exceeded(&w, sl_load_pax(&target, l), &lim);
    if (exceeded & SL_LIMIT_MZFW) {
        emit(t, SL_LOG_WARN, "LIMIT_MZFW",
             "ZFW %.0f kg is above MZFW %.0f kg", w.zfw, lim.mzfw_kg);
    }
    if (exceeded & SL_LIMIT_MTOW) {
        emit(t, SL_LOG_WARN, "LIMIT_MTOW",
             "TOW %.0f kg is above MTOW %.0f kg", w.tow, lim.mtow_kg);
    }
    if (exceeded & SL_LIMIT_MLW) {
        emit(t, SL_LOG_WARN, "LIMIT_MLW",
             "Landing weight %.0f kg is above MLW %.0f kg", w.law,
             lim.mlw_kg);
    }
    if ((exceeded & SL_LIMIT_SEATS) && !(warnings & SL_DIST_PAX_CLAMPED)) {
        emit(t, SL_LOG_WARN, "LIMIT_SEATS",
             "%d passengers, but only %d seats", sl_load_pax(&target, l),
             lim.seats);
    }
}

const char *sl_turn_set_loadsheet(sl_turn *t, const sl_loadsheet *sheet)
{
    t->sheet = *sheet;
    t->has_sheet = 1;
    switch (t->state) {
    case SL_STATE_DEPARTED:
    case SL_STATE_UNLOADING:
        /* Applied after arrival / unloading. */
        t->sheet_pending = 1;
        break;
    case SL_STATE_LOADING:
    case SL_STATE_PAUSED:
        apply_sheet(t);
        break;
    case SL_STATE_IDLE:
    case SL_STATE_PLANNED:
    case SL_STATE_LOADED:
    case SL_STATE_ARRIVED:
        apply_sheet(t);
        set_state(t, SL_STATE_PLANNED);
        break;
    }
    return NULL;
}

static void check_done(sl_turn *t)
{
    if (sl_engine_busy(&t->engine)) {
        return;
    }
    if (t->state == SL_STATE_LOADING) {
        sl_engine_stop(&t->engine);
        set_state(t, SL_STATE_LOADED);
        emit(t, SL_LOG_INFO, "LOADING_COMPLETE", "Loading complete");
    } else if (t->state == SL_STATE_UNLOADING) {
        sl_engine_stop(&t->engine);
        set_state(t, SL_STATE_IDLE);
        emit(t, SL_LOG_INFO, "UNLOADING_COMPLETE",
             "All passengers and cargo are off the aircraft");
        if (t->sheet_pending) {
            apply_sheet(t);
            set_state(t, SL_STATE_PLANNED);
        }
    }
}

const char *sl_turn_start(sl_turn *t, int mask, const sl_phase *phase)
{
    switch (t->state) {
    case SL_STATE_DEPARTED:
        return "aircraft_departed";
    case SL_STATE_UNLOADING:
        return "busy_unloading";
    case SL_STATE_LOADING:
        /* e.g. "start fuelling" while boarding runs */
        sl_engine_add(&t->engine, mask & SL_OPS_ALL);
        if (t->time_factor == 0) {
            sl_engine_finish(&t->engine);
        }
        check_done(t);
        return NULL;
    case SL_STATE_PAUSED:
        return sl_turn_resume(t);
    default:
        break;
    }
    if (!t->has_sheet) {
        return "no_loadsheet";
    }
    if (!phase->on_ground) {
        return "not_on_ground";
    }
    if (t->sheet_pending) {
        apply_sheet(t);
    }
    if (t->opt.block_above_limits && sl_turn_target_exceeded(t) != 0) {
        return "limit_exceeded";
    }
    if (t->sheet.has_seed) {
        sl_rng_seed(&t->engine.rng, t->sheet.seed);
    }
    sl_engine_start(&t->engine, mask & SL_OPS_ALL);
    set_state(t, SL_STATE_LOADING);
    emit(t, SL_LOG_INFO, "LOADING_STARTED", "Loading started");
    if (t->time_factor == 0) {
        sl_engine_finish(&t->engine);
    }
    check_done(t);
    return NULL;
}

const char *sl_turn_pause(sl_turn *t)
{
    if (t->state == SL_STATE_LOADING) {
        sl_engine_set_paused(&t->engine, 1);
        set_state(t, SL_STATE_PAUSED);
        return NULL;
    }
    if (t->state == SL_STATE_UNLOADING) {
        sl_engine_set_paused(&t->engine, 1);
        return NULL;
    }
    return t->state == SL_STATE_PAUSED ? NULL : "invalid_state";
}

const char *sl_turn_resume(sl_turn *t)
{
    if (t->state == SL_STATE_PAUSED) {
        sl_engine_set_paused(&t->engine, 0);
        set_state(t, SL_STATE_LOADING);
        return NULL;
    }
    if (t->state == SL_STATE_UNLOADING || t->state == SL_STATE_LOADING) {
        sl_engine_set_paused(&t->engine, 0);
        return NULL;
    }
    return "invalid_state";
}

const char *sl_turn_abort(sl_turn *t)
{
    switch (t->state) {
    case SL_STATE_LOADING:
    case SL_STATE_PAUSED:
        sl_engine_stop(&t->engine);
        set_state(t, SL_STATE_PLANNED);
        emit(t, SL_LOG_INFO, "LOADING_ABORTED", "Loading stopped");
        return NULL;
    case SL_STATE_UNLOADING:
        sl_engine_stop(&t->engine);
        set_state(t, SL_STATE_IDLE);
        emit(t, SL_LOG_INFO, "UNLOADING_ABORTED", "Unloading stopped");
        if (t->sheet_pending) {
            apply_sheet(t);
            set_state(t, SL_STATE_PLANNED);
        }
        return NULL;
    default:
        return "invalid_state";
    }
}

const char *sl_turn_deboard(sl_turn *t, const sl_phase *phase)
{
    sl_engine *e = &t->engine;
    sl_load target;

    if (t->state == SL_STATE_DEPARTED) {
        return "aircraft_departed";
    }
    if (t->state == SL_STATE_UNLOADING) {
        return NULL;
    }
    if (!phase->on_ground) {
        return "not_on_ground";
    }
    if (sl_load_payload(&e->current, &e->layout, 1.0, 1.0) <= 0.0) {
        return "nothing_to_unload";
    }
    sl_engine_stop(e);
    /* Payload off, fuel stays. */
    target = e->current;
    memset(target.pax, 0, sizeof(target.pax));
    memset(target.bags, 0, sizeof(target.bags));
    memset(target.cargo_kg, 0, sizeof(target.cargo_kg));
    sl_engine_set_target(e, &target, e->pax_weight_kg, e->bag_weight_kg);
    sl_engine_start(e, SL_OP_BIT(SL_OP_PAX) | SL_OP_BIT(SL_OP_CARGO));
    if (t->has_sheet
        && (t->state == SL_STATE_PLANNED || t->state == SL_STATE_LOADING
            || t->state == SL_STATE_PAUSED)) {
        /* The loadsheet is for the next flight: keep it for afterwards. */
        t->sheet_pending = 1;
    } else {
        /* The loadsheet of the flight that just ended. */
        t->has_sheet = 0;
        t->sheet_pending = 0;
    }
    set_state(t, SL_STATE_UNLOADING);
    emit(t, SL_LOG_INFO, "UNLOADING_STARTED", "Deboarding started");
    if (t->time_factor == 0) {
        sl_engine_finish(e);
    }
    check_done(t);
    return NULL;
}

const char *sl_turn_finish_now(sl_turn *t)
{
    if (t->state != SL_STATE_LOADING && t->state != SL_STATE_PAUSED
        && t->state != SL_STATE_UNLOADING) {
        return "invalid_state";
    }
    sl_engine_set_paused(&t->engine, 0);
    sl_engine_finish(&t->engine);
    if (t->state == SL_STATE_PAUSED) {
        set_state(t, SL_STATE_LOADING);
    }
    check_done(t);
    return NULL;
}

void sl_turn_set_time_factor(sl_turn *t, int factor)
{
    t->time_factor = factor;
}

void sl_turn_set_options(sl_turn *t, const sl_turn_options *opt)
{
    int doors = t->engine.opt.doors;

    t->opt = *opt;
    t->engine.opt = opt->engine;
    if (t->engine.opt.doors < 1) {
        t->engine.opt.doors = doors;
    }
}

void sl_turn_sync_fuel(sl_turn *t, const double *fuel_kg)
{
    sl_engine *e = &t->engine;
    sl_op_status s = e->ops[SL_OP_FUEL].status;
    int i;

    if (s == SL_OP_SETUP || s == SL_OP_RUNNING) {
        return;
    }
    for (i = 0; i < e->layout.n_tanks; i++) {
        e->current.fuel_kg[i] = fuel_kg[i];
    }
}

int sl_turn_paused(const sl_turn *t)
{
    return t->engine.paused;
}

static const char *const k_op_done_codes[SL_OP_COUNT][2] = {
    /* {unload, load} */
    {"DEBOARDING_COMPLETE", "BOARDING_COMPLETE"},
    {"CARGO_UNLOADED", "CARGO_LOADED"},
    {"DEFUELLING_COMPLETE", "FUELLING_COMPLETE"},
};

static const char *const k_op_done_text[SL_OP_COUNT][2] = {
    {"All passengers have left the aircraft", "Boarding complete"},
    {"Cargo unloaded", "Cargo and bags loaded"},
    {"Defuelling complete", "Fuelling complete"},
};

static void report_ops(sl_turn *t, int done)
{
    int k;

    for (k = 0; k < SL_OP_COUNT; k++) {
        const sl_op *op = &t->engine.ops[k];
        if (done & SL_OP_BIT(k)) {
            int load = op->direction >= 0;
            emit(t, SL_LOG_INFO, k_op_done_codes[k][load], "%s",
                 k_op_done_text[k][load]);
        }
        if (op->blocked != t->blocked[k]) {
            if (op->blocked != NULL && op->status != SL_OP_IDLE
                && op->status != SL_OP_DONE) {
                emit(t, SL_LOG_WARN, "OP_BLOCKED", "%s paused: %s",
                     sl_op_kind_name((sl_op_kind)k), op->blocked);
            }
            t->blocked[k] = op->blocked;
        }
    }
}

static void update_phase(sl_turn *t, double dt, const sl_phase *phase)
{
    int stopped = phase->on_ground && phase->groundspeed_ms < STOPPED_MS;

    switch (t->state) {
    case SL_STATE_IDLE:
    case SL_STATE_PLANNED:
    case SL_STATE_LOADED:
    case SL_STATE_ARRIVED:
        if (!is_parked(phase)) {
            t->arrival_timer = 0.0;
            set_state(t, SL_STATE_DEPARTED);
            emit(t, SL_LOG_INFO, "DEPARTED", "Aircraft departed");
        }
        break;
    case SL_STATE_DEPARTED:
        if (stopped && phase->parking_brake && !phase->engines_running
            && !phase->beacon && !t->hold_arrival) {
            t->arrival_timer += dt;
            if (t->arrival_timer >= t->opt.arrival_debounce_s) {
                t->arrival_timer = 0.0;
                set_state(t, SL_STATE_ARRIVED);
                emit(t, SL_LOG_INFO, "ARRIVED", "Aircraft arrived");
                if (t->sheet_pending) {
                    apply_sheet(t);
                    set_state(t, SL_STATE_PLANNED);
                }
            }
        } else {
            t->arrival_timer = 0.0;
        }
        break;
    default:
        break;
    }
}

void sl_turn_external_change(sl_turn *t, const sl_load *load,
                             double delta_kg)
{
    int running = sl_engine_busy(&t->engine) && !t->engine.paused;

    sl_engine_set_current(&t->engine, load);
    t->engine.load_changed = 0; /* it is the aircraft's own load */
    if (running) {
        sl_turn_pause(t);
        emit(t, SL_LOG_WARN, "EXTERNAL_CHANGE",
             "Load changed outside smartLoad (%+.0f kg): loading paused, "
             "new load taken over",
             delta_kg);
    } else {
        emit(t, SL_LOG_INFO, "EXTERNAL_CHANGE",
             "Load changed outside smartLoad (%+.0f kg): taken over",
             delta_kg);
    }
}

void sl_turn_set_doors(sl_turn *t, const sl_engine_inputs *in)
{
    t->doors.pax_door_factor = in->pax_door_factor;
    t->doors.pax_doors_closed = in->pax_doors_closed;
    t->doors.cargo_doors_closed = in->cargo_doors_closed;
    t->doors.pax_wait_jetway = in->pax_wait_jetway;
}

const char *sl_turn_op_warning(const sl_turn *t, sl_op_kind kind)
{
    return kind == SL_OP_FUEL && t->fuel_belt_warning ? "seat belt signs on"
                                                       : NULL;
}

/*
 * Fuelling with passengers on board needs the seat belt signs off, so
 * passengers can leave quickly. Warn only; fuelling continues.
 */
static void check_fuel_belts(sl_turn *t, const sl_phase *phase)
{
    const sl_op *fuel = &t->engine.ops[SL_OP_FUEL];
    int fuelling = fuel->status == SL_OP_SETUP
                   || fuel->status == SL_OP_RUNNING;
    int warn = fuelling && phase->seat_belts == 1
               && sl_load_pax(&t->engine.current, &t->engine.layout) > 0;

    if (warn && !t->fuel_belt_warning) {
        emit(t, SL_LOG_WARN, "FUEL_SEAT_BELTS",
             "Fuelling with passengers on board: switch the seat belt "
             "signs off");
    }
    t->fuel_belt_warning = warn;
}

void sl_turn_tick(sl_turn *t, double dt, const sl_phase *phase,
                  int sim_paused)
{
    sl_engine_inputs in;
    int done;

    if (!sim_paused) {
        update_phase(t, dt, phase);
    }

    in = t->doors;
    in.moving = !phase->on_ground || phase->groundspeed_ms > MOVING_MS;
    in.engines_running = phase->engines_running;
    if (sim_paused && !t->opt.continue_when_paused) {
        dt = 0.0;
    }
    if (t->time_factor == 0) {
        sl_engine_step(&t->engine, 0.0, &in); /* updates blocked ops */
        done = dt > 0.0 ? sl_engine_finish(&t->engine) : 0;
    } else {
        done = sl_engine_step(&t->engine, dt * t->time_factor, &in);
    }
    report_ops(t, done);
    check_fuel_belts(t, phase);
    check_done(t);
}
