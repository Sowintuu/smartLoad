/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "engine.h"
#include "load.h"

#include <math.h>
#include <string.h>

#define MAX_SIM_S (4 * 3600)

/* One cabin zone, one hold, A320-like wing + center tanks. */
static void make_layout(sl_layout *layout)
{
    memset(layout, 0, sizeof(*layout));
    layout->n_zones = 1;
    strcpy(layout->zones[0].name, "Cabin");
    layout->n_holds = 1;
    strcpy(layout->holds[0].name, "Cargo");
    layout->n_tanks = 3;
    strcpy(layout->tanks[0].name, "Left");
    layout->tanks[0].capacity_kg = 5000.0;
    strcpy(layout->tanks[1].name, "Center");
    layout->tanks[1].capacity_kg = 8000.0;
    layout->tanks[1].step = 1;
    strcpy(layout->tanks[2].name, "Right");
    layout->tanks[2].capacity_kg = 5000.0;
    layout->oew_kg = 40000.0;
}

static void make_sheet(sl_loadsheet *sheet, int pax, int bags,
                       double cargo, double fuel)
{
    memset(sheet, 0, sizeof(*sheet));
    sheet->pax = pax;
    sheet->pax_weight_kg = 84.0;
    sheet->bags = bags;
    sheet->bag_weight_kg = 15.0;
    sheet->cargo_kg = cargo;
    sheet->block_fuel_kg = fuel;
}

static void set_sheet(sl_engine *e, const sl_loadsheet *sheet)
{
    sl_load target;

    sl_load_distribute(sheet, &e->layout, &target);
    sl_engine_set_target(e, &target, sheet->pax_weight_kg,
                         sheet->bag_weight_kg);
}

/* Fuel ordered <= fuel on board <= ordered + maximum overfill. */
static int fuel_ok(double actual, double ordered, double before)
{
    double uplift = ordered - before;

    if (uplift <= 0.5) {
        return fabs(actual - ordered) < 0.01;
    }
    return actual >= ordered - 0.01
           && actual <= ordered + sl_engine_overfill_max(uplift) + 0.01;
}

static int same_load(const sl_engine *e)
{
    const sl_layout *l = &e->layout;

    return sl_load_pax(&e->current, l) == sl_load_pax(&e->target, l)
           && sl_load_bags(&e->current, l) == sl_load_bags(&e->target, l)
           && fabs(sl_load_cargo(&e->current, l)
                   - sl_load_cargo(&e->target, l)) < 0.01
           && fuel_ok(sl_load_fuel(&e->current, l),
                      sl_load_fuel(&e->target, l), 0.0);
}

