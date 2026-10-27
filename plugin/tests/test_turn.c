/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "turn.h"

#include <math.h>
#include <string.h>

#define MAX_EVENTS 64

typedef struct event_log {
    int n;
    char codes[MAX_EVENTS][32];
} event_log;

static void on_event(void *user, sl_log_level level, const char *code,
                     const char *message)
{
    event_log *log = user;

    (void)level;
    (void)message;
    if (log->n < MAX_EVENTS) {
        strncpy(log->codes[log->n], code, sizeof(log->codes[0]) - 1);
        log->n++;
    }
}

static int has_event(const event_log *log, const char *code)
{
    int i;

    for (i = 0; i < log->n; i++) {
        if (strcmp(log->codes[i], code) == 0) {
            return 1;
        }
    }
    return 0;
}

static const sl_phase k_parked = {1, 0.0, 0, 1, 0, 1, 0};
static const sl_phase k_flying = {0, 120.0, 1, 0, 1, 0, 0};

static void make_turn(sl_turn *t, event_log *log)
{
    sl_layout layout;
    sl_turn_options opt;
    sl_load empty;

    memset(&layout, 0, sizeof(layout));
    layout.n_zones = 1;
    layout.n_holds = 1;
    layout.n_tanks = 2;
    layout.tanks[0].capacity_kg = 5000.0;
    layout.tanks[1].capacity_kg = 5000.0;
    layout.oew_kg = 40000.0;
    layout.mtow_kg = 60000.0;
    memset(log, 0, sizeof(*log));
    sl_turn_default_options(&opt);
    sl_turn_init(t, &layout, &opt, 11, on_event, log);
    memset(&empty, 0, sizeof(empty));
    sl_turn_reset(t, &empty, &k_parked);
}

static void make_sheet(sl_loadsheet *s, int pax, double fuel)
{
    memset(s, 0, sizeof(*s));
    s->pax = pax;
    s->pax_weight_kg = 84.0;
    s->bags = pax;
    s->bag_weight_kg = 15.0;
    s->cargo_kg = 500.0;
    s->block_fuel_kg = fuel;
}

/* Ticks at 10 Hz for up to seconds; stops early when the state is done. */
static void tick_until(sl_turn *t, const sl_phase *phase, double seconds,
                       sl_state until)
{
    double s;

    for (s = 0.0; s < seconds; s += 0.1) {
        sl_turn_tick(t, 0.1, phase, 0);
        if (t->state == until) {
            return;
        }
    }
}

