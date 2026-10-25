/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Scriptable sim_io implementation for unit tests and the dev host.
 */
#ifndef SL_SIM_IO_MOCK_H
#define SL_SIM_IO_MOCK_H

#include "sim_io.h"

typedef struct sl_sim_mock {
    double time;
    int paused;
    sl_aircraft_info aircraft;
    sl_sim_versions versions;
} sl_sim_mock;

/* Fills mock with defaults and returns an interface bound to it. */
sl_sim_io sl_sim_mock_init(sl_sim_mock *mock);

#endif /* SL_SIM_IO_MOCK_H */
