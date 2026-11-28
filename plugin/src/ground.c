/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ground.h"

#include <string.h>

/* Ground crew delays in seconds (min, max). */
#define CHOCKS_ARRIVAL_S 10.0, 30.0
#define GPU_ARRIVAL_S 20.0, 60.0
#define CHOCKS_REMOVE_S 10.0, 30.0
#define GPU_REMOVE_S 5.0, 15.0
#define BEACON_REMOVE_S 5.0, 15.0
/* Jetway operator arrives after engine shutdown; retracts once the doors
 * are closed and the paperwork is done. */
#define JETWAY_ARRIVAL_S 30.0, 90.0
#define JETWAY_REMOVE_S 60.0, 120.0

static const char *const k_on_code[SL_GROUND_COUNT] = {
    "CHOCKS_ON", "GPU_CONNECTED", "JETWAY_DOCK"};
static const char *const k_off_code[SL_GROUND_COUNT] = {
    "CHOCKS_OFF", "GPU_DISCONNECTED", "JETWAY_UNDOCK"};
static const char *const k_on_text[SL_GROUND_COUNT] = {
    "Chocks placed", "GPU connected", "Jetway docking"};
static const char *const k_off_text[SL_GROUND_COUNT] = {
    "Chocks removed", "GPU disconnected", "Jetway retracting"};

const char *sl_ground_kind_name(sl_ground_kind kind)
{
    static const char *const names[SL_GROUND_COUNT] = {"chocks", "gpu",
                                                       "jetway"};

    return kind < SL_GROUND_COUNT ? names[kind] : "";
}

void sl_ground_default_options(sl_ground_options *opt)
{
    opt->arrival_chocks = 1;
    opt->arrival_gpu = 1;
    opt->auto_deboard = 1;
    opt->deboard_delay_s = 60.0;
    opt->departure_gpu = 1;
    opt->departure_chocks = 1;
    opt->remove_on_beacon = 1;
    opt->session_start = 1;
    opt->loaded_chocks = 1;
    opt->arrival_jetway = 1;
    opt->departure_jetway = 1;
    opt->pushback = 1;
    opt->pushback_planner = 0;
}

void sl_ground_init(sl_ground *g, const sl_ground_options *opt,
                    unsigned long long seed, sl_event_cb on_event,
                    void *user)
{
    int k;

    memset(g, 0, sizeof(*g));
    g->opt = *opt;
    g->on_event = on_event;
    g->user = user;
    g->deboard_timer = -1.0;
    g->last_ext_pwr = -1;
    for (k = 0; k < SL_GROUND_COUNT; k++) {
        g->items[k].pending = -1;
    }
    sl_rng_seed(&g->rng, seed);
}

static void emit(sl_ground *g, sl_log_level level, const char *code,
                 const char *message)
{
    sl_log(level, "event %s: %s", code, message);
    if (g->on_event != NULL) {
        g->on_event(g->user, level, code, message);
    }
}

static void apply(sl_ground *g, sl_ground_kind kind, int on)
{
    sl_ground_item *item = &g->items[kind];

    item->pending = -1;
    item->timer = 0.0;
    if (kind == SL_GROUND_CHOCKS) {
        g->chocks_wait_brake = 0;
        if (on && g->no_chocks) {
            return;
        }
    }
    if (item->on == on) {
        return;
    }
    item->on = on;
    g->changed = 1;
    emit(g, SL_LOG_INFO, on ? k_on_code[kind] : k_off_code[kind],
         on ? k_on_text[kind] : k_off_text[kind]);
}

/* Plans an action after a random delay; an earlier plan for it wins. */
static void schedule(sl_ground *g, sl_ground_kind kind, int on, double lo,
                     double hi)
{
    sl_ground_item *item = &g->items[kind];
    double delay = sl_rng_range(&g->rng, lo, hi);

    if (kind == SL_GROUND_CHOCKS && on && g->no_chocks) {
        return;
    }
    if (item->pending == on && item->timer <= delay) {
        return;
    }
    if (item->pending < 0 && item->on == on) {
        return;
    }
    item->pending = on;
    item->timer = delay;
}

