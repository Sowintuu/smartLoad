/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "pushback.h"
#include "sim_io_mock.h"

#include <string.h>

#define START "BetterPushback/start"
#define CONNECT "BetterPushback/connect_first"
#define STOP "BetterPushback/stop"
#define PLANNER "BetterPushback/start_planner"
#define DISCO "BetterPushback/disconnect"

typedef struct events {
    int n;
    char last[32];
    int failed;
} events;

static void on_event(void *user, sl_log_level level, const char *code,
                     const char *message)
{
    events *ev = user;

    (void)level;
    (void)message;
    ev->n++;
    snprintf(ev->last, sizeof(ev->last), "%s", code);
    if (strcmp(code, "PUSHBACK_FAILED") == 0) {
        ev->failed++;
    }
}

static void inputs(sl_pb_inputs *in, unsigned missing, int brake)
{
    memset(in, 0, sizeof(*in));
    in->enabled = 1;
    in->missing = missing;
    in->parking_brake = brake;
    in->on_ground = 1;
}

static void set(sl_sim_mock *mock, const char *name, float value)
{
    sl_sim_mock_set(mock, name, 0, value);
}

static void test_unavailable(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;
    sl_pb_inputs in;
    events ev = {0};

    sl_pushback_init(&pb, &sim, on_event, &ev);
    inputs(&in, SL_PB_WAIT_LOADING, 1);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(!pb.available && pb.status == SL_PB_UNAVAILABLE);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "pushback_unavailable") == 0);
    CHECK(strcmp(sl_pushback_request(&pb, 1), "pushback_unavailable") == 0);

    /* Commands without the plugin enabled do not count. */
    sl_sim_mock_add_better_pushback(&mock);
    sl_sim_mock_set_plugin(&mock, SL_BP_SIGNATURE, 0);
    sl_pushback_update(&pb, SL_BP_DETECT_S, &in);
    CHECK(!pb.available);
    /* Enabled later: found at the next detection, requested by default. */
    sl_sim_mock_set_plugin(&mock, SL_BP_SIGNATURE, 1);
    sl_pushback_update(&pb, 1.0, &in);
    CHECK(!pb.available);
    sl_pushback_update(&pb, SL_BP_DETECT_S, &in);
    CHECK(pb.available && pb.status == SL_PB_WAITING && pb.requested);
    /* Option off. */
    in.enabled = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_OFF);
    CHECK(strcmp(sl_pushback_plan(&pb, 0, 1), "pushback_unavailable") == 0);
}

static void test_old_better_pushback(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;

    /* Without the late plan (connect_first, bp/plan_complete) smartLoad
     * could not wait for the route: not available. */
    sl_sim_mock_set_plugin(&mock, SL_BP_SIGNATURE, 1);
    sl_sim_mock_define_command(&mock, START);
    sl_sim_mock_define_command(&mock, STOP);
    sl_sim_mock_define(&mock, "bp/started", 1);
    sl_sim_mock_define(&mock, "bp/connected", 1);
    sl_sim_mock_define(&mock, "bp/op_complete", 1);
    sl_pushback_init(&pb, &sim, NULL, NULL);
    CHECK(!pb.available);
    sl_sim_mock_define_command(&mock, CONNECT);
    sl_pushback_detect(&pb);
    CHECK(!pb.available);
    sl_sim_mock_define(&mock, "bp/plan_complete", 1);
    sl_pushback_detect(&pb);
    CHECK(pb.available);
}