static void test_full_turnaround(void)
{
    sl_turn t;
    event_log log;
    sl_loadsheet sheet;
    sl_phase phase;
    const sl_layout *l = &t.engine.layout;

    make_turn(&t, &log);
    CHECK(t.state == SL_STATE_IDLE);
    CHECK(strcmp(sl_turn_start(&t, SL_OPS_ALL, &k_parked),
                 "no_loadsheet") == 0);

    make_sheet(&sheet, 100, 6000.0);
    CHECK(sl_turn_set_loadsheet(&t, &sheet) == NULL);
    CHECK(t.state == SL_STATE_PLANNED);
    CHECK(strcmp(sl_turn_start(&t, SL_OPS_ALL, &k_flying),
                 "not_on_ground") == 0);
    CHECK(sl_turn_start(&t, SL_OPS_ALL, &k_parked) == NULL);
    CHECK(t.state == SL_STATE_LOADING);

    /* Pause and resume. */
    CHECK(sl_turn_pause(&t) == NULL);
    CHECK(t.state == SL_STATE_PAUSED && sl_turn_paused(&t));
    tick_until(&t, &k_parked, 60.0, SL_STATE_LOADED);
    CHECK(sl_load_fuel(&t.engine.current, l) == 0.0);
    CHECK(sl_turn_resume(&t) == NULL);
    CHECK(t.state == SL_STATE_LOADING);

    /* Sim paused: nothing moves. */
    sl_turn_set_time_factor(&t, 10);
    tick_until(&t, &k_parked, 30.0, SL_STATE_LOADED);
    {
        double fuel = sl_load_fuel(&t.engine.current, l);
        int i;
        CHECK(fuel > 0.0);
        for (i = 0; i < 100; i++) {
            sl_turn_tick(&t, 0.1, &k_parked, 1);
        }
        CHECK(sl_load_fuel(&t.engine.current, l) == fuel);
    }

    tick_until(&t, &k_parked, 600.0, SL_STATE_LOADED);
    CHECK(t.state == SL_STATE_LOADED);
    CHECK(sl_load_pax(&t.engine.current, l) == 100);
    CHECK(has_event(&log, "LOADING_STARTED"));
    CHECK(has_event(&log, "FUELLING_COMPLETE"));
    CHECK(has_event(&log, "BOARDING_COMPLETE"));
    CHECK(has_event(&log, "CARGO_LOADED"));
    CHECK(has_event(&log, "LOADING_COMPLETE"));

    /* Engine start: departed. A new loadsheet waits for the arrival. */
    phase = k_parked;
    phase.engines_running = 1;
    phase.beacon = 1;
    sl_turn_tick(&t, 0.1, &phase, 0);
    CHECK(t.state == SL_STATE_DEPARTED);
    CHECK(strcmp(sl_turn_start(&t, SL_OPS_ALL, &k_parked),
                 "aircraft_departed") == 0);
    make_sheet(&sheet, 50, 3000.0);
    CHECK(sl_turn_set_loadsheet(&t, &sheet) == NULL);
    CHECK(t.sheet_pending);
    CHECK(sl_load_pax(&t.engine.target, l) == 100);

    /* Arrival needs park brake, engines off, beacon off for 10 s. */
    sl_turn_tick(&t, 0.1, &k_flying, 0);
    phase = k_parked;
    phase.beacon = 1;
    tick_until(&t, &phase, 30.0, SL_STATE_ARRIVED);
    CHECK(t.state == SL_STATE_DEPARTED);
    tick_until(&t, &k_parked, 5.0, SL_STATE_ARRIVED);
    CHECK(t.state == SL_STATE_DEPARTED);
    tick_until(&t, &k_parked, 6.0, SL_STATE_ARRIVED);
    CHECK(has_event(&log, "ARRIVED"));
    /* The pending loadsheet is applied right away. */
    CHECK(t.state == SL_STATE_PLANNED);
    CHECK(sl_load_pax(&t.engine.target, l) == 50);

    /*
     * Deboarding: payload off, fuel stays. The loadsheet of the next flight
     * survives and is planned again afterwards.
     */
    {
        double fuel = sl_load_fuel(&t.engine.current, l);
        CHECK(sl_turn_deboard(&t, &k_parked) == NULL);
        CHECK(t.state == SL_STATE_UNLOADING);
        CHECK(t.has_sheet && t.sheet_pending);
        tick_until(&t, &k_parked, 900.0, SL_STATE_PLANNED);
        CHECK(t.state == SL_STATE_PLANNED);
        CHECK(sl_load_payload(&t.engine.current, l, 84.0, 15.0) == 0.0);
        CHECK(fabs(sl_load_fuel(&t.engine.current, l) - fuel) < 0.01);
        CHECK(sl_load_pax(&t.engine.target, l) == 50);
        CHECK(has_event(&log, "UNLOADING_COMPLETE"));
        CHECK(strcmp(sl_turn_deboard(&t, &k_parked),
                     "nothing_to_unload") == 0);
    }

    /* After a loaded flight, deboarding drops the old loadsheet. */
    sl_turn_set_time_factor(&t, 0);
    CHECK(sl_turn_start(&t, SL_OPS_ALL, &k_parked) == NULL);
    CHECK(t.state == SL_STATE_LOADED);
    CHECK(sl_turn_deboard(&t, &k_parked) == NULL);
    CHECK(!t.has_sheet);
    CHECK(t.state == SL_STATE_IDLE);
}

static void test_instant_and_abort(void)
{
    sl_turn t;
    event_log log;
    sl_loadsheet sheet;
    const sl_layout *l = &t.engine.layout;

    make_turn(&t, &log);
    make_sheet(&sheet, 80, 4000.0);
    sl_turn_set_loadsheet(&t, &sheet);
    sl_turn_set_time_factor(&t, 0);
    CHECK(sl_turn_start(&t, SL_OPS_ALL, &k_parked) == NULL);
    CHECK(t.state == SL_STATE_LOADED);
    CHECK(sl_load_pax(&t.engine.current, l) == 80);
    CHECK(sl_load_fuel(&t.engine.current, l) >= 4000.0);
    CHECK(sl_load_fuel(&t.engine.current, l)
          <= 4000.0 + sl_engine_overfill_max(4000.0));

    /* Abort keeps the partial load. */
    sl_turn_set_time_factor(&t, 1);
    make_sheet(&sheet, 150, 4000.0);
    sl_turn_set_loadsheet(&t, &sheet);
    CHECK(t.state == SL_STATE_PLANNED);
    sl_turn_start(&t, SL_OPS_ALL, &k_parked);
    tick_until(&t, &k_parked, 120.0, SL_STATE_LOADED);
    CHECK(sl_turn_abort(&t) == NULL);
    CHECK(t.state == SL_STATE_PLANNED);
    CHECK(sl_load_pax(&t.engine.current, l) > 80);
    CHECK(sl_load_pax(&t.engine.current, l) < 150);
    CHECK(strcmp(sl_turn_abort(&t), "invalid_state") == 0);

    /* Finish now completes the rest. */
    sl_turn_start(&t, SL_OPS_ALL, &k_parked);
    CHECK(sl_turn_finish_now(&t) == NULL);
    CHECK(t.state == SL_STATE_LOADED);
    CHECK(sl_load_pax(&t.engine.current, l) == 150);
}

