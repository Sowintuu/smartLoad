/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "engine.h"

#include <math.h>
#include <string.h>

#define FUEL_EPS_KG 0.5
#define CARGO_EPS_KG 0.5
#define FUEL_RAMP_S 30.0     /* pump ramp-up after connecting */
#define FUEL_TAPER_S 15.0    /* slow down this long before the target */
#define FUEL_TAPER_MIN 0.3
/* Share of the bags checked in before boarding (per flight), and when the
 * late bags of the last passengers reach the aircraft: then cargo ends
 * sometimes before, sometimes after boarding. */
#define ALL_BAGS_EARLY_SHARE 0.4  /* flights without late bags */
#define BAGS_CHECKED_IN_MIN 0.80
#define BAGS_CHECKED_IN_MAX 0.97
#define LATE_BAGS_DELAY_S 60.0, 240.0
#define NOISE_PERIOD_S 60.0
#define OVERFILL_SHARE 0.005  /* of the uplift */
#define OVERFILL_BASE_KG 20.0
#define OVERFILL_MAX_KG 250.0

static const char *const k_blocked_moving = "aircraft moving";
static const char *const k_blocked_engines = "engines running";
static const char *const k_blocked_door = "waiting for door";
static const char *const k_blocked_jetway = "waiting for jetway";

void sl_engine_default_options(sl_engine_options *opt)
{
    opt->parallel = 0;
    opt->fuel_with_pax = 1;
    opt->unload_parallel = 1;
    opt->boarding_delay_s = 600.0;
    opt->doors = 1;
    opt->board_rate_min = 12.0;
    opt->board_rate_max = 18.0;
    opt->deboard_rate_min = 18.0;
    opt->deboard_rate_max = 25.0;
    opt->fuel_rate_kg_min = 600.0;
    opt->freight_rate_kg_min = 300.0;
    opt->bag_rate_min = 20.0;
    opt->pax_setup_s = 30.0;
    opt->cargo_setup_s = 60.0;
    opt->fuel_setup_s = 90.0;
    opt->block_fuel_engines = 1;
    opt->fuel_overfill = 1;
}

const char *sl_op_kind_name(sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        return "pax";
    case SL_OP_CARGO:
        return "cargo";
    case SL_OP_FUEL:
        return "fuel";
    default:
        return "?";
    }
}

const char *sl_op_status_name(sl_op_status status)
{
    switch (status) {
    case SL_OP_IDLE:
        return "idle";
    case SL_OP_WAITING:
        return "waiting";
    case SL_OP_SETUP:
        return "setup";
    case SL_OP_RUNNING:
        return "running";
    case SL_OP_DONE:
        return "done";
    }
    return "?";
}

/* ---- amounts ------------------------------------------------------------ */

static int pax_diff(const sl_engine *e)
{
    return sl_load_pax(&e->target, &e->layout)
           - sl_load_pax(&e->current, &e->layout);
}

static int bags_diff(const sl_engine *e)
{
    return sl_load_bags(&e->target, &e->layout)
           - sl_load_bags(&e->current, &e->layout);
}

static double freight_diff(const sl_engine *e)
{
    return sl_load_cargo(&e->target, &e->layout)
           - sl_load_cargo(&e->current, &e->layout);
}

static double goal_fuel(const sl_engine *e)
{
    double sum = 0.0;
    int i;

    for (i = 0; i < e->layout.n_tanks; i++) {
        sum += e->fuel_goal[i];
    }
    return sum;
}

static double fuel_diff(const sl_engine *e)
{
    return goal_fuel(e) - sl_load_fuel(&e->current, &e->layout);
}

double sl_engine_overfill_max(double uplift_kg)
{
    double max = OVERFILL_SHARE * uplift_kg + OVERFILL_BASE_KG;

    return max > OVERFILL_MAX_KG ? OVERFILL_MAX_KG : max;
}