static void test_split_and_distribute(void)
{
    double w3[3] = {1.0, 1.0, 1.0};
    double w0[2] = {0.0, 0.0};
    int out[3];
    sl_layout layout;
    sl_loadsheet sheet;
    sl_load target;
    int warn;

    sl_split_int(10, w3, 3, out);
    CHECK(out[0] + out[1] + out[2] == 10);
    CHECK(out[0] >= 3 && out[1] >= 3 && out[2] >= 3);
    sl_split_int(5, w0, 2, out);
    CHECK(out[0] + out[1] == 5);

    make_layout(&layout);
    make_sheet(&sheet, 150, 120, 1000.0, 7800.0);
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(warn == 0);
    CHECK(target.pax[0] == 150 && target.bags[0] == 120);
    CHECK(fabs(target.fuel_kg[0] - 3900.0) < 0.01);
    CHECK(fabs(target.fuel_kg[2] - 3900.0) < 0.01);
    CHECK(target.fuel_kg[1] == 0.0);

    sheet.block_fuel_kg = 12000.0;
    sl_load_distribute(&sheet, &layout, &target);
    CHECK(fabs(target.fuel_kg[0] - 5000.0) < 0.01);
    CHECK(fabs(target.fuel_kg[1] - 2000.0) < 0.01);

    sheet.block_fuel_kg = 20000.0;
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(warn & SL_DIST_FUEL_CLAMPED);
    CHECK(fabs(sl_load_fuel(&target, &layout) - 18000.0) < 0.01);

    /* Seats known: pax clamped and split by seats. */
    layout.n_zones = 2;
    layout.zones[0].seats = 30;
    layout.zones[1].seats = 90;
    sheet.pax = 200;
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(warn & SL_DIST_PAX_CLAMPED);
    CHECK(target.pax[0] == 30 && target.pax[1] == 90);

    /* Hold limits. */
    layout.n_holds = 2;
    layout.holds[0].max_kg = 1000.0;
    layout.holds[1].max_kg = 3000.0;
    sheet.bags = 0;
    sheet.cargo_kg = 2000.0;
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(!(warn & SL_DIST_HOLD_OVERLOAD));
    CHECK(fabs(target.cargo_kg[0] - 500.0) < 0.01);
    sheet.cargo_kg = 5000.0;
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(warn & SL_DIST_HOLD_OVERLOAD);

    /* Manual freight per hold. */
    sheet.manual_holds = 1;
    sheet.hold_cargo_kg[0] = 800.0;
    sheet.hold_cargo_kg[1] = 100.0;
    sl_load_distribute(&sheet, &layout, &target);
    CHECK(target.cargo_kg[0] == 800.0 && target.cargo_kg[1] == 100.0);
    sheet.manual_holds = 0;
}

static void test_distribution_modes(void)
{
    sl_layout layout;
    sl_loadsheet sheet;
    sl_load target;
    int warn;

    make_layout(&layout);
    layout.n_zones = 3;
    layout.zones[0].seats = 20;
    layout.zones[1].seats = 40;
    layout.zones[2].seats = 60;
    make_sheet(&sheet, 50, 0, 0.0, 0.0);

    sl_load_distribute(&sheet, &layout, &target);
    CHECK(target.pax[0] + target.pax[1] + target.pax[2] == 50);
    CHECK(target.pax[2] > target.pax[1] && target.pax[1] > target.pax[0]);

    sheet.distribution = SL_DIST_FRONT;
    sl_load_distribute(&sheet, &layout, &target);
    CHECK(target.pax[0] == 20 && target.pax[1] == 30 && target.pax[2] == 0);

    sheet.distribution = SL_DIST_REAR;
    sl_load_distribute(&sheet, &layout, &target);
    CHECK(target.pax[0] == 0 && target.pax[1] == 0 && target.pax[2] == 50);

    /* Random: same seed, same result; never above the seats. */
    sheet.distribution = SL_DIST_RANDOM;
    sheet.pax = 115;
    sheet.seed = 42;
    sl_load_distribute(&sheet, &layout, &target);
    CHECK(target.pax[0] + target.pax[1] + target.pax[2] == 115);
    CHECK(target.pax[0] <= 20 && target.pax[1] <= 40 && target.pax[2] <= 60);
    {
        sl_load again;
        sl_load_distribute(&sheet, &layout, &again);
        CHECK(memcmp(again.pax, target.pax, sizeof(again.pax)) == 0);
    }

    /* Manual: counts as given, above the seats clamped with a warning. */
    sheet.distribution = SL_DIST_MANUAL;
    sheet.pax = 70;
    sheet.zone_pax[0] = 25;
    sheet.zone_pax[1] = 40;
    sheet.zone_pax[2] = 5;
    warn = sl_load_distribute(&sheet, &layout, &target);
    CHECK(warn & SL_DIST_PAX_CLAMPED);
    CHECK(target.pax[0] == 20 && target.pax[1] == 40 && target.pax[2] == 5);
}

