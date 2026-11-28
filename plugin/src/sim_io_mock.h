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

#define SL_MOCK_MAX_REFS 64
#define SL_MOCK_MAX_VALUES 16

typedef struct sl_mock_ref {
    char name[96];
    int size;  /* number of elements; 1 = scalar */
    float values[SL_MOCK_MAX_VALUES];
} sl_mock_ref;

#define SL_MOCK_MAX_CMDS 24
#define SL_MOCK_MAX_PLUGINS 4

/*
 * Commands of the mock. The X-Plane ground services act at once:
 * chocks set/clear sim/flightmodel2/gear/is_chocked[0..2], the GPU request
 * toggles sim/cockpit2/electrical/GPU_generator_volts between 0 and 115.
 * openSAM (sl_sim_mock_add_opensam): dock / undock set
 * opensam/jetway/status to 2 / 1. X-Plane's sim/ground_ops/jetway only
 * counts.
 * Better Pushback (sl_sim_mock_add_better_pushback): start and
 * connect_first set bp/started, stop sets bp/op_complete (and ends it if
 * not connected); the rest of the pushback is scripted by setting the bp/
 * datarefs (bp/plan_complete: route drawn in the late plan).
 */
typedef struct sl_mock_cmd {
    char name[96];
    int count;  /* times run */
} sl_mock_cmd;

typedef struct sl_sim_mock {
    double time;
    int paused;
    sl_aircraft_info aircraft;
    sl_sim_versions versions;
    int n_refs;
    sl_mock_ref refs[SL_MOCK_MAX_REFS];
    int n_cmds;
    sl_mock_cmd cmds[SL_MOCK_MAX_CMDS];
    int n_plugins;
    char plugins[SL_MOCK_MAX_PLUGINS][64];  /* enabled signatures */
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
/*
 * Adds a command. "AirbusFBW/SetWeightAndCG" acts like ToLiss: m_fixed =
 * 1800 + NoPax x 100 + FwdCargo + AftCargo, WriteFOB spread over the tanks
 * by capacity ratio.
 */
void sl_sim_mock_define_command(sl_sim_mock *mock, const char *name);
/* Adds openSAM's commands and status dataref (status 1: jetway there). */
void sl_sim_mock_add_opensam(sl_sim_mock *mock);
/*
 * Adds Better Pushback: plugin signature, commands and datarefs (bp/anim/ ones
 * too, which the real plugin creates with its first tug).
 */
void sl_sim_mock_add_better_pushback(sl_sim_mock *mock);
/* Enables / disables a plugin signature. */
void sl_sim_mock_set_plugin(sl_sim_mock *mock, const char *signature,
                            int enabled);
/* How often a command was run; -1 if the mock does not have it. */
int sl_sim_mock_command_count(const sl_sim_mock *mock, const char *name);

#endif /* SL_SIM_IO_MOCK_H */