/* Fuel goal = target, plus the overfill distributed like normal fuel. */
static void update_fuel_goal(sl_engine *e)
{
    int i;

    if (e->fuel_extra <= 0.0) {
        for (i = 0; i < SL_MAX_TANKS; i++) {
            e->fuel_goal[i] = e->target.fuel_kg[i];
        }
        return;
    }
    sl_load_distribute_fuel(sl_load_fuel(&e->target, &e->layout)
                                + e->fuel_extra,
                            &e->layout, e->fuel_goal);
}

/* Draws the overfill when fuel will be added, else none. */
static void draw_overfill(sl_engine *e)
{
    double uplift = sl_load_fuel(&e->target, &e->layout)
                    - sl_load_fuel(&e->current, &e->layout);

    e->fuel_extra = 0.0;
    if (e->opt.fuel_overfill && uplift >= FUEL_EPS_KG) {
        e->fuel_extra =
            sl_rng_range(&e->rng, 0.2, 1.0) * sl_engine_overfill_max(uplift);
    }
    update_fuel_goal(e);
}

double sl_engine_remaining(const sl_engine *e, sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        return fabs((double)pax_diff(e));
    case SL_OP_CARGO: {
        double f = fabs(freight_diff(e));
        return fabs((double)bags_diff(e)) * e->bag_weight_kg
               + (f < CARGO_EPS_KG ? 0.0 : f);
    }
    case SL_OP_FUEL: {
        double f = fabs(fuel_diff(e));
        return f < FUEL_EPS_KG ? 0.0 : f;
    }
    default:
        return 0.0;
    }
}

static int op_complete(const sl_engine *e, sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        return pax_diff(e) == 0;
    case SL_OP_CARGO:
        return bags_diff(e) == 0 && fabs(freight_diff(e)) < CARGO_EPS_KG;
    case SL_OP_FUEL:
        return fabs(fuel_diff(e)) < FUEL_EPS_KG;
    default:
        return 1;
    }
}

/* Makes the parts of current that belong to an op equal to the target. */
static void snap(sl_engine *e, sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        memcpy(e->current.pax, e->target.pax, sizeof(e->current.pax));
        break;
    case SL_OP_CARGO:
        memcpy(e->current.bags, e->target.bags, sizeof(e->current.bags));
        memcpy(e->current.cargo_kg, e->target.cargo_kg,
               sizeof(e->current.cargo_kg));
        break;
    case SL_OP_FUEL:
        memcpy(e->current.fuel_kg, e->fuel_goal,
               sizeof(e->current.fuel_kg));
        break;
    default:
        break;
    }
    e->load_changed = 1;
}

static int sign_of(double v)
{
    return v > 0.0 ? 1 : (v < 0.0 ? -1 : 0);
}

static int op_direction(const sl_engine *e, sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        return sign_of(pax_diff(e));
    case SL_OP_CARGO:
        return sign_of(bags_diff(e) * e->bag_weight_kg + freight_diff(e));
    case SL_OP_FUEL:
        return sign_of(fuel_diff(e));
    default:
        return 0;
    }
}

/* ---- setup -------------------------------------------------------------- */

void sl_engine_init(sl_engine *e, const sl_layout *layout,
                    const sl_engine_options *opt, unsigned long long seed)
{
    memset(e, 0, sizeof(*e));
    e->layout = *layout;
    e->opt = *opt;
    if (e->opt.doors < 1) {
        e->opt.doors = 1;
    }
    e->door_factor = e->opt.doors;
    e->pax_weight_kg = 84.0;
    e->bag_weight_kg = 15.0;
    e->freight_noise = 1.0;
    sl_rng_seed(&e->rng, seed);
    update_fuel_goal(e);
}

void sl_engine_set_current(sl_engine *e, const sl_load *current)
{
    e->current = *current;
}

static void refresh_op(sl_engine *e, sl_op_kind kind)
{
    sl_op *op = &e->ops[kind];

    op->direction = op_direction(e, kind);
    op->initial_remaining = sl_engine_remaining(e, kind);
}

