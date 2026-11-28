/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "pushback.h"

#include <stdio.h>
#include <string.h>

/* bp/anim/lift is 1 with the nose wheel lifted. */
#define LIFT_UP 0.99f

const char *sl_pb_status_name(sl_pb_status status)
{
    static const char *const names[SL_PB_STATUS_COUNT] = {
        "unavailable", "off", "not_requested", "waiting", "driving_up",
        "waiting_brake", "connecting", "waiting_route", "connected",
        "pushing", "stopped",
        "disconnecting", "disconnected", "released", "failed"};

    return status < SL_PB_STATUS_COUNT ? names[status] : "";
}

const char *sl_pb_wait_name(int index)
{
    static const char *const names[SL_PB_WAIT_COUNT] = {
        "loading", "chocks", "gpu", "jetway", "stopped", "parking_brake"};

    return index >= 0 && index < SL_PB_WAIT_COUNT ? names[index] : "";
}

static void emit(sl_pushback *pb, sl_log_level level, const char *code,
                 const char *message)
{
    sl_log(level, "event %s: %s", code, message);
    if (pb->on_event != NULL) {
        pb->on_event(pb->user, level, code, message);
    }
}

void sl_pushback_init(sl_pushback *pb, const sl_sim_io *sim,
                      sl_event_cb on_event, void *user)
{
    memset(pb, 0, sizeof(*pb));
    pb->requested = 1;
    pb->sim = sim;
    pb->on_event = on_event;
    pb->user = user;
    sl_pushback_detect(pb);
}

static sl_dataref find(const sl_pushback *pb, const char *name)
{
    return pb->sim->find != NULL ? pb->sim->find(pb->sim->ctx, name) : NULL;
}

static sl_simcmd find_cmd(const sl_pushback *pb, const char *name)
{
    return pb->sim->find_command != NULL
               ? pb->sim->find_command(pb->sim->ctx, name)
               : NULL;
}

static void run(const sl_pushback *pb, sl_simcmd cmd)
{
    if (cmd != NULL && pb->sim->command_once != NULL) {
        pb->sim->command_once(pb->sim->ctx, cmd);
    }
}

void sl_pushback_detect(sl_pushback *pb)
{
    int was = pb->available;
    int enabled = pb->sim->plugin_enabled != NULL
                  && pb->sim->plugin_enabled(pb->sim->ctx, SL_BP_SIGNATURE);

    pb->detect_in = SL_BP_DETECT_S;
    pb->cmd_start = enabled ? find_cmd(pb, "BetterPushback/start") : NULL;
    pb->cmd_stop = enabled ? find_cmd(pb, "BetterPushback/stop") : NULL;
    pb->cmd_connect = enabled ? find_cmd(pb, "BetterPushback/connect_first")
                              : NULL;
    pb->cmd_disco = enabled ? find_cmd(pb, "BetterPushback/disconnect")
                            : NULL;
    pb->started_ref = enabled ? find(pb, "bp/started") : NULL;
    pb->connected_ref = enabled ? find(pb, "bp/connected") : NULL;
    pb->complete_ref = enabled ? find(pb, "bp/op_complete") : NULL;
    pb->plan_ref = enabled ? find(pb, "bp/plan_complete") : NULL;
    /* Created by BP together with its first tug, i.e. maybe later. */
    pb->lift_ref = enabled ? find(pb, "bp/anim/lift") : NULL;
    pb->clear_ref = enabled ? find(pb, "bp/anim/clear_signal") : NULL;
    /* connect_first and bp/plan_complete: the late plan (8.8.4). */
    pb->available = pb->cmd_start != NULL && pb->cmd_connect != NULL
                    && pb->started_ref != NULL && pb->connected_ref != NULL
                    && pb->plan_ref != NULL;
    if (pb->available != was) {
        SL_INFO("pushback: Better Pushback %s",
                pb->available ? "found" : "not available");
    }
    if (!pb->available) {
        pb->called = 0;
        pb->active = 0;
    }
}

static int get_i(const sl_pushback *pb, sl_dataref ref)
{
    return ref != NULL ? pb->sim->get_i(pb->sim->ctx, ref) : 0;
}

static float get_f(const sl_pushback *pb, sl_dataref ref)
{
    return ref != NULL ? pb->sim->get_f(pb->sim->ctx, ref) : 0.0f;
}