static void test_weights_and_limits(void)
{
    sl_layout layout;
    sl_loadsheet sheet;
    sl_load target;
    sl_limits lim;
    sl_weights w;

    make_layout(&layout);
    layout.mtow_kg = 75500.0;
    make_sheet(&sheet, 100, 100, 1000.0, 8000.0);
    sheet.taxi_fuel_kg = 200.0;
    sheet.trip_fuel_kg = 3000.0;
    sl_load_distribute(&sheet, &layout, &target);
    sl_weights_compute(&target, &layout, 84.0, 15.0, &sheet, &w);
    CHECK(w.payload == 100 * 84.0 + 100 * 15.0 + 1000.0);
    CHECK(w.zfw == 40000.0 + w.payload);
    CHECK(fabs(w.ramp - (w.zfw + 8000.0)) < 0.01);
    CHECK(fabs(w.tow - (w.ramp - 200.0)) < 0.01);
    CHECK(fabs(w.law - (w.tow - 3000.0)) < 0.01);

    /* Aircraft only: MTOW from the sim, no MZFW/MLW. */
    sl_limits_effective(&layout, NULL, &lim);
    CHECK(lim.mtow_kg == 75500.0 && lim.mzfw_kg == 0.0 && lim.seats == 0);
    CHECK(sl_limits_exceeded(&w, 100, &lim) == 0);

    /* The smaller known value wins. */
    sheet.mzfw_kg = 50000.0;
    sheet.mtow_kg = 60000.0;
    sheet.mlw_kg = 80000.0;
    sheet.max_pax = 90;
    sl_limits_effective(&layout, &sheet, &lim);
    CHECK(lim.mtow_kg == 60000.0 && lim.mzfw_kg == 50000.0);
    CHECK(lim.mlw_kg == 80000.0 && lim.seats == 90);
    CHECK(sl_limits_exceeded(&w, 100, &lim)
          == (SL_LIMIT_MZFW | SL_LIMIT_SEATS));
    sheet.mtow_kg = 50000.0;
    sl_limits_effective(&layout, &sheet, &lim);
    CHECK(sl_limits_exceeded(&w, 80, &lim) & SL_LIMIT_MTOW);

    /* MLW known (profile) but no trip fuel: landing weight unknown, no
     * MLW warning. */
    layout.mlw_kg = 40000.0;
    sheet.trip_fuel_kg = 0.0;
    sl_weights_compute(&target, &layout, 84.0, 15.0, &sheet, &w);
    sl_limits_effective(&layout, &sheet, &lim);
    CHECK(w.law == 0.0 && lim.mlw_kg == 40000.0);
    CHECK(!(sl_limits_exceeded(&w, 80, &lim) & SL_LIMIT_MLW));
}

typedef struct run_log {
    double pax_start;   /* first time pax left WAITING */
    double pax_done;
    double fuel_done;
    double cargo_done;
    int bags_before_boarding;  /* bags on board when boarding begins */
    double end;
} run_log;

static void run(sl_engine *e, double dt, run_log *log)
{
    sl_engine_inputs in = {0, 0, 0.0, 0, 0, 0};
    double t = 0.0;

    memset(log, 0, sizeof(*log));
    log->pax_start = -1.0;
    while (sl_engine_busy(e) && t < MAX_SIM_S) {
        int done = sl_engine_step(e, dt, &in);
        t += dt;
        if (log->pax_start < 0.0
            && e->ops[SL_OP_PAX].status != SL_OP_WAITING) {
            log->pax_start = t;
            log->bags_before_boarding = sl_load_bags(&e->current, &e->layout);
        }
        if (done & SL_OP_BIT(SL_OP_PAX)) {
            log->pax_done = t;
        }
        if (done & SL_OP_BIT(SL_OP_FUEL)) {
            log->fuel_done = t;
        }
        if (done & SL_OP_BIT(SL_OP_CARGO)) {
            log->cargo_done = t;
        }
    }
    log->end = t;
}

static void init_engine(sl_engine *e, const sl_engine_options *opt,
                        unsigned long long seed)
{
    sl_layout layout;

    make_layout(&layout);
    sl_engine_init(e, &layout, opt, seed);
}