void sl_engine_set_target(sl_engine *e, const sl_load *target,
                          double pax_weight_kg, double bag_weight_kg)
{
    int k;

    e->target = *target;
    e->pax_weight_kg = pax_weight_kg;
    e->bag_weight_kg = bag_weight_kg;
    {
        /* Keep the overfill of a running fuelling, redraw otherwise. */
        sl_op_status fs = e->ops[SL_OP_FUEL].status;
        double uplift = sl_load_fuel(target, &e->layout)
                        - sl_load_fuel(&e->current, &e->layout);
        if (fs == SL_OP_IDLE) {
            e->fuel_extra = 0.0;
            update_fuel_goal(e);
        } else if (uplift < FUEL_EPS_KG) {
            e->fuel_extra = 0.0;
            update_fuel_goal(e);
        } else if (e->fuel_extra <= 0.0 || fs == SL_OP_DONE) {
            draw_overfill(e);
        } else {
            update_fuel_goal(e);
        }
    }
    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op *op = &e->ops[k];
        int old_direction = op->direction;
        if (op->status == SL_OP_IDLE) {
            continue;
        }
        if (op->status == SL_OP_DONE) {
            if (e->active && !op_complete(e, (sl_op_kind)k)) {
                memset(op, 0, sizeof(*op));
                op->status = SL_OP_WAITING;
                refresh_op(e, (sl_op_kind)k);
            }
            continue;
        }
        refresh_op(e, (sl_op_kind)k);
        /* Reversed direction (e.g. fewer pax): crew restarts. */
        if (op->status == SL_OP_RUNNING && op->direction != 0
            && old_direction != 0 && op->direction != old_direction) {
            op->status = SL_OP_WAITING;
        }
    }
}

void sl_engine_start(sl_engine *e, int mask)
{
    int k;

    e->active = 1;
    e->paused = 0;
    e->run_time = 0.0;
    e->bags_checked_in =
        sl_rng_uniform(&e->rng) < ALL_BAGS_EARLY_SHARE
            ? 1.0
            : sl_rng_range(&e->rng, BAGS_CHECKED_IN_MIN,
                           BAGS_CHECKED_IN_MAX);
    e->late_bags_delay = sl_rng_range(&e->rng, LATE_BAGS_DELAY_S);
    e->pax_done_at = -1.0;
    if (mask & SL_OP_BIT(SL_OP_FUEL)) {
        draw_overfill(e);
    } else {
        e->fuel_extra = 0.0;
        update_fuel_goal(e);
    }
    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op *op = &e->ops[k];
        memset(op, 0, sizeof(*op));
        if (!(mask & SL_OP_BIT(k))) {
            op->status = SL_OP_IDLE;
            continue;
        }
        refresh_op(e, (sl_op_kind)k);
        if (op_complete(e, (sl_op_kind)k)) {
            snap(e, (sl_op_kind)k);
            op->status = SL_OP_DONE;
        } else {
            op->status = SL_OP_WAITING;
        }
    }
}

void sl_engine_add(sl_engine *e, int mask)
{
    int k;

    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op *op = &e->ops[k];
        /* Only operations that did not run: restarting a finished fuelling
         * would draw a new overfill and pump the old one back out. */
        if (!(mask & SL_OP_BIT(k)) || op->status != SL_OP_IDLE) {
            continue;
        }
        if (k == SL_OP_FUEL) {
            draw_overfill(e);
        }
        memset(op, 0, sizeof(*op));
        refresh_op(e, (sl_op_kind)k);
        if (op_complete(e, (sl_op_kind)k)) {
            snap(e, (sl_op_kind)k);
            op->status = SL_OP_DONE;
        } else {
            op->status = SL_OP_WAITING;
        }
    }
}

void sl_engine_stop(sl_engine *e)
{
    int k;

    e->active = 0;
    e->paused = 0;
    for (k = 0; k < SL_OP_COUNT; k++) {
        memset(&e->ops[k], 0, sizeof(e->ops[k]));
    }
}