/* Status while Better Pushback runs (bp/started = 1). */
static sl_pb_status running_status(sl_pushback *pb, const sl_pb_inputs *in)
{
    int connected = get_i(pb, pb->connected_ref) != 0;
    int complete = get_i(pb, pb->complete_ref) != 0;
    float clear = get_f(pb, pb->clear_ref);
    /* Without the animation dataref connecting cannot be told apart. */
    int lifted = pb->lift_ref == NULL || get_f(pb, pb->lift_ref) >= LIFT_UP;
    /* Only set in the late plan, i.e. for the truck called by smartLoad;
     * a pushback started in BP has its route already. */
    int route = !pb->own || get_i(pb, pb->plan_ref) != 0;

    pb->planned = pb->own && route;

    if (clear != 0.0f) {
        pb->released = 1;
        pb->clear_side = clear > 0.0f ? 1 : -1;
        return SL_PB_RELEASED;
    }
    if (!connected) {
        if (complete) {
            return SL_PB_DISCONNECTED;
        }
        return in->parking_brake ? SL_PB_DRIVING_UP : SL_PB_WAITING_BRAKE;
    }
    if (complete) {
        return in->parking_brake ? SL_PB_DISCONNECTING : SL_PB_STOPPED;
    }
    if (!lifted) {
        return SL_PB_CONNECTING;
    }
    if (!route) {
        /* BP holds here whatever the parking brake does. */
        return SL_PB_WAITING_ROUTE;
    }
    return in->parking_brake ? SL_PB_CONNECTED : SL_PB_PUSHING;
}

static void report(sl_pushback *pb, sl_pb_status from, sl_pb_status to)
{
    char text[96];

    if (from == to) {
        return;
    }
    switch (to) {
    case SL_PB_DRIVING_UP:
        if (from < SL_PB_DRIVING_UP || from == SL_PB_FAILED
            || from == SL_PB_RELEASED) {
            emit(pb, SL_LOG_INFO, "PUSHBACK_DRIVING_UP",
                 pb->own ? "Pushback truck called"
                         : "Pushback truck driving up");
        }
        break;
    case SL_PB_WAITING_ROUTE:
        if (from < SL_PB_WAITING_ROUTE) {
            emit(pb, SL_LOG_INFO, "PUSHBACK_WAITING_ROUTE",
                 "Truck connected: Plan pushback once cleared by ATC");
        }
        break;
    case SL_PB_CONNECTED:
        if (from == SL_PB_CONNECTING || from == SL_PB_WAITING_ROUTE) {
            emit(pb, SL_LOG_INFO, "PUSHBACK_CONNECTED",
                 from == SL_PB_WAITING_ROUTE
                     ? "Route set: release the parking brake to start the "
                       "pushback"
                     : "Truck connected: release the parking brake to "
                       "start the pushback");
        }
        break;
    case SL_PB_PUSHING:
        if (from == SL_PB_CONNECTED || from == SL_PB_CONNECTING
            || from == SL_PB_WAITING_ROUTE) {
            emit(pb, SL_LOG_INFO, "PUSHBACK_STARTED", "Pushback in progress");
        }
        break;
    case SL_PB_STOPPED:
        emit(pb, SL_LOG_INFO, "PUSHBACK_STOPPED",
             "Pushback finished: set the parking brake");
        break;
    case SL_PB_DISCONNECTING:
        emit(pb, SL_LOG_INFO, "PUSHBACK_DISCONNECTING", "Disconnecting");
        break;
    case SL_PB_RELEASED:
        snprintf(text, sizeof(text), "Released, pin shown%s",
                 pb->clear_side > 0   ? " on the right"
                 : pb->clear_side < 0 ? " on the left"
                                      : "");
        emit(pb, SL_LOG_INFO, "PUSHBACK_COMPLETE", text);
        break;
    default:
        break;
    }
}

/* Better Pushback not running: waiting, truck call, end of a pushback. */
static sl_pb_status idle_status(sl_pushback *pb, double dt,
                                const sl_pb_inputs *in)
{
    if (pb->active) {
        /* Better Pushback finished or gave up. */
        pb->active = 0;
        pb->planned = 0;
        if (pb->cancelled) {
            /* Not called again for this flight. */
            pb->cancelled = 0;
            pb->requested = 0;
        } else if (!pb->released) {
            pb->failed = 1;
            pb->requested = 0;
            emit(pb, SL_LOG_WARN, "PUSHBACK_FAILED",
                 "Better Pushback stopped (see the X-Plane message)");
        }
        pb->own = 0;
    }
    if (pb->called) {
        pb->call_s += dt;
        if (pb->call_s < SL_BP_START_TIMEOUT_S) {
            return SL_PB_DRIVING_UP;
        }
        pb->called = 0;
        pb->requested = 0;
        pb->failed = 1;
        emit(pb, SL_LOG_WARN, "PUSHBACK_FAILED",
             "Better Pushback did not start (see the X-Plane message)");
    }
    if (pb->released) {
        return SL_PB_RELEASED;
    }
    if (pb->failed) {
        return SL_PB_FAILED;
    }
    if (!pb->requested) {
        return SL_PB_NOT_REQUESTED;
    }
    if (in->missing != 0) {
        return SL_PB_WAITING;
    }
    /* Without a route: it is drawn once the truck is connected. */
    SL_INFO("pushback: conditions met, calling the truck");
    run(pb, pb->cmd_connect);
    pb->called = 1;
    pb->call_s = 0.0;
    pb->own = 1;
    return SL_PB_DRIVING_UP;
}