static void test_full_sequence(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;
    sl_pb_inputs in;
    events ev = {0};
    int i;

    sl_sim_mock_add_better_pushback(&mock);
    sl_pushback_init(&pb, &sim, on_event, &ev);
    inputs(&in, SL_PB_WAIT_LOADING | SL_PB_WAIT_JETWAY, 1);

    /* Requested by default; no planning before the truck is there. */
    for (i = 0; i < 10; i++) {
        sl_pushback_update(&pb, 0.5, &in);
    }
    CHECK(pb.status == SL_PB_WAITING && pb.missing != 0);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "invalid_state") == 0);
    CHECK(strcmp(sl_pushback_request(&pb, 1), "invalid_state") == 0);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 0);
    CHECK(sl_sim_mock_command_count(&mock, START) == 0);
    CHECK(!sl_pushback_running(&pb) && !sl_pushback_holds_arrival(&pb));

    /* All conditions met: the truck is called once, without a route. */
    in.missing = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);
    CHECK(sl_sim_mock_command_count(&mock, START) == 0);
    CHECK(pb.status == SL_PB_DRIVING_UP && pb.own);
    CHECK(strcmp(ev.last, "PUSHBACK_DRIVING_UP") == 0);
    CHECK(sl_pushback_running(&pb));
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);
    CHECK(pb.status == SL_PB_DRIVING_UP && pb.active);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "invalid_state") == 0);

    /* The truck waits at the nose while the brake is released. */
    in.parking_brake = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING_BRAKE);
    in.parking_brake = 1;

    /* Connecting, then lifted: Better Pushback waits for the route. */
    set(&mock, "bp/connected", 1.0f);
    set(&mock, "bp/anim/lift", 0.3f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_CONNECTING);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "invalid_state") == 0);
    set(&mock, "bp/anim/lift", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING_ROUTE && !pb.planned);
    CHECK(strcmp(ev.last, "PUSHBACK_WAITING_ROUTE") == 0);
    /* Option off: the planner is not opened by itself. */
    sl_pushback_update(&pb, 5.0, &in);
    CHECK(sl_sim_mock_command_count(&mock, START) == 0);
    /* An early brake release does not count as pushing. */
    in.parking_brake = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING_ROUTE);
    in.parking_brake = 1;

    /* ATC clearance: Plan pushback opens the planner (several times, the
     * pilot may close it without a route). */
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 0), "not_on_ground") == 0);
    CHECK(sl_pushback_plan(&pb, 1, 1) == NULL);
    CHECK(sl_pushback_plan(&pb, 1, 1) == NULL);
    CHECK(sl_sim_mock_command_count(&mock, START) == 2);
    CHECK(sl_sim_mock_command_count(&mock, PLANNER) == 0);
    CHECK(strcmp(ev.last, "PUSHBACK_PLANNER") == 0);

    /* Route drawn and planner closed: connected. */
    set(&mock, "bp/plan_complete", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_CONNECTED && pb.planned);
    CHECK(strcmp(ev.last, "PUSHBACK_CONNECTED") == 0);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "invalid_state") == 0);

    /* The pilot releases the brake: pushing (smartLoad does not). */
    in.parking_brake = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_PUSHING);
    CHECK(strcmp(ev.last, "PUSHBACK_STARTED") == 0);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/controls/parkbrake", 0)
          == 1.0f);

    /* Route done: waits for the pilot's parking brake, no disconnect. */
    set(&mock, "bp/op_complete", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 5.0, &in);
    CHECK(pb.status == SL_PB_STOPPED);
    CHECK(strcmp(ev.last, "PUSHBACK_STOPPED") == 0);
    CHECK(sl_sim_mock_command_count(&mock, DISCO) == 0);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/controls/parkbrake", 0)
          == 1.0f);

    /* Brake set: "OK to disconnect" every 2 s until BP takes it. */
    in.parking_brake = 1;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_DISCONNECTING);
    CHECK(sl_sim_mock_command_count(&mock, DISCO) == 1);
    sl_pushback_update(&pb, 1.0, &in);
    CHECK(sl_sim_mock_command_count(&mock, DISCO) == 1);
    sl_pushback_update(&pb, 1.0, &in);
    CHECK(sl_sim_mock_command_count(&mock, DISCO) == 2);

    /* Truck moves away, then the driver shows the pin. */
    set(&mock, "bp/connected", 0.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_DISCONNECTED);
    set(&mock, "bp/anim/clear_signal", -1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_RELEASED && pb.clear_side == -1);
    CHECK(strcmp(ev.last, "PUSHBACK_COMPLETE") == 0);

    /* The truck drives away: stays released (no second call), arrival
     * held until the engines ran. */
    set(&mock, "bp/started", 0.0f);
    set(&mock, "bp/op_complete", 0.0f);
    set(&mock, "bp/plan_complete", 0.0f);
    set(&mock, "bp/anim/clear_signal", 0.0f);
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_RELEASED && ev.failed == 0);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);
    CHECK(!sl_pushback_running(&pb) && sl_pushback_holds_arrival(&pb));
    in.engines_running = 1;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(!sl_pushback_holds_arrival(&pb));
    /* Next flight: requested again. */
    in.engines_running = 0;
    in.arrived = 1;
    in.missing = SL_PB_WAIT_LOADING;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING && pb.requested && !pb.planned);
}

