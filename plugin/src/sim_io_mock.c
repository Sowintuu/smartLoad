/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sim_io_mock.h"

#include <stdio.h>
#include <string.h>

static sl_mock_ref *lookup(const sl_sim_mock *mock, const char *name)
{
    int i;

    for (i = 0; i < mock->n_refs; i++) {
        if (strcmp(mock->refs[i].name, name) == 0) {
            return (sl_mock_ref *)&mock->refs[i];
        }
    }
    return NULL;
}

void sl_sim_mock_define(sl_sim_mock *mock, const char *name, int size)
{
    sl_mock_ref *ref = lookup(mock, name);

    if (ref == NULL) {
        if (mock->n_refs >= SL_MOCK_MAX_REFS) {
            return;
        }
        ref = &mock->refs[mock->n_refs++];
    }
    memset(ref, 0, sizeof(*ref));
    snprintf(ref->name, sizeof(ref->name), "%s", name);
    ref->size = size < 1 ? 1 : (size > SL_MOCK_MAX_VALUES
                                    ? SL_MOCK_MAX_VALUES : size);
}

void sl_sim_mock_remove(sl_sim_mock *mock, const char *name)
{
    sl_mock_ref *ref = lookup(mock, name);

    if (ref != NULL) {
        /* Keep handles of other refs stable: just make it unfindable. */
        ref->name[0] = '\0';
    }
}

void sl_sim_mock_set(sl_sim_mock *mock, const char *name, int index,
                     float value)
{
    sl_mock_ref *ref = lookup(mock, name);

    if (ref != NULL && index >= 0 && index < ref->size) {
        ref->values[index] = value;
    }
}

float sl_sim_mock_get(const sl_sim_mock *mock, const char *name, int index)
{
    const sl_mock_ref *ref = lookup(mock, name);

    if (ref != NULL && index >= 0 && index < ref->size) {
        return ref->values[index];
    }
    return 0.0f;
}

static sl_mock_cmd *lookup_cmd(const sl_sim_mock *mock, const char *name)
{
    int i;

    for (i = 0; i < mock->n_cmds; i++) {
        if (strcmp(mock->cmds[i].name, name) == 0) {
            return (sl_mock_cmd *)&mock->cmds[i];
        }
    }
    return NULL;
}

int sl_sim_mock_command_count(const sl_sim_mock *mock, const char *name)
{
    const sl_mock_cmd *cmd = lookup_cmd(mock, name);

    return cmd != NULL ? cmd->count : -1;
}

/* ---- sim_io callbacks --------------------------------------------------- */

static double mock_sim_time(void *ctx)
{
    return ((sl_sim_mock *)ctx)->time;
}

static int mock_is_paused(void *ctx)
{
    return ((sl_sim_mock *)ctx)->paused;
}

static void mock_aircraft_info(void *ctx, sl_aircraft_info *out)
{
    *out = ((sl_sim_mock *)ctx)->aircraft;
}

static void mock_versions(void *ctx, sl_sim_versions *out)
{
    *out = ((sl_sim_mock *)ctx)->versions;
}

static sl_dataref mock_find(void *ctx, const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    return lookup(ctx, name);
}

static int mock_get_i(void *ctx, sl_dataref ref)
{
    (void)ctx;
    return ref != NULL ? (int)((sl_mock_ref *)ref)->values[0] : 0;
}

static float mock_get_f(void *ctx, sl_dataref ref)
{
    (void)ctx;
    return ref != NULL ? ((sl_mock_ref *)ref)->values[0] : 0.0f;
}

static void mock_set_i(void *ctx, sl_dataref ref, int value)
{
    (void)ctx;
    if (ref != NULL) {
        ((sl_mock_ref *)ref)->values[0] = (float)value;
    }
}

static void mock_set_f(void *ctx, sl_dataref ref, float value)
{
    (void)ctx;
    if (ref != NULL) {
        ((sl_mock_ref *)ref)->values[0] = value;
    }
}

static int clamp_range(const sl_mock_ref *r, int offset, int count)
{
    if (offset < 0 || offset >= r->size) {
        return 0;
    }
    return offset + count > r->size ? r->size - offset : count;
}

static int mock_get_vf(void *ctx, sl_dataref ref, float *out, int offset,
                       int count)
{
    sl_mock_ref *r = ref;
    int n;
    int i;

    (void)ctx;
    if (r == NULL) {
        return 0;
    }
    n = clamp_range(r, offset, count);
    for (i = 0; i < n; i++) {
        out[i] = r->values[offset + i];
    }
    return n;
}