void sl_ground_reset(sl_ground *g, sl_state state, const sl_phase *phase)
{
    int k;

    for (k = 0; k < SL_GROUND_COUNT; k++) {
        g->items[k].on = 0;
        g->items[k].pending = -1;
        g->items[k].timer = 0.0;
    }
    g->ready = 0;
    g->deboard_timer = -1.0;
    g->last_state = state;
    g->last_brake = phase->parking_brake;
    g->last_beacon = phase->beacon;
    g->last_ext_pwr = -1;
    g->chocks_wait_brake = 0;
    g->release_brake = 0;
    g->jetway_rule_done = 0;
    g->deboard_wait_jetway = 0;
    g->changed = 1;
    if (state == SL_STATE_IDLE && g->opt.session_start) {
        g->items[SL_GROUND_CHOCKS].on = 1;
        g->items[SL_GROUND_GPU].on = 1;
        g->items[SL_GROUND_JETWAY].on = g->has_jetway;
        /* As after loading: the aircraft rests on the chocks. */
        g->release_brake = phase->on_ground;
        g->release_state = state;
        SL_INFO("ground: chocks, GPU%s in place at session start",
                g->has_jetway ? " and jetway" : "");
    }
}

void sl_ground_set(sl_ground *g, sl_ground_kind kind, int on)
{
    if (kind == SL_GROUND_JETWAY) {
        /* Manual control wins until the next phase change (8.4). */
        g->jetway_rule_done = 1;
    }
    apply(g, kind, on != 0);
}

void sl_ground_force(sl_ground *g, sl_ground_kind kind, int on)
{
    sl_ground_item *item = &g->items[kind];

    item->pending = -1;
    item->timer = 0.0;
    if (item->on != (on != 0)) {
        item->on = on != 0;
        g->changed = 1;
    }
}

void sl_ground_ready(sl_ground *g)
{
    if (!g->ready) {
        g->ready = 1;
        emit(g, SL_LOG_INFO, "READY_FOR_DEPARTURE",
             "Ready for departure: ground crew watches parking brake, "
             "EXT PWR and beacon");
    }
}

int sl_ground_departure_armed(const sl_ground *g, sl_state state)
{
    return state == SL_STATE_LOADED
           || (g->ready && state != SL_STATE_DEPARTED
               && state != SL_STATE_UNLOADING);
}

static int any_on(const sl_ground *g)
{
    int k;

    for (k = 0; k < SL_GROUND_COUNT; k++) {
        if (g->items[k].on || g->items[k].pending == 1) {
            return 1;
        }
    }
    return 0;
}

static void on_state_change(sl_ground *g, sl_state from, sl_state to)
{
    int k;

    g->jetway_rule_done = 0;
    if (to == SL_STATE_DEPARTED) {
        /* Nobody drives off with chocks, a GPU cable or a jetway
         * attached. */
        if (any_on(g)) {
            emit(g, SL_LOG_WARN, "GROUND_REMOVED",
                 "Aircraft departed: ground crew removed chocks, GPU and "
                 "jetway");
        }
        for (k = 0; k < SL_GROUND_COUNT; k++) {
            apply(g, (sl_ground_kind)k, 0);
        }
        g->ready = 0;
        g->deboard_timer = -1.0;
        g->deboard_wait_jetway = 0;
        return;
    }
    if (to == SL_STATE_LOADED && g->opt.loaded_chocks) {
        /* Airbus procedure: once loaded the aircraft rests on the chocks
         * and the parking brake is released (brakes cool, no stress). */
        schedule(g, SL_GROUND_CHOCKS, 1, CHOCKS_ARRIVAL_S);
        g->release_brake = 1;
        g->release_state = SL_STATE_LOADED;
        return;
    }
    if (from == SL_STATE_DEPARTED) {
        /* Arrival (the turnaround may already be PLANNED). */
        double chocks_at = 0.0;
        g->ready = 0;
        if (g->opt.arrival_chocks) {
            schedule(g, SL_GROUND_CHOCKS, 1, CHOCKS_ARRIVAL_S);
            chocks_at = g->items[SL_GROUND_CHOCKS].timer;
        }
        if (g->opt.arrival_gpu) {
            schedule(g, SL_GROUND_GPU, 1, GPU_ARRIVAL_S);
            g->items[SL_GROUND_GPU].timer += chocks_at;
        }
        if (g->opt.arrival_jetway && g->has_jetway) {
            /* Docks once the engines are off and the beacon is off (the
             * arrival rule), independent of the chocks. */
            schedule(g, SL_GROUND_JETWAY, 1, JETWAY_ARRIVAL_S);
        }
        g->deboard_timer = g->opt.auto_deboard ? g->opt.deboard_delay_s
                                               : -1.0;
    }
}

