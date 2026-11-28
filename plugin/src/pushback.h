/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Better Pushback control (docs/SPEC.md, 8.8): only through Better
 * Pushback's X-Plane commands and datarefs (CDDL plugin, no code used).
 * Better Pushback does not publish its internal step, so the status is
 * derived from bp/started, bp/connected, bp/op_complete, two tug animation
 * datarefs and the parking brake. smartLoad never moves the parking brake
 * for the pushback; the pilot does.
 *
 * The truck is called with BetterPushback/connect_first ("late plan"): it
 * connects without a route and waits with the nose wheel lifted until the
 * pilot has drawn the route, so the route follows the ATC clearance
 * (8.8.4). Better Pushback refuses its planner once a pushback runs
 * outside this mode.
 */
#ifndef SL_PUSHBACK_H
#define SL_PUSHBACK_H

#include "sim_io.h"
#include "turn.h" /* sl_event_cb */

#define SL_BP_SIGNATURE "skiselkov.BetterPushback"
/* Better Pushback may be loaded or enabled after smartLoad. */
#define SL_BP_DETECT_S 5.0
/* bp/started must be 1 this long after BetterPushback/start. */
#define SL_BP_START_TIMEOUT_S 10.0
/* Interval of BetterPushback/disconnect while BP waits for it. */
#define SL_BP_DISCO_S 2.0

typedef enum sl_pb_status {
    SL_PB_UNAVAILABLE = 0,
    SL_PB_OFF,            /* option auto.pushback off */
    SL_PB_NOT_REQUESTED,  /* cancelled for this flight, or failed */
    SL_PB_WAITING,        /* requested, conditions missing (waiting_for) */
    SL_PB_DRIVING_UP,
    SL_PB_WAITING_BRAKE,  /* truck called, parking brake not set */
    SL_PB_CONNECTING,
    SL_PB_WAITING_ROUTE,  /* connected, BP waits for the route */
    SL_PB_CONNECTED,      /* pilot releases the parking brake to push */
    SL_PB_PUSHING,
    SL_PB_STOPPED,        /* route done, pilot sets the parking brake */
    SL_PB_DISCONNECTING,
    SL_PB_DISCONNECTED,
    SL_PB_RELEASED,       /* driver shows the pin */
    SL_PB_FAILED,
    SL_PB_STATUS_COUNT
} sl_pb_status;

/* Conditions for calling the truck (bits of sl_pb_inputs.missing). */
#define SL_PB_WAIT_LOADING 1u
#define SL_PB_WAIT_CHOCKS 2u
#define SL_PB_WAIT_GPU 4u
#define SL_PB_WAIT_JETWAY 8u
#define SL_PB_WAIT_STOPPED 16u
#define SL_PB_WAIT_BRAKE 32u
#define SL_PB_WAIT_COUNT 6

typedef struct sl_pb_inputs {
    int enabled;        /* option auto.pushback */
    int open_planner;   /* option auto.pushback_planner */
    unsigned missing;   /* SL_PB_WAIT_* not fulfilled */
    int parking_brake;
    int on_ground;
    int engines_running;
    int arrived;        /* the turnaround arrived: next flight */
} sl_pb_inputs;

typedef struct sl_pushback {
    const sl_sim_io *sim;
    int available;
    double detect_in;     /* s until the next detection */
    sl_simcmd cmd_start;    /* also opens the planner in the late plan */
    sl_simcmd cmd_connect;  /* BetterPushback/connect_first */
    sl_simcmd cmd_stop;
    sl_simcmd cmd_disco;
    sl_dataref started_ref;
    sl_dataref connected_ref;
    sl_dataref complete_ref;
    sl_dataref plan_ref;    /* bp/plan_complete: route fixed */
    sl_dataref lift_ref;    /* only after BP created its first tug */
    sl_dataref clear_ref;   /* same */
    int requested;          /* call the truck when ready (default 1) */
    int planned;            /* route fixed (bp/plan_complete) */
    int planner_opened;     /* planner opened by the option */
    int called;             /* connect_first sent, not yet started */
    double call_s;          /* s since the call */
    int active;             /* bp/started seen 1 */
    int own;                /* the active pushback was called by smartLoad */
    int cancelled;          /* cancelled by smartLoad */
    int released;
    int clear_side;         /* -1 left, 1 right, 0 unknown */
    int failed;
    int hold_arrival;       /* after a pushback until the engines ran */
    double disco_in;
    unsigned missing;       /* last inputs, for the state */
    sl_pb_status status;
    sl_event_cb on_event;
    void *user;
} sl_pushback;

void sl_pushback_init(sl_pushback *pb, const sl_sim_io *sim,
                      sl_event_cb on_event, void *user);

/* Looks up Better Pushback again (also done every SL_BP_DETECT_S). */
void sl_pushback_detect(sl_pushback *pb);

/* Advances by dt real seconds: detection, truck call, disconnect. */
void sl_pushback_update(sl_pushback *pb, double dt, const sl_pb_inputs *in);

/*
 * Requests. Return NULL or an error code: "pushback_unavailable",
 * "not_on_ground", "invalid_state". Request arms the automatic truck call
 * again (after Cancel or a failure); Plan opens the planner while the
 * truck waits for the route; Cancel stops the call or the pushback.
 */
const char *sl_pushback_request(sl_pushback *pb, int enabled);
const char *sl_pushback_plan(sl_pushback *pb, int enabled, int on_ground);
const char *sl_pushback_cancel(sl_pushback *pb, int enabled);

/* 1 while Better Pushback runs (truck called, connected, ...). */
int sl_pushback_running(const sl_pushback *pb);

/* 1 while the arrival rule must wait (8.8.6). */
int sl_pushback_holds_arrival(const sl_pushback *pb);

const char *sl_pb_status_name(sl_pb_status status);
/* Name of a SL_PB_WAIT_* bit index (0 .. SL_PB_WAIT_COUNT - 1). */
const char *sl_pb_wait_name(int index);

#endif /* SL_PUSHBACK_H */