static void test_realistic_sequence(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    run_log log;

    sl_engine_default_options(&opt);
    init_engine(&e, &opt, 42);
    make_sheet(&sheet, 150, 120, 1000.0, 7800.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    CHECK(sl_engine_eta(&e, SL_OP_FUEL) > 13 * 60);
    run(&e, 0.1, &log);

    CHECK(!sl_engine_busy(&e));
    CHECK(same_load(&e));
    /* Fuel: 13 min pumping + setup + ramp/taper. */
    CHECK(log.fuel_done > 13.5 * 60 && log.fuel_done < 17 * 60);
    /* Boarding starts after the boarding delay (fuel still running). */
    CHECK(fabs(log.pax_start - 600.0) < 1.0);
    /* 150 pax at 12-18/min with slow start and late pax. */
    CHECK(log.pax_done - log.pax_start > 8 * 60);
    CHECK(log.pax_done - log.pax_start < 20 * 60);
    /* The bags checked in early (all, or 80-97 %) before boarding; late bags
     * 1-4 min after the last passenger. */
    CHECK(log.bags_before_boarding <= (int)floor(120 * e.bags_checked_in));
    if (floor(120 * e.bags_checked_in) < 120) {
        CHECK(log.cargo_done >= log.pax_done + e.late_bags_delay - 1.0);
    }
    CHECK(sl_engine_progress(&e, SL_OP_PAX) == 1.0);
    CHECK(sl_engine_eta(&e, SL_OP_PAX) < 0.0);
}

/* Cargo does not always end with boarding (user feedback). */
static void test_cargo_end_varies(void)
{
    int before = 0;
    int after = 0;
    unsigned long long seed;

    for (seed = 1; seed <= 12; seed++) {
        sl_engine_options opt;
        sl_engine e;
        sl_loadsheet sheet;
        run_log log;

        sl_engine_default_options(&opt);
        init_engine(&e, &opt, seed);
        make_sheet(&sheet, 120, 120, 300.0, 0.0);
        set_sheet(&e, &sheet);
        sl_engine_start(&e, SL_OPS_ALL);
        run(&e, 0.5, &log);
        CHECK(same_load(&e));
        if (log.cargo_done < log.pax_done - 1.0) {
            before++;
        } else if (log.cargo_done > log.pax_done + 50.0) {
            after++;
        }
    }
    CHECK(before > 0 && after > 0);
}

static void test_sequence_options(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    run_log log;

    make_sheet(&sheet, 100, 0, 0.0, 7800.0);

    sl_engine_default_options(&opt);
    opt.fuel_with_pax = 0;
    init_engine(&e, &opt, 1);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    run(&e, 0.5, &log);
    CHECK(log.pax_start >= log.fuel_done);

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 1);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    run(&e, 0.5, &log);
    CHECK(log.pax_start <= 0.5);

    /* Without fuelling, boarding starts right away. */
    sl_engine_default_options(&opt);
    init_engine(&e, &opt, 1);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_PAX));
    run(&e, 0.5, &log);
    CHECK(log.pax_start <= 0.5);
    CHECK(sl_load_fuel(&e.current, &e.layout) == 0.0);
    CHECK(e.ops[SL_OP_FUEL].status == SL_OP_IDLE);
}

static void test_determinism_and_large_steps(void)
{
    sl_engine_options opt;
    sl_engine a;
    sl_engine b;
    sl_loadsheet sheet;
    run_log la;
    run_log lb;

    sl_engine_default_options(&opt);
    make_sheet(&sheet, 120, 100, 500.0, 6000.0);
    init_engine(&a, &opt, 7);
    init_engine(&b, &opt, 7);
    set_sheet(&a, &sheet);
    set_sheet(&b, &sheet);
    sl_engine_start(&a, SL_OPS_ALL);
    sl_engine_start(&b, SL_OPS_ALL);
    run(&a, 0.1, &la);
    run(&b, 0.1, &lb);
    CHECK(la.end == lb.end && la.pax_done == lb.pax_done);

    /* 10x time factor at 10 Hz = 1 s steps: same result, similar time. */
    init_engine(&b, &opt, 8);
    set_sheet(&b, &sheet);
    sl_engine_start(&b, SL_OPS_ALL);
    run(&b, 1.0, &lb);
    CHECK(same_load(&b));
    CHECK(fabs(lb.fuel_done - la.fuel_done) < 120.0);
}