void sl_pushback_update(sl_pushback *pb, double dt, const sl_pb_inputs *in)
{
    sl_pb_status before = pb->status;
    sl_pb_status now;

    pb->missing = in->missing;
    pb->detect_in -= dt;
    if (pb->detect_in <= 0.0
        || (pb->active && (pb->lift_ref == NULL || pb->clear_ref == NULL))) {
        sl_pushback_detect(pb);
    }
    if (in->arrived && !pb->active && !pb->called) {
        /* Next flight. */
        pb->requested = 1;
        pb->planned = 0;
        pb->released = 0;
        pb->failed = 0;
        pb->clear_side = 0;
    }
    if (pb->hold_arrival && in->engines_running && !pb->active) {
        pb->hold_arrival = 0;
    }
    if (!pb->available) {
        pb->status = SL_PB_UNAVAILABLE;
        return;
    }

    if (get_i(pb, pb->started_ref) != 0) {
        if (!pb->active) {
            pb->active = 1;
            pb->own = pb->called;
            pb->released = 0;
            pb->failed = 0;
            pb->planned = 0;
            pb->planner_opened = 0;
            pb->disco_in = 0.0;
        }
        pb->called = 0;
        pb->hold_arrival = 1;
        now = running_status(pb, in);
        if (now == SL_PB_WAITING_ROUTE && in->open_planner && in->enabled
            && !pb->planner_opened) {
            /* Once only: the pilot may close it and use Plan pushback. */
            pb->planner_opened = 1;
            SL_INFO("pushback: opening the planner (option)");
            run(pb, pb->cmd_start);
        }
        if (now == SL_PB_DISCONNECTING && pb->own && in->enabled) {
            /* BP ignores it until it waits for "OK to disconnect". */
            pb->disco_in -= dt;
            if (pb->disco_in <= 0.0) {
                pb->disco_in = SL_BP_DISCO_S;
                run(pb, pb->cmd_disco);
            }
        }
    } else if (!in->enabled) {
        /* Switched on again: called as usual. */
        pb->requested = 1;
        pb->planned = 0;
        pb->called = 0;
        pb->active = 0;
        now = SL_PB_OFF;
    } else {
        now = idle_status(pb, dt, in);
    }
    if (!in->enabled && now != SL_PB_OFF) {
        /* BP used on its own: status only. */
        pb->own = 0;
    }
    pb->status = now;
    report(pb, before, now);
}

const char *sl_pushback_request(sl_pushback *pb, int enabled)
{
    if (!pb->available || !enabled) {
        return "pushback_unavailable";
    }
    if (pb->active || pb->called
        || (pb->requested && !pb->released && !pb->failed)) {
        return "invalid_state";
    }
    pb->requested = 1;
    pb->cancelled = 0;
    pb->released = 0;
    pb->failed = 0;
    pb->clear_side = 0;
    /* Until the next update, which may call the truck. */
    pb->status = SL_PB_WAITING;
    emit(pb, SL_LOG_INFO, "PUSHBACK_REQUESTED",
         "Pushback requested: the truck comes when ready for departure");
    return NULL;
}

const char *sl_pushback_plan(sl_pushback *pb, int enabled, int on_ground)
{
    if (!pb->available || !enabled) {
        return "pushback_unavailable";
    }
    if (!on_ground) {
        return "not_on_ground";
    }
    if (pb->status != SL_PB_WAITING_ROUTE) {
        /* BP refuses its planner while a pushback runs, except in the
         * late plan; before the truck is called a route could not be
         * changed any more once the truck is there. */
        return "invalid_state";
    }
    /* In the late plan BetterPushback/start opens the planner;
     * BetterPushback/start_planner is refused then. */
    run(pb, pb->cmd_start);
    emit(pb, SL_LOG_INFO, "PUSHBACK_PLANNER",
         "Draw the route in the Better Pushback planner, then close it");
    return NULL;
}

const char *sl_pushback_cancel(sl_pushback *pb, int enabled)
{
    if (!pb->available || !enabled) {
        return "pushback_unavailable";
    }
    if (pb->active || pb->called) {
        run(pb, pb->cmd_stop);
        /* Without a connection the truck just disappears; while pushing
         * BP stops and disconnects as usual. */
        pb->cancelled = 1;
        if (!pb->active) {
            pb->called = 0;
            pb->requested = 0;
            pb->cancelled = 0;
        }
    } else if (pb->requested && !pb->released && !pb->failed) {
        /* No truck for this flight (e.g. power out); Request undoes it. */
        pb->requested = 0;
        pb->status = SL_PB_NOT_REQUESTED;
    } else {
        return "invalid_state";
    }
    emit(pb, SL_LOG_INFO, "PUSHBACK_CANCELLED", "Pushback cancelled");
    return NULL;
}

int sl_pushback_running(const sl_pushback *pb)
{
    return pb->available && (pb->active || pb->called);
}

int sl_pushback_holds_arrival(const sl_pushback *pb)
{
    return sl_pushback_running(pb) || pb->hold_arrival;
}