static void test_blocked_and_session_start(void)
{
    sl_turn t;
    event_log log;
    sl_loadsheet sheet;
    sl_phase pushing = k_parked;
    sl_load load;
    const sl_layout *l = &t.engine.layout;
    int pax;

    make_turn(&t, &log);
    make_sheet(&sheet, 100, 0.0);
    sl_turn_set_loadsheet(&t, &sheet);
    sl_turn_start(&t, SL_OPS_ALL, &k_parked);
    sl_turn_set_time_factor(&t, 10);
    tick_until(&t, &k_parked, 30.0, SL_STATE_LOADED);
    pax = sl_load_pax(&t.engine.current, l);

    /* Moving during loading: loading stays, but nothing moves. */
    pushing.groundspeed_ms = 2.0;
    tick_until(&t, &pushing, 30.0, SL_STATE_LOADED);
    CHECK(t.state == SL_STATE_LOADING);
    CHECK(sl_load_pax(&t.engine.current, l) == pax);
    CHECK(has_event(&log, "OP_BLOCKED"));

    /* Session start in the air. */
    memset(&load, 0, sizeof(load));
    sl_turn_reset(&t, &load, &k_flying);
    CHECK(t.state == SL_STATE_DEPARTED);
    CHECK(!t.has_sheet);
}

static int count_event(const event_log *log, const char *code)
{
    int i;
    int n = 0;

    for (i = 0; i < log->n; i++) {
        n += strcmp(log->codes[i], code) == 0;
    }
    return n;
}

static void test_fuel_seat_belts(void)
{
    sl_turn t;
    event_log log;
    sl_loadsheet sheet;
    sl_load load;
    sl_phase belts = k_parked;
    const sl_layout *l = &t.engine.layout;
    double fuel;

    /* 50 passengers stay on board while fuel is added. */
    make_turn(&t, &log);
    memset(&load, 0, sizeof(load));
    load.pax[0] = 50;
    sl_turn_reset(&t, &load, &k_parked);
    make_sheet(&sheet, 50, 4000.0);
    sheet.bags = 0;
    sheet.cargo_kg = 0.0;
    sl_turn_set_loadsheet(&t, &sheet);
    CHECK(sl_turn_start(&t, SL_OPS_ALL, &k_parked) == NULL);
    sl_turn_set_time_factor(&t, 10);

    /* Signs off: no warning. */
    tick_until(&t, &k_parked, 15.0, SL_STATE_LOADED);
    CHECK(t.engine.ops[SL_OP_FUEL].status == SL_OP_RUNNING);
    CHECK(sl_turn_op_warning(&t, SL_OP_FUEL) == NULL);

    /* Signs on: one warning, fuelling continues. */
    belts.seat_belts = 1;
    fuel = sl_load_fuel(&t.engine.current, l);
    tick_until(&t, &belts, 5.0, SL_STATE_LOADED);
    CHECK(count_event(&log, "FUEL_SEAT_BELTS") == 1);
    CHECK(strcmp(sl_turn_op_warning(&t, SL_OP_FUEL), "seat belt signs on")
          == 0);
    CHECK(sl_load_fuel(&t.engine.current, l) > fuel);
    CHECK(sl_turn_op_warning(&t, SL_OP_PAX) == NULL);

    /* Signs off again: warning gone; on again: a new warning. */
    tick_until(&t, &k_parked, 1.0, SL_STATE_LOADED);
    CHECK(sl_turn_op_warning(&t, SL_OP_FUEL) == NULL);
    tick_until(&t, &belts, 1.0, SL_STATE_LOADED);
    CHECK(count_event(&log, "FUEL_SEAT_BELTS") == 2);

    /* Unknown sign state (-1) or no passengers: no warning. */
    belts.seat_belts = -1;
    tick_until(&t, &belts, 1.0, SL_STATE_LOADED);
    CHECK(sl_turn_op_warning(&t, SL_OP_FUEL) == NULL);
    tick_until(&t, &k_parked, 600.0, SL_STATE_LOADED);
    CHECK(t.state == SL_STATE_LOADED);
    belts.seat_belts = 1;
    tick_until(&t, &belts, 1.0, SL_STATE_IDLE);
    CHECK(sl_turn_op_warning(&t, SL_OP_FUEL) == NULL);

    make_turn(&t, &log);
    make_sheet(&sheet, 0, 4000.0);
    sl_turn_set_loadsheet(&t, &sheet);
    sl_turn_start(&t, SL_OP_BIT(SL_OP_FUEL), &k_parked);
    sl_turn_set_time_factor(&t, 10);
    tick_until(&t, &belts, 30.0, SL_STATE_LOADED);
    CHECK(count_event(&log, "FUEL_SEAT_BELTS") == 0);
}

void test_turn(void)
{
    test_fuel_seat_belts();
    test_full_turnaround();
    test_instant_and_abort();
    test_blocked_and_session_start();
}
