/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Scriptable sim_io implementation for unit tests and the dev host.
 * Starts with the datarefs of a generic A319-like aircraft parked at a gate.
 */
#ifndef SL_SIM_IO_MOCK_H
#define SL_SIM_IO_MOCK_H

#include "sim_io.h"

#define SL_MOCK_MAX_REFS 48
#define SL_MOCK_MAX_VALUES 16

typedef struct sl_mock_ref {
    char name[96];
    int size;  /* number of elements; 1 = scalar */
    float values[SL_MOCK_MAX_VALUES];
} sl_mock_ref;

typedef struct sl_sim_mock {
    double time;
    int paused;
    sl_aircraft_info aircraft;
    sl_sim_versions versions;
    int n_refs;
    sl_mock_ref refs[SL_MOCK_MAX_REFS];
} sl_sim_mock;

/* Fills mock with defaults and returns an interface bound to it. */
sl_sim_io sl_sim_mock_init(sl_sim_mock *mock);

/* Defines (or redefines) a dataref with size elements, all 0. */
void sl_sim_mock_define(sl_sim_mock *mock, const char *name, int size);
/* Removes a dataref, e.g. to test missing datarefs. */
void sl_sim_mock_remove(sl_sim_mock *mock, const char *name);
/* Sets / gets one element; unknown names are ignored / return 0. */
void sl_sim_mock_set(sl_sim_mock *mock, const char *name, int index,
                     float value);
float sl_sim_mock_get(const sl_sim_mock *mock, const char *name, int index);

#endif /* SL_SIM_IO_MOCK_H */