void sl_engine_set_paused(sl_engine *e, int paused)
{
    e->paused = paused != 0;
}

int sl_engine_busy(const sl_engine *e)
{
    int k;

    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op_status s = e->ops[k].status;
        if (s == SL_OP_WAITING || s == SL_OP_SETUP || s == SL_OP_RUNNING) {
            return 1;
        }
    }
    return 0;
}

/* ---- sequencing --------------------------------------------------------- */

static int fuel_loading(const sl_engine *e)
{
    const sl_op *fuel = &e->ops[SL_OP_FUEL];

    return fuel->direction > 0
           && (fuel->status == SL_OP_WAITING || fuel->status == SL_OP_SETUP
               || fuel->status == SL_OP_RUNNING);
}

static int may_start(const sl_engine *e, sl_op_kind kind)
{
    const sl_op *pax = &e->ops[SL_OP_PAX];

    if (kind == SL_OP_CARGO && e->ops[kind].direction < 0
        && !e->opt.unload_parallel && pax->direction < 0
        && (pax->status == SL_OP_WAITING || pax->status == SL_OP_SETUP
            || pax->status == SL_OP_RUNNING)) {
        return 0; /* holds after the passengers */
    }
    if (kind != SL_OP_PAX || e->ops[kind].direction < 0 || e->opt.parallel
        || !fuel_loading(e)) {
        return 1;
    }
    /* Boarding while fuelling. */
    return e->opt.fuel_with_pax && e->run_time >= e->opt.boarding_delay_s;
}

static double setup_time(const sl_engine *e, sl_op_kind kind)
{
    switch (kind) {
    case SL_OP_PAX:
        return e->opt.pax_setup_s;
    case SL_OP_CARGO:
        return e->opt.cargo_setup_s;
    case SL_OP_FUEL:
        return e->opt.fuel_setup_s;
    default:
        return 0.0;
    }
}

static double pax_rate_mean(const sl_engine *e, int direction)
{
    return direction < 0
               ? 0.5 * (e->opt.deboard_rate_min + e->opt.deboard_rate_max)
               : 0.5 * (e->opt.board_rate_min + e->opt.board_rate_max);
}

static void begin_setup(sl_engine *e, sl_op_kind kind)
{
    sl_op *op = &e->ops[kind];

    op->status = SL_OP_SETUP;
    op->setup_left = setup_time(e, kind) * sl_rng_range(&e->rng, 0.7, 1.3);
    op->run_time = 0.0;
    switch (kind) {
    case SL_OP_PAX:
        op->rate = op->direction < 0
                       ? sl_rng_range(&e->rng, e->opt.deboard_rate_min,
                                      e->opt.deboard_rate_max)
                       : sl_rng_range(&e->rng, e->opt.board_rate_min,
                                      e->opt.board_rate_max);
        op->next_event =
            sl_rng_exp(&e->rng, 60.0 / (op->rate * e->door_factor));
        break;
    case SL_OP_CARGO:
        /* freight rates per hold: hold_rates() */
        op->next_event = sl_rng_exp(&e->rng, 60.0 / e->opt.bag_rate_min);
        break;
    case SL_OP_FUEL:
        op->rate = e->opt.fuel_rate_kg_min;
        break;
    default:
        break;
    }
}

/* ---- moving things ------------------------------------------------------ */

/*
 * Picks a part (zone or hold) at random, weighted by how much it still
 * needs in the given direction. Returns -1 if none.
 */
static int pick_part(sl_engine *e, const int *cur, const int *tgt, int n,
                     int direction)
{
    double total = 0.0;
    double r;
    int i;

    for (i = 0; i < n; i++) {
        int need = (tgt[i] - cur[i]) * direction;
        if (need > 0) {
            total += need;
        }
    }
    if (total <= 0.0) {
        return -1;
    }
    r = sl_rng_uniform(&e->rng) * total;
    for (i = 0; i < n; i++) {
        int need = (tgt[i] - cur[i]) * direction;
        if (need > 0) {
            if (r < need) {
                return i;
            }
            r -= need;
        }
    }
    return n - 1;
}