int sl_ground_step(sl_ground *g, double dt, const sl_ground_inputs *in)
{
    const sl_phase *ph = &in->phase;
    int jetway_was_on = g->items[SL_GROUND_JETWAY].on;
    int result = 0;
    int k;

    if (in->state != g->last_state) {
        on_state_change(g, g->last_state, in->state);
        g->last_state = in->state;
    }

    if (sl_ground_departure_armed(g, in->state)) {
        if (g->opt.departure_chocks && ph->parking_brake && !g->last_brake) {
            schedule(g, SL_GROUND_CHOCKS, 0, CHOCKS_REMOVE_S);
        }
        if (g->opt.departure_gpu && in->ext_pwr == 0
            && g->last_ext_pwr == 1) {
            schedule(g, SL_GROUND_GPU, 0, GPU_REMOVE_S);
        }
        if (g->opt.departure_jetway && !g->jetway_rule_done
            && in->pax_doors_closed && g->items[SL_GROUND_JETWAY].on
            && g->items[SL_GROUND_JETWAY].pending < 0) {
            /* Boarding complete, doors closed: the jetway leaves before
             * the beacon goes on. */
            schedule(g, SL_GROUND_JETWAY, 0, JETWAY_REMOVE_S);
            g->jetway_rule_done = 1;
        }
    }
    if (g->opt.remove_on_beacon && ph->beacon && !g->last_beacon
        && in->state != SL_STATE_DEPARTED) {
        for (k = 0; k < SL_GROUND_COUNT; k++) {
            schedule(g, (sl_ground_kind)k, 0, BEACON_REMOVE_S);
        }
    }
    g->last_brake = ph->parking_brake;
    g->last_beacon = ph->beacon;
    g->last_ext_pwr = in->ext_pwr;

    for (k = 0; k < SL_GROUND_COUNT; k++) {
        sl_ground_item *item = &g->items[k];
        if (item->pending < 0) {
            continue;
        }
        item->timer -= dt < 0.0 ? item->timer : dt;
        if (item->timer > 0.0) {
            continue;
        }
        if (k == SL_GROUND_CHOCKS && item->pending == 0 && ph->on_ground
            && !ph->brake_holds) {
            /* Without chocks the aircraft would roll (e.g. cold & dark
             * with an empty brake accumulator). */
            item->timer = 0.0;
            if (!g->chocks_wait_brake) {
                g->chocks_wait_brake = 1;
                emit(g, SL_LOG_WARN, "CHOCKS_WAIT_BRAKE",
                     "Chocks stay until the parking brake holds "
                     "(set it, check brake pressure)");
            }
            continue;
        }
        apply(g, (sl_ground_kind)k, item->pending);
    }

    if (g->release_brake) {
        const sl_ground_item *chocks = &g->items[SL_GROUND_CHOCKS];
        if (in->state != g->release_state || chocks->pending == 0
            || !ph->on_ground) {
            g->release_brake = 0;
        } else if (chocks->on && chocks->pending < 0) {
            g->release_brake = 0;
            if (ph->parking_brake) {
                result |= SL_GROUND_RELEASE_BRAKE;
                emit(g, SL_LOG_INFO, "BRAKE_RELEASED",
                     "Chocks in place, parking brake released");
            }
        }
    }

    g->deboard_wait_jetway = 0;
    if (g->deboard_timer >= 0.0) {
        const sl_ground_item *jw = &g->items[SL_GROUND_JETWAY];
        if ((in->state != SL_STATE_ARRIVED && in->state != SL_STATE_PLANNED)
            || !in->has_payload) {
            g->deboard_timer = -1.0;
        } else {
            g->deboard_timer -= dt < 0.0 ? g->deboard_timer : dt;
            if (g->deboard_timer > 0.0) {
                /* still waiting */
            } else if (jw->pending == 1
                       || (jw->on && (in->jetway_moving || !jetway_was_on))) {
                /* (called in this step: the sim moves it from now on) */
                /* The cabin crew opens the door once the jetway is
                 * docked; a jetway that cannot dock ends the wait. */
                g->deboard_timer = 0.0;
                g->deboard_wait_jetway = 1;
            } else {
                g->deboard_timer = -1.0;
                result |= SL_GROUND_DEBOARD_NOW;
            }
        }
    }
    return result;
}