static int mock_get_vi(void *ctx, sl_dataref ref, int *out, int offset,
                       int count)
{
    sl_mock_ref *r = ref;
    int n;
    int i;

    (void)ctx;
    if (r == NULL) {
        return 0;
    }
    n = clamp_range(r, offset, count);
    for (i = 0; i < n; i++) {
        out[i] = (int)r->values[offset + i];
    }
    return n;
}

static void mock_set_vf(void *ctx, sl_dataref ref, const float *values,
                        int offset, int count)
{
    sl_mock_ref *r = ref;
    int n;
    int i;

    if (r == NULL) {
        return;
    }
    n = clamp_range(r, offset, count);
    for (i = 0; i < n; i++) {
        r->values[offset + i] = values[i];
    }
    /* Like X-Plane: m_fixed is the sum of the payload stations. */
    if (strcmp(r->name, "sim/flightmodel/weight/m_stations") == 0) {
        float sum = 0.0f;
        for (i = 0; i < r->size; i++) {
            sum += r->values[i];
        }
        sl_sim_mock_set(ctx, "sim/flightmodel/weight/m_fixed", 0, sum);
    }
}

static void mock_set_vi(void *ctx, sl_dataref ref, const int *values,
                        int offset, int count)
{
    sl_mock_ref *r = ref;
    int n;
    int i;

    (void)ctx;
    if (r == NULL) {
        return;
    }
    n = clamp_range(r, offset, count);
    for (i = 0; i < n; i++) {
        r->values[offset + i] = (float)values[i];
    }
    /* X-Plane doors move at once. */
    if (strcmp(r->name, "sim/cockpit2/switches/door_open") == 0) {
        for (i = 0; i < n; i++) {
            sl_sim_mock_set(ctx, "sim/flightmodel2/misc/door_open_ratio",
                            offset + i, values[i] != 0 ? 1.0f : 0.0f);
        }
    }
    /* ToLiss doors move at once: mode 2 open, 0 closed (1 auto: as is). */
    if (strcmp(r->name, "AirbusFBW/PaxDoorModeArray") == 0
        || strcmp(r->name, "AirbusFBW/CargoDoorModeArray") == 0) {
        const char *ratio = r->name[10] == 'P' ? "AirbusFBW/PaxDoorArray"
                                               : "AirbusFBW/CargoDoorArray";
        for (i = 0; i < n; i++) {
            if (values[i] != 1) {
                sl_sim_mock_set(ctx, ratio, offset + i,
                                values[i] == 2 ? 1.0f : 0.0f);
            }
        }
    }
}

static int mock_dataref_info(void *ctx, sl_dataref ref, int *writable)
{
    const sl_mock_ref *r = ref;

    (void)ctx;
    *writable = r != NULL;
    if (r == NULL) {
        return 0;
    }
    return r->size > 1 ? SL_TYPE_FLOAT_ARRAY : SL_TYPE_FLOAT;
}

static int mock_plugin_enabled(void *ctx, const char *signature)
{
    const sl_sim_mock *mock = ctx;
    int i;

    for (i = 0; i < mock->n_plugins; i++) {
        if (strcmp(mock->plugins[i], signature) == 0) {
            return 1;
        }
    }
    return 0;
}

static sl_simcmd mock_find_command(void *ctx, const char *name)
{
    return name != NULL ? lookup_cmd(ctx, name) : NULL;
}

static void set_chocks(sl_sim_mock *mock, float on)
{
    int i;

    for (i = 0; i < 3; i++) {
        sl_sim_mock_set(mock, "sim/flightmodel2/gear/is_chocked", i, on);
    }
}

/* ToLiss: crew and catering in m_fixed, 100 kg per passenger. */
static void toliss_set_weight(sl_sim_mock *mock)
{
    float fob = sl_sim_mock_get(mock, "AirbusFBW/WriteFOB", 0);
    int i;

    sl_sim_mock_set(mock, "sim/flightmodel/weight/m_fixed", 0,
                    1800.0f
                        + sl_sim_mock_get(mock, "AirbusFBW/NoPax", 0) * 100.0f
                        + sl_sim_mock_get(mock, "AirbusFBW/FwdCargo", 0)
                        + sl_sim_mock_get(mock, "AirbusFBW/AftCargo", 0));
    for (i = 0; i < 9; i++) {
        sl_sim_mock_set(mock, "sim/flightmodel/weight/m_fuel", i,
                        fob * sl_sim_mock_get(
                                  mock, "sim/aircraft/overflow/acf_tank_rat",
                                  i));
    }
}