static double boarding_factor(const sl_op *op, double remaining)
{
    double p;

    if (op->direction < 0 || op->initial_remaining <= 0.0) {
        return 1.0;
    }
    p = 1.0 - remaining / op->initial_remaining;
    if (p < 0.1) {
        return 0.6; /* priority boarding, slow start */
    }
    if (p >= 0.95) {
        return 0.4; /* late passengers */
    }
    return 1.0;
}

static void run_pax(sl_engine *e, double dt)
{
    sl_op *op = &e->ops[SL_OP_PAX];
    double t = dt;

    while (t > 0.0) {
        int dir = sign_of(pax_diff(e));
        int zone;
        double mean;

        if (dir == 0) {
            return;
        }
        if (op->next_event > t) {
            op->next_event -= t;
            return;
        }
        t -= op->next_event;
        zone = pick_part(e, e->current.pax, e->target.pax,
                         e->layout.n_zones, dir);
        if (zone < 0) {
            return;
        }
        e->current.pax[zone] += dir;
        e->load_changed = 1;
        mean = 60.0 / (op->rate * e->door_factor
                       * boarding_factor(op, fabs((double)pax_diff(e))));
        op->next_event = sl_rng_exp(&e->rng, mean);
    }
}

/* s until the late bags arrive: 0 = all bags there, < 0 = boarding runs. */
static double late_bags_wait(const sl_engine *e)
{
    const sl_op *pax = &e->ops[SL_OP_PAX];

    if (pax->direction <= 0) {
        return 0.0;
    }
    if (pax->status == SL_OP_WAITING || pax->status == SL_OP_SETUP
        || pax->status == SL_OP_RUNNING) {
        return -1.0;
    }
    if (pax->status == SL_OP_DONE && e->pax_done_at >= 0.0) {
        double left = e->pax_done_at + e->late_bags_delay - e->run_time;
        return left > 0.0 ? left : 0.0;
    }
    return 0.0;
}

/* Bags that may be loaded now: the late ones come after boarding. */
static int bags_available(const sl_engine *e)
{
    int target = sl_load_bags(&e->target, &e->layout);
    double share = late_bags_wait(e) != 0.0 ? e->bags_checked_in : 1.0;

    return (int)floor(target * share + 1e-9);
}

static void mark_done(sl_engine *e, sl_op_kind kind)
{
    snap(e, kind);
    e->ops[kind].status = SL_OP_DONE;
    if (kind == SL_OP_PAX) {
        e->pax_done_at = e->run_time;
    }
}

/*
 * Freight rate of each hold in kg/s (direction +1 load, -1 unload): a hold
 * with its own loader (profile: bulk/ULD) works at that rate, the others
 * share one loader at the option rate, split by what they still need.
 */
static void hold_rates(const sl_engine *e, int direction, double *rate)
{
    double shared_need = 0.0;
    int i;

    for (i = 0; i < e->layout.n_holds; i++) {
        double need = (e->target.cargo_kg[i] - e->current.cargo_kg[i])
                      * direction;
        if (need > 0.0 && e->layout.holds[i].rate_kg_min <= 0.0) {
            shared_need += need;
        }
    }
    for (i = 0; i < e->layout.n_holds; i++) {
        double need = (e->target.cargo_kg[i] - e->current.cargo_kg[i])
                      * direction;
        if (need <= 0.0) {
            rate[i] = 0.0;
        } else if (e->layout.holds[i].rate_kg_min > 0.0) {
            rate[i] = e->layout.holds[i].rate_kg_min / 60.0;
        } else {
            rate[i] = e->opt.freight_rate_kg_min / 60.0 * need / shared_need;
        }
    }
}