static void test_open_planner_option(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;
    sl_pb_inputs in;
    events ev = {0};

    sl_sim_mock_add_better_pushback(&mock);
    sl_pushback_init(&pb, &sim, on_event, &ev);
    inputs(&in, 0, 1);
    in.open_planner = 1;
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 0.5, &in);
    set(&mock, "bp/connected", 1.0f);
    set(&mock, "bp/anim/lift", 0.5f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(sl_sim_mock_command_count(&mock, START) == 0);
    /* Once at the nose with the wheel lifted, and only once. */
    set(&mock, "bp/anim/lift", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING_ROUTE);
    CHECK(sl_sim_mock_command_count(&mock, START) == 1);
    sl_pushback_update(&pb, 5.0, &in);
    CHECK(sl_sim_mock_command_count(&mock, START) == 1);
    /* Closed without a route: Plan pushback opens it again. */
    CHECK(sl_pushback_plan(&pb, 1, 1) == NULL);
    CHECK(sl_sim_mock_command_count(&mock, START) == 2);
}

static void test_failures(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;
    sl_pb_inputs in;
    events ev = {0};
    int i;

    sl_sim_mock_add_better_pushback(&mock);
    sl_pushback_init(&pb, &sim, on_event, &ev);
    inputs(&in, 0, 1);

    /* BP refuses to start (bp/started stays 0). */
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_DRIVING_UP && pb.called);
    set(&mock, "bp/started", 0.0f);
    for (i = 0; i < 25; i++) {
        sl_pushback_update(&pb, 0.5, &in);
    }
    CHECK(pb.status == SL_PB_FAILED && ev.failed == 1 && !pb.requested);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);
    /* Not called again by itself; Request pushback clears the failure. */
    CHECK(strcmp(sl_pushback_cancel(&pb, 1), "invalid_state") == 0);
    CHECK(sl_pushback_request(&pb, 1) == NULL);
    CHECK(pb.status != SL_PB_FAILED);
    CHECK(strcmp(ev.last, "PUSHBACK_REQUESTED") == 0);

    /* BP stops on its own before the pin (e.g. steering conflict). */
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.active);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 2);
    set(&mock, "bp/started", 0.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_FAILED && ev.failed == 2);
}

static void test_cancel_and_foreign(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_pushback pb;
    sl_pb_inputs in;
    events ev = {0};

    sl_sim_mock_add_better_pushback(&mock);
    sl_pushback_init(&pb, &sim, on_event, &ev);
    inputs(&in, SL_PB_WAIT_CHOCKS, 1);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_WAITING);

    /* Cancel before the call: no truck for this flight (power out). */
    CHECK(sl_pushback_cancel(&pb, 1) == NULL);
    CHECK(sl_sim_mock_command_count(&mock, STOP) == 0);
    CHECK(pb.status == SL_PB_NOT_REQUESTED);
    CHECK(strcmp(sl_pushback_cancel(&pb, 1), "invalid_state") == 0);
    in.missing = 0;
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_NOT_REQUESTED);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 0);

    /* Requested again: called at once (all conditions met). */
    CHECK(sl_pushback_request(&pb, 1) == NULL);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.active);

    /* Cancel while driving up: BetterPushback/stop, the truck goes and
     * is not called again. */
    CHECK(sl_pushback_cancel(&pb, 1) == NULL);
    CHECK(sl_sim_mock_command_count(&mock, STOP) == 1);
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_NOT_REQUESTED && ev.failed == 0);
    CHECK(sl_sim_mock_command_count(&mock, CONNECT) == 1);

    /* Started in Better Pushback itself (route planned there): status
     * only, no waiting for a route, no disconnect. */
    set(&mock, "bp/started", 1.0f);
    set(&mock, "bp/connected", 1.0f);
    set(&mock, "bp/anim/lift", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    CHECK(pb.status == SL_PB_CONNECTED && !pb.own);
    CHECK(strcmp(sl_pushback_plan(&pb, 1, 1), "invalid_state") == 0);
    set(&mock, "bp/op_complete", 1.0f);
    sl_pushback_update(&pb, 0.5, &in);
    sl_pushback_update(&pb, 5.0, &in);
    CHECK(pb.status == SL_PB_DISCONNECTING && !pb.own);
    CHECK(sl_sim_mock_command_count(&mock, DISCO) == 0);
    CHECK(sl_pushback_running(&pb));
}

void test_pushback(void)
{
    test_unavailable();
    test_old_better_pushback();
    test_full_sequence();
    test_open_planner_option();
    test_failures();
    test_cancel_and_foreign();
}
