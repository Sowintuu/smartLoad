/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "load.h"

#include "rng.h"

#include <string.h>

#if SL_MAX_ZONES > SL_MAX_PARTS || SL_MAX_HOLDS > SL_MAX_PARTS
#error "SL_MAX_PARTS must be the largest of SL_MAX_ZONES and SL_MAX_HOLDS"
#endif

int sl_load_pax(const sl_load *load, const sl_layout *layout)
{
    int i;
    int sum = 0;

    for (i = 0; i < layout->n_zones; i++) {
        sum += load->pax[i];
    }
    return sum;
}

int sl_load_bags(const sl_load *load, const sl_layout *layout)
{
    int i;
    int sum = 0;

    for (i = 0; i < layout->n_holds; i++) {
        sum += load->bags[i];
    }
    return sum;
}

double sl_load_cargo(const sl_load *load, const sl_layout *layout)
{
    int i;
    double sum = 0.0;

    for (i = 0; i < layout->n_holds; i++) {
        sum += load->cargo_kg[i];
    }
    return sum;
}

double sl_load_fuel(const sl_load *load, const sl_layout *layout)
{
    int i;
    double sum = 0.0;

    for (i = 0; i < layout->n_tanks; i++) {
        sum += load->fuel_kg[i];
    }
    return sum;
}

double sl_load_payload(const sl_load *load, const sl_layout *layout,
                       double pax_weight_kg, double bag_weight_kg)
{
    return sl_load_pax(load, layout) * pax_weight_kg
           + sl_load_bags(load, layout) * bag_weight_kg
           + sl_load_cargo(load, layout);
}

int sl_layout_seats(const sl_layout *layout)
{
    int i;
    int sum = 0;

    for (i = 0; i < layout->n_zones; i++) {
        if (layout->zones[i].seats <= 0) {
            return 0;
        }
        sum += layout->zones[i].seats;
    }
    return sum;
}

double sl_layout_fuel_capacity(const sl_layout *layout)
{
    int i;
    double sum = 0.0;

    for (i = 0; i < layout->n_tanks; i++) {
        sum += layout->tanks[i].capacity_kg;
    }
    return sum;
}

/* Smaller of two limits; 0 means unknown. */
static double min_known(double a, double b)
{
    if (a <= 0.0) {
        return b > 0.0 ? b : 0.0;
    }
    if (b <= 0.0) {
        return a;
    }
    return a < b ? a : b;
}

void sl_limits_effective(const sl_layout *layout, const sl_loadsheet *sheet,
                         sl_limits *out)
{
    int seats = sl_layout_seats(layout);

    out->mzfw_kg = layout->mzfw_kg;
    out->mtow_kg = layout->mtow_kg;
    out->mlw_kg = layout->mlw_kg;
    out->fuel_capacity_kg = sl_layout_fuel_capacity(layout);
    out->seats = seats;
    if (sheet != NULL) {
        out->mzfw_kg = min_known(out->mzfw_kg, sheet->mzfw_kg);
        out->mtow_kg = min_known(out->mtow_kg, sheet->mtow_kg);
        out->mlw_kg = min_known(out->mlw_kg, sheet->mlw_kg);
        out->seats = (int)min_known(seats, sheet->max_pax);
    }
}

void sl_weights_compute(const sl_load *load, const sl_layout *layout,
                        double pax_weight_kg, double bag_weight_kg,
                        const sl_loadsheet *sheet, sl_weights *out)
{
    out->oew = layout->oew_kg;
    out->payload =
        sl_load_payload(load, layout, pax_weight_kg, bag_weight_kg);
    out->zfw = out->oew + out->payload;
    out->fuel = sl_load_fuel(load, layout);
    out->ramp = out->zfw + out->fuel;
    out->tow = out->ramp - (sheet != NULL ? sheet->taxi_fuel_kg : 0.0);
    /* Without trip fuel the landing weight is unknown, not the TOW. */
    out->law = sheet != NULL && sheet->trip_fuel_kg > 0.0
                   ? out->tow - sheet->trip_fuel_kg
                   : 0.0;
}

int sl_limits_exceeded(const sl_weights *w, int pax, const sl_limits *lim)
{
    int bits = 0;

    if (lim->mzfw_kg > 0.0 && w->zfw > lim->mzfw_kg + 0.5) {
        bits |= SL_LIMIT_MZFW;
    }
    if (lim->mtow_kg > 0.0 && w->tow > lim->mtow_kg + 0.5) {
        bits |= SL_LIMIT_MTOW;
    }
    if (lim->mlw_kg > 0.0 && w->law > lim->mlw_kg + 0.5) {
        bits |= SL_LIMIT_MLW;
    }
    if (lim->seats > 0 && pax > lim->seats) {
        bits |= SL_LIMIT_SEATS;
    }
    return bits;
}

void sl_split_int(int total, const double *weights, int n, int *out)
{
    double sum = 0.0;
    double rem[SL_MAX_PARTS];
    int assigned = 0;
    int i;

    if (n <= 0 || n > SL_MAX_PARTS) {
        return;
    }
    for (i = 0; i < n; i++) {
        sum += weights[i] > 0.0 ? weights[i] : 0.0;
    }
    for (i = 0; i < n; i++) {
        double w = sum > 0.0 ? (weights[i] > 0.0 ? weights[i] : 0.0) / sum
                             : 1.0 / n;
        double exact = total * w;
        out[i] = (int)exact;
        rem[i] = exact - out[i];
        assigned += out[i];
    }
    /* Hand out the rest to the largest remainders. */
    while (assigned < total) {
        int best = 0;
        for (i = 1; i < n; i++) {
            if (rem[i] > rem[best]) {
                best = i;
            }
        }
        out[best]++;
        rem[best] = -1.0;
        assigned++;
    }
}

