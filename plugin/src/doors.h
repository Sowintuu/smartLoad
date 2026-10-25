/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Door control (docs/SPEC.md, 7.9): which doors should be open. A door
 * opens while an operation needs it and closes a little after the work is
 * done, like the crew would. Pure logic; the caller moves the doors through
 * the adapter.
 */
#ifndef SL_DOORS_H
#define SL_DOORS_H

#include "load.h"
#include "rng.h"

typedef struct sl_doors {
    int want[SL_MAX_DOORS];        /* 1 = should be open */
    double close_in[SL_MAX_DOORS]; /* s until closing, < 0 = no timer */
    sl_rng rng;
} sl_doors;

/* All doors wanted closed. */
void sl_doors_init(sl_doors *d, unsigned long long seed);

/*
 * needed: bit mask of the layout doors an operation needs now; dt in
 * simulated seconds (< 0: close at once). Returns the bit mask of doors
 * whose wanted state changed (to be written to the aircraft).
 */
unsigned sl_doors_step(sl_doors *d, const sl_layout *layout, unsigned needed,
                       double dt);

/* Wants every door closed at once (departure, aircraft load). */
unsigned sl_doors_close_all(sl_doors *d, const sl_layout *layout);

#endif /* SL_DOORS_H */