/* Doors: closed doors block from the setup on; two doors board faster. */
static void test_doors(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_engine_inputs closed = {0, 0, 0.0, 1, 1, 0};
    sl_engine_inputs one = {0, 0, 1.0, 0, 0, 0};
    sl_engine_inputs two = {0, 0, 2.0, 0, 0, 0};
    sl_engine_inputs jetway = {0, 0, 1.0, 0, 0, 1};
    double eta_one;
    int i;

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 5);
    make_sheet(&sheet, 120, 60, 500.0, 0.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    for (i = 0; i < 3000; i++) {
        sl_engine_step(&e, 0.1, &closed);
    }
    CHECK(sl_load_pax(&e.current, &e.layout) == 0);
    CHECK(sl_load_cargo(&e.current, &e.layout) == 0.0);
    CHECK(e.ops[SL_OP_PAX].blocked != NULL
          && strcmp(e.ops[SL_OP_PAX].blocked, "waiting for door") == 0);
    CHECK(e.ops[SL_OP_CARGO].blocked != NULL);
    /* A closed door is no reason to keep "Finish now" from working. */
    CHECK(e.ops[SL_OP_PAX].status == SL_OP_SETUP);

    /* Doors open, jetway moving: passengers wait, cargo goes on. */
    sl_engine_step(&e, 0.1, &jetway);
    CHECK(e.ops[SL_OP_PAX].blocked != NULL
          && strcmp(e.ops[SL_OP_PAX].blocked, "waiting for jetway") == 0);
    CHECK(e.ops[SL_OP_CARGO].blocked == NULL);
    sl_engine_step(&e, 0.1, &one);
    CHECK(e.ops[SL_OP_PAX].blocked == NULL);
    eta_one = sl_engine_eta(&e, SL_OP_PAX);
    sl_engine_step(&e, 0.1, &two);
    CHECK(fabs(sl_engine_eta(&e, SL_OP_PAX) - eta_one / 2.0)
          < eta_one * 0.05);
    for (i = 0; i < 20000 && sl_engine_busy(&e); i++) {
        sl_engine_step(&e, 0.1, &two);
    }
    CHECK(same_load(&e));
}

/* Holds with their own loaders (bulk/ULD) work in parallel. */
static void test_hold_rates(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    double shared;

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 3);
    e.layout.n_holds = 2;
    e.layout.holds[0].max_kg = 1000.0;
    e.layout.holds[1].max_kg = 1000.0;
    make_sheet(&sheet, 0, 0, 3000.0, 0.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_CARGO));
    shared = sl_engine_eta(&e, SL_OP_CARGO) - opt.cargo_setup_s;
    CHECK(fabs(shared - 3000.0 * 60.0 / 300.0) < 1.0);

    e.layout.holds[0].rate_kg_min = 500.0;
    e.layout.holds[1].rate_kg_min = 500.0;
    CHECK(fabs(sl_engine_eta(&e, SL_OP_CARGO) - opt.cargo_setup_s
               - 3000.0 * 60.0 / 1000.0)
          < 1.0);

    /* Uneven holds: each loader at its own rate, the big hold decides. */
    sheet.manual_holds = 1;
    sheet.hold_cargo_kg[0] = 2500.0;
    sheet.hold_cargo_kg[1] = 500.0;
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_CARGO));
    CHECK(fabs(sl_engine_eta(&e, SL_OP_CARGO) - opt.cargo_setup_s
               - 2500.0 * 60.0 / 500.0)
          < 1.0);
    {
        sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
        int i;
        for (i = 0; i < 4000 && sl_engine_busy(&e); i++) {
            sl_engine_step(&e, 0.1, &none);
        }
        /* 2500 kg at 500 kg/min (+-20 % noise) plus setup: not faster */
        CHECK(e.run_time > opt.cargo_setup_s * 0.7 + 2500.0 * 60.0 / 600.0);
        CHECK(fabs(e.current.cargo_kg[0] - 2500.0) < 0.01);
    }
}

