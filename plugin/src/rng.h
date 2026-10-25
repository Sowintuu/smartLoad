/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Small seeded PRNG (xorshift64*) so loading behaviour is reproducible.
 */
#ifndef SL_RNG_H
#define SL_RNG_H

#include <stdint.h>

typedef struct sl_rng {
    uint64_t state;
} sl_rng;

void sl_rng_seed(sl_rng *rng, uint64_t seed);
/* Uniform in [0, 1). */
double sl_rng_uniform(sl_rng *rng);
/* Uniform in [lo, hi). */
double sl_rng_range(sl_rng *rng, double lo, double hi);
/* Exponentially distributed with the given mean (> 0). */
double sl_rng_exp(sl_rng *rng, double mean);

#endif /* SL_RNG_H */