static void mock_command_once(void *ctx, sl_simcmd cmd)
{
    sl_sim_mock *mock = ctx;
    sl_mock_cmd *c = cmd;
    const char *volts = "sim/cockpit2/electrical/GPU_generator_volts";

    if (c == NULL) {
        return;
    }
    c->count++;
    if (strcmp(c->name, "sim/flight_controls/install_chocks") == 0) {
        set_chocks(mock, 1.0f);
    } else if (strcmp(c->name, "sim/flight_controls/remove_chocks") == 0) {
        set_chocks(mock, 0.0f);
    } else if (strcmp(c->name, "sim/ground_ops/toggle_gpu_request") == 0) {
        sl_sim_mock_set(mock, volts, 0,
                        sl_sim_mock_get(mock, volts, 0) > 0.0f ? 0.0f
                                                               : 115.0f);
    } else if (strcmp(c->name, "openSAM/dock_jwy") == 0) {
        sl_sim_mock_set(mock, "opensam/jetway/status", 0, 2.0f);
    } else if (strcmp(c->name, "openSAM/undock_jwy") == 0) {
        sl_sim_mock_set(mock, "opensam/jetway/status", 0, 1.0f);
    } else if (strcmp(c->name, "BetterPushback/start") == 0
               || strcmp(c->name, "BetterPushback/connect_first") == 0) {
        sl_sim_mock_set(mock, "bp/started", 0, 1.0f);
    } else if (strcmp(c->name, "BetterPushback/stop") == 0) {
        sl_sim_mock_set(mock, "bp/op_complete", 0, 1.0f);
        if (sl_sim_mock_get(mock, "bp/connected", 0) == 0.0f) {
            sl_sim_mock_set(mock, "bp/started", 0, 0.0f);
            sl_sim_mock_set(mock, "bp/op_complete", 0, 0.0f);
            sl_sim_mock_set(mock, "bp/plan_complete", 0, 0.0f);
        }
    } else if (strcmp(c->name, "AirbusFBW/SetWeightAndCG") == 0) {
        toliss_set_weight(mock);
    }
}

/* ---- defaults ----------------------------------------------------------- */

void sl_sim_mock_define_command(sl_sim_mock *mock, const char *name)
{
    if (mock->n_cmds < SL_MOCK_MAX_CMDS) {
        snprintf(mock->cmds[mock->n_cmds++].name, sizeof(mock->cmds[0].name),
                 "%s", name);
    }
}

static void define_value(sl_sim_mock *mock, const char *name, float value)
{
    sl_sim_mock_define(mock, name, 1);
    sl_sim_mock_set(mock, name, 0, value);
}

void sl_sim_mock_add_opensam(sl_sim_mock *mock)
{
    sl_sim_mock_define_command(mock, "openSAM/dock_jwy");
    sl_sim_mock_define_command(mock, "openSAM/undock_jwy");
    define_value(mock, "opensam/jetway/status", 1.0f);
}

void sl_sim_mock_set_plugin(sl_sim_mock *mock, const char *signature,
                            int enabled)
{
    int i;

    for (i = 0; i < mock->n_plugins; i++) {
        if (strcmp(mock->plugins[i], signature) == 0) {
            if (!enabled) {
                mock->n_plugins--;
                memmove(mock->plugins[i], mock->plugins[i + 1],
                        (size_t)(mock->n_plugins - i)
                            * sizeof(mock->plugins[0]));
            }
            return;
        }
    }
    if (enabled && mock->n_plugins < SL_MOCK_MAX_PLUGINS) {
        snprintf(mock->plugins[mock->n_plugins++], sizeof(mock->plugins[0]),
                 "%s", signature);
    }
}

void sl_sim_mock_add_better_pushback(sl_sim_mock *mock)
{
    static const char *const cmds[] = {
        "BetterPushback/start", "BetterPushback/stop",
        "BetterPushback/start_planner", "BetterPushback/disconnect",
        "BetterPushback/connect_first"};
    static const char *const refs[] = {
        "bp/started", "bp/connected", "bp/op_complete", "bp/plan_complete",
        "bp/anim/lift", "bp/anim/clear_signal"};
    size_t i;

    sl_sim_mock_set_plugin(mock, "skiselkov.BetterPushback", 1);
    for (i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        if (sl_sim_mock_command_count(mock, cmds[i]) < 0) {
            sl_sim_mock_define_command(mock, cmds[i]);
        }
    }
    for (i = 0; i < sizeof(refs) / sizeof(refs[0]); i++) {
        define_value(mock, refs[i], 0.0f);
    }
}

static void define_array(sl_sim_mock *mock, const char *name, int size,
                         const float *values, int n)
{
    int i;

    sl_sim_mock_define(mock, name, size);
    for (i = 0; i < n; i++) {
        sl_sim_mock_set(mock, name, i, values[i]);
    }
}

