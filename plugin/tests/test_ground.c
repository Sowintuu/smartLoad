/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "ground.h"

#include <string.h>

typedef struct events {
    int n;
    char codes[32][32];
} events;

static void on_event(void *user, sl_log_level level, const char *code,
                     const char *message)
{
    events *ev = user;

    (void)level;
    (void)message;
    if (ev->n < 32) {
        strncpy(ev->codes[ev->n++], code, 31);
    }
}

static int count(const events *ev, const char *code)
{
    int i;
    int n = 0;

    for (i = 0; i < ev->n; i++) {
        n += strcmp(ev->codes[i], code) == 0;
    }
    return n;
}

static const sl_phase k_parked = {1, 0.0, 0, 1, 0, 1, 0};

static void make_ground(sl_ground *g, events *ev, sl_state state)
{
    sl_ground_options opt;

    memset(ev, 0, sizeof(*ev));
    sl_ground_default_options(&opt);
    sl_ground_init(g, &opt, 3, on_event, ev);
    sl_ground_reset(g, state, &k_parked);
}

/* Steps for seconds at 10 Hz; returns the OR of all results. */
static int run(sl_ground *g, sl_ground_inputs *in, double seconds)
{
    int result = 0;
    double t;

    for (t = 0.0; t < seconds; t += 0.1) {
        result |= sl_ground_step(g, 0.1, in);
    }
    return result;
}

static sl_ground_inputs inputs(sl_state state, sl_phase phase, int ext_pwr)
{
    sl_ground_inputs in;

    memset(&in, 0, sizeof(in));
    in.state = state;
    in.phase = phase;
    in.ext_pwr = ext_pwr;
    in.has_payload = 1;
    return in;
}