/* Seconds until all freight is moved (without noise). */
static double freight_time(const sl_engine *e)
{
    double rate[SL_MAX_HOLDS];
    double longest = 0.0;
    int direction = sign_of(freight_diff(e));
    int i;

    if (direction == 0) {
        return 0.0;
    }
    hold_rates(e, direction, rate);
    for (i = 0; i < e->layout.n_holds; i++) {
        double need = fabs(e->target.cargo_kg[i] - e->current.cargo_kg[i]);
        if (rate[i] > 0.0 && need / rate[i] > longest) {
            longest = need / rate[i];
        }
    }
    return longest;
}

/*
 * Moves freight for up to t seconds, every hold at its rate. Returns the
 * time used: t, or less if all holds are done earlier (0 = nothing to do).
 */
static double move_freight(sl_engine *e, double t, int direction)
{
    double rate[SL_MAX_HOLDS];
    double used = 0.0;
    int i;

    hold_rates(e, direction, rate);
    for (i = 0; i < e->layout.n_holds; i++) {
        double need = (e->target.cargo_kg[i] - e->current.cargo_kg[i])
                      * direction;
        double r = rate[i] * e->freight_noise;
        double amount;
        if (r <= 0.0) {
            continue;
        }
        amount = need < r * t ? need : r * t;
        e->current.cargo_kg[i] += direction * amount;
        if (amount / r > used) {
            used = amount / r;
        }
    }
    if (used > 0.0) {
        e->load_changed = 1;
    }
    return used;
}

static void run_cargo(sl_engine *e, double dt)
{
    sl_op *op = &e->ops[SL_OP_CARGO];
    double t = dt;

    e->noise_left -= dt;
    if (e->noise_left <= 0.0) {
        e->freight_noise = sl_rng_range(&e->rng, 0.8, 1.2);
        e->noise_left = NOISE_PERIOD_S;
    }

    while (t > 1e-9) {
        int bags = bags_diff(e);
        double freight = freight_diff(e);
        int freight_dir = fabs(freight) < CARGO_EPS_KG ? 0 : sign_of(freight);
        int bag_dir = sign_of(bags);

        /* Unloading: bags first. Loading: freight first, bags last. */
        if (bag_dir < 0 || (bag_dir > 0 && freight_dir <= 0)) {
            int hold;
            if (bag_dir > 0
                && sl_load_bags(&e->current, &e->layout)
                       >= bags_available(e)) {
                return; /* waiting for bags of late passengers */
            }
            if (op->next_event > t) {
                op->next_event -= t;
                return;
            }
            t -= op->next_event;
            hold = pick_part(e, e->current.bags, e->target.bags,
                             e->layout.n_holds, bag_dir);
            if (hold < 0) {
                return;
            }
            e->current.bags[hold] += bag_dir;
            e->load_changed = 1;
            op->next_event = sl_rng_exp(&e->rng, 60.0 / e->opt.bag_rate_min);
        } else if (freight_dir != 0) {
            double used = move_freight(e, t, freight_dir);
            if (used <= 0.0) {
                return;
            }
            t -= used;
        } else {
            return;
        }
    }
}

/* Moves amount kg of fuel in direction, tank sequence step by step. */
static void move_fuel(sl_engine *e, double amount, int direction)
{
    int max_step = 0;
    int i;
    int s;

    for (i = 0; i < e->layout.n_tanks; i++) {
        if (e->layout.tanks[i].step > max_step) {
            max_step = e->layout.tanks[i].step;
        }
    }
    for (s = 0; s <= max_step && amount > 0.0; s++) {
        /* Fuel in: first step first. Fuel out: last step first. */
        int step = direction > 0 ? s : max_step - s;
        double need_sum = 0.0;
        double take;
        for (i = 0; i < e->layout.n_tanks; i++) {
            double need = (e->fuel_goal[i] - e->current.fuel_kg[i])
                          * direction;
            if (e->layout.tanks[i].step == step && need > 0.0) {
                need_sum += need;
            }
        }
        if (need_sum <= 0.0) {
            continue;
        }
        take = amount < need_sum ? amount : need_sum;
        for (i = 0; i < e->layout.n_tanks; i++) {
            double need = (e->fuel_goal[i] - e->current.fuel_kg[i])
                          * direction;
            if (e->layout.tanks[i].step == step && need > 0.0) {
                e->current.fuel_kg[i] += direction * take * need / need_sum;
            }
        }
        amount -= take;
    }
    e->load_changed = 1;
}