sl_sim_io sl_sim_mock_init(sl_sim_mock *mock)
{
    static const float tank_rat[3] = {0.33f, 0.34f, 0.33f};
    static const float tank_x[3] = {-5.0f, 0.0f, 5.0f};
    static const float fuel[3] = {1500.0f, 0.0f, 1500.0f};
    sl_sim_io io;

    memset(mock, 0, sizeof(*mock));
    snprintf(mock->aircraft.icao, sizeof(mock->aircraft.icao), "A319");
    snprintf(mock->aircraft.author, sizeof(mock->aircraft.author),
             "smartLoad mock");
    snprintf(mock->aircraft.description, sizeof(mock->aircraft.description),
             "Mock aircraft");
    snprintf(mock->aircraft.acf_file, sizeof(mock->aircraft.acf_file),
             "mock.acf");
    snprintf(mock->aircraft.acf_path, sizeof(mock->aircraft.acf_path),
             "/mock/mock.acf");
    mock->versions.xplane = 12000;
    mock->versions.xplm = 411;

    /* Aircraft */
    define_value(mock, "sim/aircraft/weight/acf_m_empty", 40800.0f);
    define_value(mock, "sim/aircraft/weight/acf_m_max", 75500.0f);
    define_value(mock, "sim/aircraft/weight/acf_m_fuel_tot", 18700.0f);
    define_array(mock, "sim/aircraft/overflow/acf_tank_rat", 9, tank_rat, 3);
    define_array(mock, "sim/aircraft/overflow/acf_tank_X", 9, tank_x, 3);
    define_value(mock, "sim/aircraft/engine/acf_num_engines", 2.0f);
    /* Weights */
    define_array(mock, "sim/flightmodel/weight/m_fuel", 9, fuel, 3);
    define_value(mock, "sim/flightmodel/weight/m_fixed", 1500.0f);
    define_array(mock, "sim/flightmodel/weight/m_stations", 9, NULL, 0);
    /* Phase: parked at the gate, cold and dark */
    define_value(mock, "sim/flightmodel/failures/onground_any", 1.0f);
    define_value(mock, "sim/flightmodel/position/groundspeed", 0.0f);
    define_array(mock, "sim/flightmodel/engine/ENGN_running", 16, NULL, 0);
    define_value(mock, "sim/flightmodel/controls/parkbrake", 1.0f);
    define_value(mock, "sim/aircraft/gear/acf_park_brake_trap", 1.0f);
    define_value(mock,
                 "sim/cockpit2/hydraulics/indicators/"
                 "brake_accumulator_pressure_ratio", 1.0f);
    define_value(mock, "sim/cockpit2/switches/beacon_on", 0.0f);
    define_value(mock, "sim/cockpit2/switches/fasten_seat_belts", 0.0f);
    /* Ground services: EXT PWR contactor, native chocks and GPU */
    define_value(mock, "sim/cockpit/electrical/gpu_on", 0.0f);
    define_array(mock, "sim/flightmodel2/gear/is_chocked", 10, NULL, 0);
    /* Doors (X-Plane has 20; the mock keeps the first 16) */
    define_array(mock, "sim/cockpit2/switches/door_open", 16, NULL, 0);
    define_array(mock, "sim/flightmodel2/misc/door_open_ratio", 16, NULL, 0);
    define_value(mock, "sim/cockpit2/electrical/GPU_generator_volts", 0.0f);
    define_value(mock, "sim/cockpit2/electrical/GPU_can_be_called_for",
                 1.0f);
    sl_sim_mock_define_command(mock, "sim/flight_controls/install_chocks");
    sl_sim_mock_define_command(mock, "sim/flight_controls/remove_chocks");
    sl_sim_mock_define_command(mock, "sim/ground_ops/toggle_gpu_request");
    sl_sim_mock_define_command(mock, "sim/ground_ops/jetway");

    io.ctx = mock;
    io.sim_time = mock_sim_time;
    io.is_paused = mock_is_paused;
    io.aircraft_info = mock_aircraft_info;
    io.versions = mock_versions;
    io.find = mock_find;
    io.get_i = mock_get_i;
    io.get_f = mock_get_f;
    io.set_i = mock_set_i;
    io.set_f = mock_set_f;
    io.get_vf = mock_get_vf;
    io.get_vi = mock_get_vi;
    io.set_vf = mock_set_vf;
    io.set_vi = mock_set_vi;
    io.dataref_info = mock_dataref_info;
    io.find_command = mock_find_command;
    io.command_once = mock_command_once;
    io.plugin_enabled = mock_plugin_enabled;
    return io;
}