/* "Start" while loading must not restart a finished fuelling. */
static void test_add_keeps_done(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
    double fuel;
    int i;

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 4);
    make_sheet(&sheet, 400, 100, 0.0, 6000.0); /* boarding outlasts fuel */
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL) | SL_OP_BIT(SL_OP_PAX));
    for (i = 0; i < 20000 && e.ops[SL_OP_FUEL].status != SL_OP_DONE; i++) {
        sl_engine_step(&e, 0.1, &none);
    }
    fuel = sl_load_fuel(&e.current, &e.layout);
    CHECK(e.ops[SL_OP_PAX].status != SL_OP_DONE);
    sl_engine_add(&e, SL_OPS_ALL);
    CHECK(e.ops[SL_OP_FUEL].status == SL_OP_DONE);
    CHECK(e.ops[SL_OP_CARGO].status == SL_OP_WAITING); /* bags */
    for (i = 0; i < 100; i++) {
        sl_engine_step(&e, 0.1, &none);
    }
    CHECK(sl_load_fuel(&e.current, &e.layout) == fuel);
}

static void test_pause_block_finish(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_engine_inputs moving = {1, 0, 0.0, 0, 0, 0};
    sl_engine_inputs engines = {0, 1, 0.0, 0, 0, 0};
    sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
    double fuel;
    int pax;
    int i;

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 3);
    make_sheet(&sheet, 100, 50, 300.0, 5000.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    for (i = 0; i < 3000; i++) {
        sl_engine_step(&e, 0.1, &none);
    }
    fuel = sl_load_fuel(&e.current, &e.layout);
    pax = sl_load_pax(&e.current, &e.layout);
    CHECK(fuel > 0.0 && pax > 0);

    sl_engine_set_paused(&e, 1);
    for (i = 0; i < 1000; i++) {
        sl_engine_step(&e, 0.1, &none);
    }
    CHECK(sl_load_fuel(&e.current, &e.layout) == fuel);
    sl_engine_set_paused(&e, 0);

    for (i = 0; i < 1000; i++) {
        sl_engine_step(&e, 0.1, &moving);
    }
    CHECK(sl_load_fuel(&e.current, &e.layout) == fuel);
    CHECK(sl_load_pax(&e.current, &e.layout) == pax);
    CHECK(e.ops[SL_OP_PAX].blocked != NULL);

    for (i = 0; i < 1000; i++) {
        sl_engine_step(&e, 0.1, &engines);
    }
    CHECK(sl_load_fuel(&e.current, &e.layout) == fuel);
    CHECK(sl_load_pax(&e.current, &e.layout) > pax);
    CHECK(e.ops[SL_OP_FUEL].blocked != NULL);
    CHECK(e.ops[SL_OP_PAX].blocked == NULL);

    /* Blocked ops are not finished instantly either. */
    e.load_changed = 0;
    CHECK(!(sl_engine_finish(&e) & SL_OP_BIT(SL_OP_FUEL)));
    sl_engine_step(&e, 0.1, &none);
    CHECK(sl_engine_finish(&e) & SL_OP_BIT(SL_OP_FUEL));
    CHECK(e.load_changed);
    CHECK(same_load(&e));
    CHECK(!sl_engine_busy(&e));
}