static void run_fuel(sl_engine *e, double dt)
{
    sl_op *op = &e->ops[SL_OP_FUEL];
    double diff = fuel_diff(e);
    double remaining = fabs(diff);
    double rate = op->rate / 60.0;
    double ramp;
    double taper;
    double amount;

    if (remaining < FUEL_EPS_KG || rate <= 0.0) {
        return;
    }
    op->run_time += dt;
    ramp = op->run_time / FUEL_RAMP_S;
    if (ramp > 1.0) {
        ramp = 1.0;
    }
    taper = remaining / (rate * FUEL_TAPER_S);
    if (taper > 1.0) {
        taper = 1.0;
    } else if (taper < FUEL_TAPER_MIN) {
        taper = FUEL_TAPER_MIN;
    }
    amount = rate * ramp * taper * dt;
    if (amount > remaining) {
        amount = remaining;
    }
    move_fuel(e, amount, sign_of(diff));
}

/* ---- stepping ----------------------------------------------------------- */

static void update_blocked(sl_engine *e, const sl_engine_inputs *in)
{
    int k;

    for (k = 0; k < SL_OP_COUNT; k++) {
        e->ops[k].blocked = NULL;
        if (in != NULL && in->moving) {
            e->ops[k].blocked = k_blocked_moving;
        }
    }
    if (in != NULL && in->engines_running && e->opt.block_fuel_engines
        && e->ops[SL_OP_FUEL].blocked == NULL) {
        e->ops[SL_OP_FUEL].blocked = k_blocked_engines;
    }
    if (in == NULL) {
        return;
    }
    if (in->pax_door_factor > 0.0) {
        e->door_factor = in->pax_door_factor;
    }
    /* Doors are requested while an operation waits, so they only block
     * from the setup on (no deadlock with "open when needed"). */
    for (k = 0; k < SL_OP_FUEL; k++) {
        sl_op *op = &e->ops[k];
        int closed = k == SL_OP_PAX ? in->pax_doors_closed
                                    : in->cargo_doors_closed;
        int jetway = k == SL_OP_PAX && in->pax_wait_jetway;
        if ((closed || jetway) && op->blocked == NULL
            && (op->status == SL_OP_SETUP || op->status == SL_OP_RUNNING)) {
            op->blocked = jetway ? k_blocked_jetway : k_blocked_door;
        }
    }
}

int sl_engine_step(sl_engine *e, double dt, const sl_engine_inputs *in)
{
    int done = 0;
    int k;

    update_blocked(e, in);
    if (!e->active || e->paused || dt <= 0.0) {
        return 0;
    }
    e->run_time += dt;

    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op *op = &e->ops[k];
        sl_op_kind kind = (sl_op_kind)k;
        double t = dt;

        if (op->status == SL_OP_IDLE || op->status == SL_OP_DONE) {
            continue;
        }
        if (op_complete(e, kind)) {
            mark_done(e, kind);
            done |= SL_OP_BIT(k);
            continue;
        }
        if (op->blocked != NULL) {
            continue;
        }
        if (op->status == SL_OP_WAITING) {
            if (!may_start(e, kind)) {
                continue;
            }
            refresh_op(e, kind);
            begin_setup(e, kind);
        }
        if (op->status == SL_OP_SETUP) {
            if (op->setup_left > t) {
                op->setup_left -= t;
                continue;
            }
            t -= op->setup_left;
            op->setup_left = 0.0;
            op->status = SL_OP_RUNNING;
        }
        switch (kind) {
        case SL_OP_PAX:
            run_pax(e, t);
            break;
        case SL_OP_CARGO:
            run_cargo(e, t);
            break;
        case SL_OP_FUEL:
            run_fuel(e, t);
            break;
        default:
            break;
        }
        if (op_complete(e, kind)) {
            mark_done(e, kind);
            done |= SL_OP_BIT(k);
        }
    }
    return done;
}