void sl_load_distribute_fuel(double fuel, const sl_layout *layout,
                             double *fuel_kg)
{
    int step;
    int max_step = 0;
    int i;

    for (i = 0; i < layout->n_tanks; i++) {
        fuel_kg[i] = 0.0;
        if (layout->tanks[i].step > max_step) {
            max_step = layout->tanks[i].step;
        }
    }
    for (step = 0; step <= max_step && fuel > 0.0; step++) {
        double cap = 0.0;
        double amount;
        for (i = 0; i < layout->n_tanks; i++) {
            if (layout->tanks[i].step == step) {
                cap += layout->tanks[i].capacity_kg;
            }
        }
        if (cap <= 0.0) {
            continue;
        }
        amount = fuel < cap ? fuel : cap;
        for (i = 0; i < layout->n_tanks; i++) {
            if (layout->tanks[i].step == step) {
                fuel_kg[i] = amount * layout->tanks[i].capacity_kg / cap;
            }
        }
        fuel -= amount;
    }
}

/* Moves passengers above a zone's seats to zones with free seats. */
static void clamp_to_seats(const sl_layout *layout, int *pax)
{
    int excess = 0;
    int i;

    for (i = 0; i < layout->n_zones; i++) {
        int seats = layout->zones[i].seats;
        if (seats > 0 && pax[i] > seats) {
            excess += pax[i] - seats;
            pax[i] = seats;
        }
    }
    for (i = 0; i < layout->n_zones && excess > 0; i++) {
        int seats = layout->zones[i].seats;
        int room = seats > 0 ? seats - pax[i] : excess;
        int moved = room < excess ? room : excess;
        pax[i] += moved;
        excess -= moved;
    }
}

/* Fills the zones one after the other (front first or rear first). */
static void fill_in_order(const sl_layout *layout, int pax, int rear,
                          int *out)
{
    int k;

    for (k = 0; k < layout->n_zones && pax > 0; k++) {
        int i = rear ? layout->n_zones - 1 - k : k;
        int seats = layout->zones[i].seats;
        int take = seats > 0 && seats < pax ? seats : pax;
        out[i] = take;
        pax -= take;
    }
}

static void distribute_pax(const sl_loadsheet *sheet, const sl_layout *layout,
                           int pax, int *out)
{
    double weights[SL_MAX_PARTS];
    sl_rng rng;
    int i;

    for (i = 0; i < layout->n_zones; i++) {
        weights[i] = layout->zones[i].seats;
        out[i] = 0;
    }
    switch (sheet->distribution) {
    case SL_DIST_MANUAL:
        for (i = 0; i < layout->n_zones; i++) {
            out[i] = sheet->zone_pax[i];
        }
        return;
    case SL_DIST_FRONT:
    case SL_DIST_REAR:
        if (sl_layout_seats(layout) > 0) {
            fill_in_order(layout, pax, sheet->distribution == SL_DIST_REAR,
                          out);
            return;
        }
        break;
    case SL_DIST_RANDOM:
        /* Real bookings are uneven: +-25 % per zone. */
        sl_rng_seed(&rng, sheet->seed);
        for (i = 0; i < layout->n_zones; i++) {
            weights[i] = (weights[i] > 0.0 ? weights[i] : 1.0)
                         * sl_rng_range(&rng, 0.75, 1.25);
        }
        break;
    case SL_DIST_EVEN:
    default:
        break;
    }
    sl_split_int(pax, weights, layout->n_zones, out);
    clamp_to_seats(layout, out);
}

int sl_load_distribute(const sl_loadsheet *sheet, const sl_layout *layout,
                       sl_load *target)
{
    double weights[SL_MAX_PARTS];
    int warnings = 0;
    int pax = sheet->pax;
    int seats = sl_layout_seats(layout);
    double fuel = sheet->block_fuel_kg;
    double capacity = sl_layout_fuel_capacity(layout);
    int i;

    memset(target, 0, sizeof(*target));

    if (seats > 0 && pax > seats) {
        pax = seats;
        warnings |= SL_DIST_PAX_CLAMPED;
    }
    distribute_pax(sheet, layout, pax, target->pax);
    for (i = 0; i < layout->n_zones; i++) {
        int zone_seats = layout->zones[i].seats;
        if (zone_seats > 0 && target->pax[i] > zone_seats) {
            /* only possible with manual counts */
            target->pax[i] = zone_seats;
            warnings |= SL_DIST_PAX_CLAMPED;
        }
    }

    for (i = 0; i < layout->n_holds; i++) {
        weights[i] = layout->holds[i].max_kg;
    }
    sl_split_int(sheet->bags, weights, layout->n_holds, target->bags);
    {
        double sum = 0.0;
        for (i = 0; i < layout->n_holds; i++) {
            sum += weights[i];
        }
        for (i = 0; i < layout->n_holds; i++) {
            double share = sum > 0.0 ? weights[i] / sum
                                     : 1.0 / layout->n_holds;
            target->cargo_kg[i] = sheet->manual_holds
                                      ? sheet->hold_cargo_kg[i]
                                      : sheet->cargo_kg * share;
        }
    }
    for (i = 0; i < layout->n_holds; i++) {
        double mass = target->bags[i] * sheet->bag_weight_kg
                      + target->cargo_kg[i];
        if (layout->holds[i].max_kg > 0.0
            && mass > layout->holds[i].max_kg + 0.5) {
            warnings |= SL_DIST_HOLD_OVERLOAD;
        }
    }

    if (fuel > capacity) {
        fuel = capacity;
        warnings |= SL_DIST_FUEL_CLAMPED;
    }
    sl_load_distribute_fuel(fuel, layout, target->fuel_kg);
    return warnings;
}