static void test_target_change(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
    run_log log;
    int i;

    sl_engine_default_options(&opt);
    opt.parallel = 1;
    init_engine(&e, &opt, 5);
    make_sheet(&sheet, 150, 0, 0.0, 0.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OPS_ALL);
    for (i = 0; i < 4000 && sl_load_pax(&e.current, &e.layout) < 60; i++) {
        sl_engine_step(&e, 0.5, &none);
    }
    CHECK(sl_load_pax(&e.current, &e.layout) >= 60);

    /* Fewer pax than on board: some leave again. */
    sheet.pax = 40;
    set_sheet(&e, &sheet);
    CHECK(e.ops[SL_OP_PAX].direction == -1);
    run(&e, 0.5, &log);
    CHECK(sl_load_pax(&e.current, &e.layout) == 40);

    /* A finished op restarts while the engine is active. */
    sheet.block_fuel_kg = 1000.0;
    set_sheet(&e, &sheet);
    CHECK(e.ops[SL_OP_FUEL].status == SL_OP_WAITING);
    run(&e, 0.5, &log);
    CHECK(fuel_ok(sl_load_fuel(&e.current, &e.layout), 1000.0, 0.0));
}

static void test_fuel_overfill(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_load start;
    run_log log;
    double min_extra = 1e9;
    double max_extra = 0.0;
    int seed;

    CHECK(fabs(sl_engine_overfill_max(1000.0) - 25.0) < 1e-9);
    CHECK(sl_engine_overfill_max(100000.0) == 250.0);

    /* Always above the order, never more than the maximum overfill. */
    sl_engine_default_options(&opt);
    for (seed = 1; seed <= 30; seed++) {
        double fuel;
        init_engine(&e, &opt, (unsigned long long)seed);
        /* Exactly full wing tanks: the extra goes to the center tank. */
        make_sheet(&sheet, 0, 0, 0.0, 10000.0);
        set_sheet(&e, &sheet);
        sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
        CHECK(e.fuel_extra > 0.0);
        CHECK(sl_engine_finish(&e) != 0);
        fuel = sl_load_fuel(&e.current, &e.layout);
        CHECK(fuel_ok(fuel, 10000.0, 0.0));
        if (fuel - 10000.0 < min_extra) {
            min_extra = fuel - 10000.0;
        }
        if (fuel - 10000.0 > max_extra) {
            max_extra = fuel - 10000.0;
        }
        CHECK(fabs(e.current.fuel_kg[0] - 5000.0) < 0.01);
        CHECK(e.current.fuel_kg[1] > 0.0);
    }
    CHECK(min_extra > 0.0 && max_extra > min_extra);

    /* Never above the tank capacity. */
    init_engine(&e, &opt, 4);
    make_sheet(&sheet, 0, 0, 0.0, 18000.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
    run(&e, 1.0, &log);
    CHECK(fabs(sl_load_fuel(&e.current, &e.layout) - 18000.0) < 0.01);

    /* No overfill when defuelling or when switched off. */
    make_sheet(&sheet, 0, 0, 0.0, 9000.0);
    init_engine(&e, &opt, 5);
    sl_load_distribute(&sheet, &e.layout, &start);
    sl_engine_set_current(&e, &start);
    make_sheet(&sheet, 0, 0, 0.0, 6000.0);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
    CHECK(e.fuel_extra == 0.0);
    run(&e, 1.0, &log);
    CHECK(fabs(sl_load_fuel(&e.current, &e.layout) - 6000.0) < 0.01);

    opt.fuel_overfill = 0;
    init_engine(&e, &opt, 4);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
    run(&e, 1.0, &log);
    CHECK(fabs(sl_load_fuel(&e.current, &e.layout) - 6000.0) < 0.01);

    /* A changed order during fuelling keeps the overfill. */
    opt.fuel_overfill = 1;
    init_engine(&e, &opt, 6);
    set_sheet(&e, &sheet);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
    {
        double extra = e.fuel_extra;
        sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
        int i;
        for (i = 0; i < 2000; i++) {
            sl_engine_step(&e, 0.1, &none);
        }
        make_sheet(&sheet, 0, 0, 0.0, 7000.0);
        set_sheet(&e, &sheet);
        CHECK(e.fuel_extra == extra);
        run(&e, 1.0, &log);
        CHECK(fabs(sl_load_fuel(&e.current, &e.layout) - 7000.0 - extra)
              < 0.01);
    }
}

static void test_unloading(void)
{
    sl_engine_options opt;
    sl_engine e;
    sl_loadsheet sheet;
    sl_load full;
    sl_load empty;
    sl_engine_inputs none = {0, 0, 0.0, 0, 0, 0};
    run_log log;
    int i;

    sl_engine_default_options(&opt);
    init_engine(&e, &opt, 9);
    make_sheet(&sheet, 150, 120, 1000.0, 9000.0);
    sl_load_distribute(&sheet, &e.layout, &full);
    sl_engine_set_current(&e, &full);

    /* Deboard: payload to zero, fuel stays. */
    empty = full;
    memset(empty.pax, 0, sizeof(empty.pax));
    memset(empty.bags, 0, sizeof(empty.bags));
    memset(empty.cargo_kg, 0, sizeof(empty.cargo_kg));
    sl_engine_set_target(&e, &empty, 84.0, 15.0);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_PAX) | SL_OP_BIT(SL_OP_CARGO));
    CHECK(e.ops[SL_OP_PAX].direction == -1);
    for (i = 0; i < 20000; i++) {
        sl_engine_step(&e, 0.1, &none);
        if (e.current.bags[0] > 0) {
            /* Freight stays until all bags are out. */
            CHECK(fabs(e.current.cargo_kg[0] - 1000.0) < 0.01);
        }
        if (!sl_engine_busy(&e)) {
            break;
        }
    }
    CHECK(sl_load_pax(&e.current, &e.layout) == 0);
    CHECK(sl_load_cargo(&e.current, &e.layout) == 0.0);
    CHECK(fabs(sl_load_fuel(&e.current, &e.layout) - 9000.0) < 0.01);

    /* Sequential: no bag leaves before the last passenger. */
    opt.unload_parallel = 0;
    init_engine(&e, &opt, 10);
    sl_engine_set_current(&e, &full);
    sl_engine_set_target(&e, &empty, 84.0, 15.0);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_PAX) | SL_OP_BIT(SL_OP_CARGO));
    /* The cargo ETA includes the deboarding. */
    CHECK(sl_engine_eta(&e, SL_OP_CARGO) > sl_engine_eta(&e, SL_OP_PAX));
    for (i = 0; i < 20000 && sl_engine_busy(&e); i++) {
        sl_engine_step(&e, 0.1, &none);
        if (sl_load_pax(&e.current, &e.layout) > 0) {
            CHECK(sl_load_bags(&e.current, &e.layout) == 120);
        }
    }
    CHECK(sl_load_bags(&e.current, &e.layout) == 0);
    opt.unload_parallel = 1;
    init_engine(&e, &opt, 9);

    /* Defuel: center tank first. */
    sheet.block_fuel_kg = 12000.0;
    sl_load_distribute(&sheet, &e.layout, &full);
    CHECK(full.fuel_kg[1] > 0.0);
    sheet.block_fuel_kg = 6000.0;
    sl_load_distribute(&sheet, &e.layout, &empty);
    sl_engine_set_current(&e, &full);
    sl_engine_set_target(&e, &empty, 84.0, 15.0);
    sl_engine_start(&e, SL_OP_BIT(SL_OP_FUEL));
    for (i = 0; i < 2000; i++) {
        sl_engine_step(&e, 0.1, &none);
    }
    CHECK(e.current.fuel_kg[1] < full.fuel_kg[1]);
    CHECK(fabs(e.current.fuel_kg[0] - 5000.0) < 0.01);
    run(&e, 0.1, &log);
    CHECK(fabs(e.current.fuel_kg[0] - 3000.0) < 0.01);
    CHECK(e.current.fuel_kg[1] < 0.01);
}

void test_engine(void)
{
    test_split_and_distribute();
    test_distribution_modes();
    test_doors();
    test_hold_rates();
    test_cargo_end_varies();
    test_add_keeps_done();
    test_weights_and_limits();
    test_realistic_sequence();
    test_sequence_options();
    test_determinism_and_large_steps();
    test_pause_block_finish();
    test_target_change();
    test_fuel_overfill();
    test_unloading();
}