int sl_engine_finish(sl_engine *e)
{
    int done = 0;
    int k;

    for (k = 0; k < SL_OP_COUNT; k++) {
        sl_op *op = &e->ops[k];
        if (op->blocked == NULL
            && (op->status == SL_OP_WAITING || op->status == SL_OP_SETUP
                || op->status == SL_OP_RUNNING)) {
            snap(e, (sl_op_kind)k);
            op->status = SL_OP_DONE;
            done |= SL_OP_BIT(k);
        }
    }
    return done;
}

/* ---- progress and ETA --------------------------------------------------- */

double sl_engine_progress(const sl_engine *e, sl_op_kind kind)
{
    const sl_op *op = &e->ops[kind];
    double p;

    if (op->status == SL_OP_DONE) {
        return 1.0;
    }
    if (op->status == SL_OP_IDLE || op->initial_remaining <= 0.0) {
        return 0.0;
    }
    p = 1.0 - sl_engine_remaining(e, kind) / op->initial_remaining;
    return p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p);
}

/* Time to finish the work itself, without setup and waiting. */
static double work_time(const sl_engine *e, sl_op_kind kind)
{
    const sl_op *op = &e->ops[kind];

    switch (kind) {
    case SL_OP_PAX: {
        double rate = op->status == SL_OP_SETUP || op->status == SL_OP_RUNNING
                          ? op->rate
                          : pax_rate_mean(e, op->direction);
        return fabs((double)pax_diff(e)) * 60.0 / (rate * e->door_factor);
    }
    case SL_OP_CARGO: {
        return freight_time(e)
               + fabs((double)bags_diff(e)) * 60.0 / e->opt.bag_rate_min;
    }
    case SL_OP_FUEL: {
        double ramp_left = FUEL_RAMP_S - op->run_time;
        return sl_engine_remaining(e, kind) * 60.0 / e->opt.fuel_rate_kg_min
               + (ramp_left > 0.0 ? 0.5 * ramp_left : 0.0);
    }
    default:
        return 0.0;
    }
}

double sl_engine_eta(const sl_engine *e, sl_op_kind kind)
{
    const sl_op *op = &e->ops[kind];
    double eta;

    switch (op->status) {
    case SL_OP_WAITING:
        eta = setup_time(e, kind) + work_time(e, kind);
        if (kind == SL_OP_PAX && !may_start(e, kind)) {
            double fuel_eta = sl_engine_eta(e, SL_OP_FUEL);
            double wait = fuel_eta;
            if (e->opt.fuel_with_pax) {
                double delay = e->opt.boarding_delay_s - e->run_time;
                if (delay < wait) {
                    wait = delay;
                }
            }
            eta += wait > 0.0 ? wait : 0.0;
        } else if (kind == SL_OP_CARGO && !may_start(e, kind)) {
            /* unloading after the passengers (unload_parallel off) */
            double pax_eta = sl_engine_eta(e, SL_OP_PAX);
            eta += pax_eta > 0.0 ? pax_eta : 0.0;
        }
        return eta;
    case SL_OP_SETUP:
        return op->setup_left + work_time(e, kind);
    case SL_OP_RUNNING: {
        double w = work_time(e, kind);
        /* The late bags arrive some minutes after boarding. */
        if (kind == SL_OP_CARGO && bags_diff(e) > 0) {
            double wait = late_bags_wait(e);
            double late = wait < 0.0
                              ? sl_engine_eta(e, SL_OP_PAX)
                                    + e->late_bags_delay
                              : wait;
            if (late > w) {
                w = late;
            }
        }
        return w;
    }
    default:
        return -1.0;
    }
}
