/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "doors.h"

#include <string.h>

/* Crew closes the pax door after the paperwork; loaders leave first. */
#define PAX_CLOSE_S 60.0, 180.0
#define CARGO_CLOSE_S 30.0, 120.0

void sl_doors_init(sl_doors *d, unsigned long long seed)
{
    int i;

    memset(d, 0, sizeof(*d));
    for (i = 0; i < SL_MAX_DOORS; i++) {
        d->close_in[i] = -1.0;
    }
    sl_rng_seed(&d->rng, seed);
}

unsigned sl_doors_step(sl_doors *d, const sl_layout *layout, unsigned needed,
                       double dt)
{
    unsigned changed = 0;
    int i;

    for (i = 0; i < layout->n_doors; i++) {
        unsigned bit = 1u << i;
        if (needed & bit) {
            d->close_in[i] = -1.0;
            if (!d->want[i]) {
                d->want[i] = 1;
                changed |= bit;
            }
            continue;
        }
        if (!d->want[i]) {
            continue;
        }
        if (d->close_in[i] < 0.0) {
            d->close_in[i] = layout->doors[i].type == SL_DOOR_PAX
                                 ? sl_rng_range(&d->rng, PAX_CLOSE_S)
                                 : sl_rng_range(&d->rng, CARGO_CLOSE_S);
        }
        d->close_in[i] -= dt < 0.0 ? d->close_in[i] : dt;
        if (d->close_in[i] <= 0.0) {
            d->want[i] = 0;
            d->close_in[i] = -1.0;
            changed |= bit;
        }
    }
    return changed;
}

unsigned sl_doors_close_all(sl_doors *d, const sl_layout *layout)
{
    unsigned changed = 0;
    int i;

    for (i = 0; i < layout->n_doors; i++) {
        if (d->want[i]) {
            changed |= 1u << i;
        }
        d->want[i] = 0;
        d->close_in[i] = -1.0;
    }
    return changed;
}
