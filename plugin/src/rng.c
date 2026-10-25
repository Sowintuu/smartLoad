/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "rng.h"

#include <math.h>

void sl_rng_seed(sl_rng *rng, uint64_t seed)
{
    /* The state must never be 0. */
    rng->state = seed != 0 ? seed : 0x9E3779B97F4A7C15ULL;
}

static uint64_t next(sl_rng *rng)
{
    uint64_t x = rng->state;

    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng->state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

double sl_rng_uniform(sl_rng *rng)
{
    /* 53 random bits -> [0, 1) */
    return (double)(next(rng) >> 11) * (1.0 / 9007199254740992.0);
}

double sl_rng_range(sl_rng *rng, double lo, double hi)
{
    return lo + (hi - lo) * sl_rng_uniform(rng);
}

double sl_rng_exp(sl_rng *rng, double mean)
{
    return -mean * log(1.0 - sl_rng_uniform(rng));
}