static void test_session_and_manual(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in = inputs(SL_STATE_IDLE, k_parked, 1);

    make_ground(&g, &ev, SL_STATE_IDLE);
    CHECK(g.items[SL_GROUND_CHOCKS].on && g.items[SL_GROUND_GPU].on);
    CHECK(g.changed);

    /* Starting in the air: nothing in place. */
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    CHECK(!g.items[SL_GROUND_CHOCKS].on && !g.items[SL_GROUND_GPU].on);

    make_ground(&g, &ev, SL_STATE_IDLE);
    g.changed = 0;
    sl_ground_set(&g, SL_GROUND_GPU, 0);
    CHECK(!g.items[SL_GROUND_GPU].on && g.changed);
    CHECK(count(&ev, "GPU_DISCONNECTED") == 1);
    sl_ground_set(&g, SL_GROUND_GPU, 0);
    CHECK(count(&ev, "GPU_DISCONNECTED") == 1);
    run(&g, &in, 5.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
}

static void test_departure_rules(void)
{
    sl_ground g;
    events ev;
    sl_phase phase = k_parked;
    sl_ground_inputs in;

    make_ground(&g, &ev, SL_STATE_IDLE);
    /* Not armed yet (PLANNED): brake and EXT PWR do nothing. */
    phase.parking_brake = 0;
    in = inputs(SL_STATE_PLANNED, phase, 1);
    run(&g, &in, 1.0);
    in.phase.parking_brake = 1;
    in.ext_pwr = 0;
    run(&g, &in, 60.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on && g.items[SL_GROUND_GPU].on);

    /* LOADED arms the rules: EXT PWR off -> GPU off after 5-15 s. */
    in = inputs(SL_STATE_LOADED, k_parked, 1);
    run(&g, &in, 1.0);
    in.ext_pwr = 0;
    run(&g, &in, 4.0);
    CHECK(g.items[SL_GROUND_GPU].on);
    run(&g, &in, 12.0);
    CHECK(!g.items[SL_GROUND_GPU].on);

    /* Brake released, then set again -> chocks off after 10-30 s. */
    in.phase.parking_brake = 0;
    in.phase.brake_holds = 0;
    run(&g, &in, 60.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
    in.phase.parking_brake = 1;
    in.phase.brake_holds = 1;
    run(&g, &in, 9.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
    run(&g, &in, 22.0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
    CHECK(count(&ev, "CHOCKS_OFF") == 1);
}

/* A parking brake without pressure does not hold: the chocks stay. */
static void test_chocks_wait_for_brake(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in;

    make_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_LOADED, k_parked, 1);
    in.phase.parking_brake = 0;
    in.phase.brake_holds = 0;
    run(&g, &in, 1.0);
    in.phase.parking_brake = 1; /* set, but the accumulator is empty */
    run(&g, &in, 60.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on && g.chocks_wait_brake);
    CHECK(count(&ev, "CHOCKS_WAIT_BRAKE") == 1);

    in.phase.brake_holds = 1; /* pressure: removed at once */
    run(&g, &in, 0.1);
    CHECK(!g.items[SL_GROUND_CHOCKS].on && !g.chocks_wait_brake);
    CHECK(count(&ev, "CHOCKS_OFF") == 1);

    /* Manual removal does not wait. */
    sl_ground_set(&g, SL_GROUND_CHOCKS, 1);
    in.phase.brake_holds = 0;
    sl_ground_set(&g, SL_GROUND_CHOCKS, 0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
}

static void test_beacon_and_ready(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in;

    /* Beacon on removes both, in any state on the ground. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_PLANNED, k_parked, 1);
    run(&g, &in, 1.0);
    in.phase.beacon = 1;
    run(&g, &in, 4.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
    run(&g, &in, 12.0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on && !g.items[SL_GROUND_GPU].on);

    /* "Ready for departure" arms the rules before loading is done. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_PLANNED, k_parked, 1);
    CHECK(!sl_ground_departure_armed(&g, SL_STATE_PLANNED));
    sl_ground_ready(&g);
    CHECK(sl_ground_departure_armed(&g, SL_STATE_PLANNED));
    CHECK(count(&ev, "READY_FOR_DEPARTURE") == 1);
    run(&g, &in, 1.0);
    in.ext_pwr = 0;
    run(&g, &in, 16.0);
    CHECK(!g.items[SL_GROUND_GPU].on);

    /* Options off: nothing happens. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    g.opt.remove_on_beacon = 0;
    in = inputs(SL_STATE_LOADED, k_parked, 1);
    run(&g, &in, 1.0);
    in.phase.beacon = 1;
    run(&g, &in, 60.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on && g.items[SL_GROUND_GPU].on);
}

static void test_arrival(void)
{
    sl_ground g;
    events ev;
    sl_phase flying = {0, 100.0, 1, 0, 1, 0, 0};
    sl_ground_inputs in;
    int result;

    make_ground(&g, &ev, SL_STATE_IDLE);
    /* Departure with things attached: removed at once. */
    in = inputs(SL_STATE_DEPARTED, flying, 0);
    sl_ground_step(&g, 0.1, &in);
    CHECK(!g.items[SL_GROUND_CHOCKS].on && !g.items[SL_GROUND_GPU].on);
    CHECK(count(&ev, "GROUND_REMOVED") == 1);

    /* Arrival: chocks after 10-30 s, GPU 20-60 s later, deboard at 60 s. */
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    result = run(&g, &in, 9.0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
    result |= run(&g, &in, 22.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
    CHECK(!(result & SL_GROUND_DEBOARD_NOW));
    result |= run(&g, &in, 30.0);
    CHECK(result & SL_GROUND_DEBOARD_NOW);
    result = run(&g, &in, 60.0);
    CHECK(g.items[SL_GROUND_GPU].on);
    CHECK(!(result & SL_GROUND_DEBOARD_NOW)); /* only once */

    /* Pending loadsheet: PLANNED right after arrival still deboards. */
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    in = inputs(SL_STATE_PLANNED, k_parked, 0);
    CHECK(run(&g, &in, 61.0) & SL_GROUND_DEBOARD_NOW);

    /* No payload or the user started something else: no deboarding. */
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    in.has_payload = 0;
    CHECK(!(run(&g, &in, 61.0) & SL_GROUND_DEBOARD_NOW));
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    run(&g, &in, 10.0);
    in.state = SL_STATE_UNLOADING;
    CHECK(!(run(&g, &in, 61.0) & SL_GROUND_DEBOARD_NOW));

    /* Instant (dt < 0): pending actions happen at once. */
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    result = sl_ground_step(&g, -1.0, &in);
    CHECK(g.items[SL_GROUND_CHOCKS].on && g.items[SL_GROUND_GPU].on);
    CHECK(result & SL_GROUND_DEBOARD_NOW);
}

static void test_loaded_chocks_brake(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in;
    int result;

    /* Chocks already in place: brake released right after loading. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    CHECK(!(run(&g, &in, 1.0) & SL_GROUND_RELEASE_BRAKE));
    in.state = SL_STATE_LOADED;
    CHECK(sl_ground_step(&g, 0.1, &in) & SL_GROUND_RELEASE_BRAKE);
    CHECK(count(&ev, "BRAKE_RELEASED") == 1);
    in.phase.parking_brake = 0;
    in.phase.brake_holds = 0;
    CHECK(!(run(&g, &in, 5.0) & SL_GROUND_RELEASE_BRAKE)); /* only once */

    /* No chocks yet: placed after 10-30 s, then the brake is released. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    sl_ground_set(&g, SL_GROUND_CHOCKS, 0);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    run(&g, &in, 1.0);
    in.state = SL_STATE_LOADED;
    result = run(&g, &in, 9.0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
    CHECK(!(result & SL_GROUND_RELEASE_BRAKE));
    result = run(&g, &in, 22.0);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
    CHECK(result & SL_GROUND_RELEASE_BRAKE);

    /* Brake already released: nothing to do. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    in.phase.parking_brake = 0;
    run(&g, &in, 1.0);
    in.state = SL_STATE_LOADED;
    CHECK(!(run(&g, &in, 5.0) & SL_GROUND_RELEASE_BRAKE));
    CHECK(count(&ev, "BRAKE_RELEASED") == 0);

    /* Option off: no chocks placed, brake stays. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    g.opt.loaded_chocks = 0;
    sl_ground_set(&g, SL_GROUND_CHOCKS, 0);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    run(&g, &in, 1.0);
    in.state = SL_STATE_LOADED;
    CHECK(!(run(&g, &in, 60.0) & SL_GROUND_RELEASE_BRAKE));
    CHECK(!g.items[SL_GROUND_CHOCKS].on);

    /* Beacon on while the crew is still coming: no brake release. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    sl_ground_set(&g, SL_GROUND_CHOCKS, 0);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    run(&g, &in, 1.0);
    in.state = SL_STATE_LOADED;
    run(&g, &in, 1.0);
    in.phase.beacon = 1;
    CHECK(!(run(&g, &in, 60.0) & SL_GROUND_RELEASE_BRAKE));
}

static void make_jetway_ground(sl_ground *g, events *ev, sl_state state)
{
    sl_ground_options opt;

    memset(ev, 0, sizeof(*ev));
    sl_ground_default_options(&opt);
    sl_ground_init(g, &opt, 3, on_event, ev);
    g->has_jetway = 1;
    sl_ground_reset(g, state, &k_parked);
}

static void test_jetway_rules(void)
{
    sl_ground g;
    events ev;
    sl_phase flying = {0, 100.0, 1, 0, 1, 0, 0};
    sl_ground_inputs in;
    double t;
    int result;

    /* Session start at a gate: docked with chocks and GPU. */
    make_jetway_ground(&g, &ev, SL_STATE_IDLE);
    CHECK(g.items[SL_GROUND_JETWAY].on);
    /* Without jetway control: not. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    CHECK(!g.items[SL_GROUND_JETWAY].on);
    in = inputs(SL_STATE_DEPARTED, flying, 0);
    sl_ground_step(&g, 0.1, &in);
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    CHECK(run(&g, &in, 200.0) & SL_GROUND_DEBOARD_NOW);
    CHECK(!g.items[SL_GROUND_JETWAY].on);

    /* Departure: removed at once with the rest. */
    make_jetway_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_DEPARTED, flying, 0);
    sl_ground_step(&g, 0.1, &in);
    CHECK(!g.items[SL_GROUND_JETWAY].on);
    CHECK(count(&ev, "JETWAY_UNDOCK") == 1);

    /* Arrival: docks after 30-90 s; deboarding (due at 60 s) waits until
     * the jetway is docked. */
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    result = 0;
    for (t = 0.0; t < 100.0 && !g.items[SL_GROUND_JETWAY].on; t += 0.1) {
        result |= sl_ground_step(&g, 0.1, &in);
    }
    CHECK(t >= 30.0 && t <= 90.2);
    CHECK(count(&ev, "JETWAY_DOCK") == 1);
    in.jetway_moving = 1; /* the sim moves it */
    result |= run(&g, &in, 70.0);
    CHECK(!(result & SL_GROUND_DEBOARD_NOW));
    CHECK(g.deboard_wait_jetway);
    in.jetway_moving = 0;
    CHECK(sl_ground_step(&g, 0.1, &in) & SL_GROUND_DEBOARD_NOW);
    CHECK(!g.deboard_wait_jetway);

    /* The jetway does not come (cancelled): deboarding starts. */
    make_jetway_ground(&g, &ev, SL_STATE_DEPARTED);
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    in.jetway_moving = 1;
    CHECK(!(run(&g, &in, 120.0) & SL_GROUND_DEBOARD_NOW));
    sl_ground_force(&g, SL_GROUND_JETWAY, 0);
    CHECK(!g.items[SL_GROUND_JETWAY].on);
    CHECK(run(&g, &in, 0.2) & SL_GROUND_DEBOARD_NOW);

    /* Option off: no jetway on arrival, no waiting. */
    make_jetway_ground(&g, &ev, SL_STATE_DEPARTED);
    g.opt.arrival_jetway = 0;
    in = inputs(SL_STATE_ARRIVED, k_parked, 0);
    CHECK(run(&g, &in, 61.0) & SL_GROUND_DEBOARD_NOW);
    CHECK(!g.items[SL_GROUND_JETWAY].on);

    /* Loaded, doors closed: retracts after 60-120 s, once. */
    make_jetway_ground(&g, &ev, SL_STATE_IDLE);
    in = inputs(SL_STATE_LOADING, k_parked, 1);
    in.pax_doors_closed = 1;
    run(&g, &in, 200.0); /* not armed while loading */
    CHECK(g.items[SL_GROUND_JETWAY].on);
    in.state = SL_STATE_LOADED;
    in.pax_doors_closed = 0; /* the crew closes the doors */
    run(&g, &in, 200.0);
    CHECK(g.items[SL_GROUND_JETWAY].on);
    in.pax_doors_closed = 1;
    run(&g, &in, 59.0);
    CHECK(g.items[SL_GROUND_JETWAY].on);
    run(&g, &in, 62.0);
    CHECK(!g.items[SL_GROUND_JETWAY].on);
    /* Docked again by hand (late passenger): stays. */
    sl_ground_set(&g, SL_GROUND_JETWAY, 1);
    run(&g, &in, 300.0);
    CHECK(g.items[SL_GROUND_JETWAY].on);

    /* Option off: stays until the beacon goes on. */
    make_jetway_ground(&g, &ev, SL_STATE_IDLE);
    g.opt.departure_jetway = 0;
    in = inputs(SL_STATE_LOADED, k_parked, 1);
    in.pax_doors_closed = 1;
    run(&g, &in, 300.0);
    CHECK(g.items[SL_GROUND_JETWAY].on);
    in.phase.beacon = 1;
    run(&g, &in, 16.0);
    CHECK(!g.items[SL_GROUND_JETWAY].on);
}

/* Flight start on the chocks: parking brake released once (8.5). */
static void test_session_brake(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in = inputs(SL_STATE_IDLE, k_parked, 1);

    make_ground(&g, &ev, SL_STATE_IDLE);
    CHECK(sl_ground_step(&g, 0.1, &in) & SL_GROUND_RELEASE_BRAKE);
    CHECK(count(&ev, "BRAKE_RELEASED") == 1);
    CHECK(!(run(&g, &in, 5.0) & SL_GROUND_RELEASE_BRAKE));

    /* Brake already released, or the option off: nothing. */
    make_ground(&g, &ev, SL_STATE_IDLE);
    in.phase.parking_brake = 0;
    CHECK(!(run(&g, &in, 1.0) & SL_GROUND_RELEASE_BRAKE));
    in.phase.parking_brake = 1;
    memset(&ev, 0, sizeof(ev));
    sl_ground_init(&g, &g.opt, 3, on_event, &ev);
    g.opt.session_start = 0;
    sl_ground_reset(&g, SL_STATE_IDLE, &k_parked);
    CHECK(!(run(&g, &in, 1.0) & SL_GROUND_RELEASE_BRAKE));
    /* Starting in the air: nothing. */
    make_ground(&g, &ev, SL_STATE_DEPARTED);
    in.state = SL_STATE_DEPARTED;
    CHECK(!(run(&g, &in, 1.0) & SL_GROUND_RELEASE_BRAKE));
}

/* Pushback truck called: no chocks, neither manual nor automatic. */
static void test_no_chocks(void)
{
    sl_ground g;
    events ev;
    sl_ground_inputs in = inputs(SL_STATE_IDLE, k_parked, 1);

    make_ground(&g, &ev, SL_STATE_IDLE);
    sl_ground_set(&g, SL_GROUND_CHOCKS, 0);
    g.no_chocks = 1;
    sl_ground_set(&g, SL_GROUND_CHOCKS, 1);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
    in.state = SL_STATE_LOADED; /* would place them after 10-30 s */
    run(&g, &in, 60.0);
    CHECK(!g.items[SL_GROUND_CHOCKS].on);
    CHECK(count(&ev, "CHOCKS_ON") == 0);
    g.no_chocks = 0;
    sl_ground_set(&g, SL_GROUND_CHOCKS, 1);
    CHECK(g.items[SL_GROUND_CHOCKS].on);
}

void test_ground(void)
{
    test_session_brake();
    test_no_chocks();
    test_jetway_rules();
    test_loaded_chocks_brake();
    test_session_and_manual();
    test_departure_rules();
    test_chocks_wait_for_brake();
    test_beacon_and_ready();
    test_arrival();
}
