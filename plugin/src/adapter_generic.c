/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Generic adapter: standard X-Plane 12 datarefs (docs/SPEC.md, 9.3).
 * Dataref names are still to be verified in the test session.
 * Payload goes to m_fixed (no CG effect); payload stations come later.
 * Chocks are not shown (no generic dataref known); the GPU uses gpu_on,
 * which also serves as EXT PWR switch.
 */
#include "adapter.h"

#include "log.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define XP_TANKS 9
#define XP_ENGINES 16
/* Tanks closer than this to the centre line count as centre tanks. */
#define CENTER_TANK_X_M 0.5

typedef struct generic_refs {
    sl_dataref m_empty;
    sl_dataref m_max;
    sl_dataref m_fuel_tot;
    sl_dataref tank_rat;
    sl_dataref tank_x;
    sl_dataref num_engines;
    sl_dataref m_fuel;
    sl_dataref m_fixed;
    sl_dataref on_ground;
    sl_dataref groundspeed;
    sl_dataref engn_running;
    sl_dataref parking_brake;
    sl_dataref beacon;
    sl_dataref gpu_on;
} generic_refs;

static generic_refs g_refs;
static sl_adapter g_adapter;

static sl_dataref find(const sl_sim_io *sim, const char *name, int required)
{
    sl_dataref ref = sim->find(sim->ctx, name);

    if (ref == NULL) {
        if (required) {
            SL_WARN("generic: dataref %s not found", name);
        } else {
            SL_INFO("generic: optional dataref %s not found", name);
        }
    }
    return ref;
}

static void name_tank(sl_tank *tank, float x, int have_x, int number)
{
    if (!have_x) {
        snprintf(tank->name, sizeof(tank->name), "Tank %d", number);
    } else if (x < -CENTER_TANK_X_M) {
        snprintf(tank->name, sizeof(tank->name), "Left");
    } else if (x > CENTER_TANK_X_M) {
        snprintf(tank->name, sizeof(tank->name), "Right");
    } else {
        snprintf(tank->name, sizeof(tank->name), "Center");
    }
}

/* Adds " 2", " 3", ... to tanks with the same name. */
static void make_names_unique(sl_layout *layout)
{
    int i;
    int j;

    for (i = 0; i < layout->n_tanks; i++) {
        int count = 1;
        for (j = 0; j < i; j++) {
            if (strncmp(layout->tanks[j].name, layout->tanks[i].name,
                        strlen(layout->tanks[i].name)) == 0) {
                count++;
            }
        }
        if (count > 1) {
            char base[SL_NAME_LEN];
            snprintf(base, sizeof(base), "%s", layout->tanks[i].name);
            snprintf(layout->tanks[i].name, sizeof(layout->tanks[i].name),
                     "%.20s %d", base, count);
        }
    }
}

static int generic_init(sl_adapter *ad, sl_layout *layout)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    float ratio[XP_TANKS] = {0};
    float x[XP_TANKS] = {0};
    int have_x;
    int any_wing = 0;
    float fuel_tot;
    int i;

    r->m_empty = find(sim, "sim/aircraft/weight/acf_m_empty", 1);
    r->m_max = find(sim, "sim/aircraft/weight/acf_m_max", 1);
    r->m_fuel_tot = find(sim, "sim/aircraft/weight/acf_m_fuel_tot", 1);
    r->tank_rat = find(sim, "sim/aircraft/overflow/acf_tank_rat", 1);
    r->tank_x = find(sim, "sim/aircraft/overflow/acf_tank_X", 0);
    r->num_engines = find(sim, "sim/aircraft/engine/acf_num_engines", 1);
    r->m_fuel = find(sim, "sim/flightmodel/weight/m_fuel", 1);
    r->m_fixed = find(sim, "sim/flightmodel/weight/m_fixed", 1);
    r->on_ground = find(sim, "sim/flightmodel/failures/onground_any", 1);
    r->groundspeed = find(sim, "sim/flightmodel/position/groundspeed", 1);
    r->engn_running = find(sim, "sim/flightmodel/engine/ENGN_running", 1);
    r->parking_brake =
        find(sim, "sim/cockpit2/controls/parking_brake_ratio", 1);
    r->beacon = find(sim, "sim/cockpit2/switches/beacon_on", 1);
    r->gpu_on = find(sim, "sim/cockpit/electrical/gpu_on", 0);
    ad->has_chocks = 0;
    ad->has_gpu = r->gpu_on != NULL;

    memset(layout, 0, sizeof(*layout));
    layout->n_zones = 1;
    snprintf(layout->zones[0].name, sizeof(layout->zones[0].name), "Cabin");
    layout->n_holds = 1;
    snprintf(layout->holds[0].name, sizeof(layout->holds[0].name), "Cargo");
    layout->oew_kg = sim->get_f(sim->ctx, r->m_empty);
    layout->mtow_kg = sim->get_f(sim->ctx, r->m_max);

    fuel_tot = sim->get_f(sim->ctx, r->m_fuel_tot);
    sim->get_vf(sim->ctx, r->tank_rat, ratio, 0, XP_TANKS);
    have_x = sim->get_vf(sim->ctx, r->tank_x, x, 0, XP_TANKS) == XP_TANKS;
    for (i = 0; i < XP_TANKS; i++) {
        sl_tank *tank;
        if (ratio[i] <= 0.0f) {
            continue;
        }
        tank = &layout->tanks[layout->n_tanks++];
        tank->index = i;
        tank->capacity_kg = fuel_tot * ratio[i];
        name_tank(tank, x[i], have_x, layout->n_tanks);
        /* Without a profile: wing tanks first, then centre/aux tanks. */
        tank->step = have_x && fabsf(x[i]) <= CENTER_TANK_X_M ? 1 : 0;
        if (tank->step == 0) {
            any_wing = 1;
        }
    }
    if (!any_wing) {
        for (i = 0; i < layout->n_tanks; i++) {
            layout->tanks[i].step = 0;
        }
    }
    make_names_unique(layout);

    SL_INFO("generic: OEW %.0f kg, MTOW %.0f kg, %d tank(s), %.0f kg fuel",
            layout->oew_kg, layout->mtow_kg, layout->n_tanks,
            sl_layout_fuel_capacity(layout));
    for (i = 0; i < layout->n_tanks; i++) {
        SL_INFO("generic: tank %d '%s' %.0f kg, step %d",
                layout->tanks[i].index, layout->tanks[i].name,
                layout->tanks[i].capacity_kg, layout->tanks[i].step);
    }
    if (r->m_fuel == NULL || r->m_fixed == NULL) {
        SL_ERROR("generic: weight datarefs missing, cannot load aircraft");
        return -1;
    }
    return 0;
}

static void generic_read_phase(sl_adapter *ad, sl_phase *phase)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    int running[XP_ENGINES] = {0};
    int engines = sim->get_i(sim->ctx, r->num_engines);
    int n;
    int i;

    memset(phase, 0, sizeof(*phase));
    phase->on_ground = sim->get_i(sim->ctx, r->on_ground) != 0;
    phase->groundspeed_ms = sim->get_f(sim->ctx, r->groundspeed);
    phase->parking_brake = sim->get_f(sim->ctx, r->parking_brake) > 0.5f;
    phase->beacon = sim->get_i(sim->ctx, r->beacon) != 0;
    if (engines <= 0 || engines > XP_ENGINES) {
        engines = XP_ENGINES;
    }
    n = sim->get_vi(sim->ctx, r->engn_running, running, 0, engines);
    for (i = 0; i < n; i++) {
        if (running[i]) {
            phase->engines_running = 1;
        }
    }
}

static void generic_read_load(sl_adapter *ad, const sl_layout *layout,
                              double *fuel_kg, double *payload_kg)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    float fuel[XP_TANKS] = {0};
    int i;

    sim->get_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    for (i = 0; i < layout->n_tanks; i++) {
        fuel_kg[i] = fuel[layout->tanks[i].index];
    }
    *payload_kg = sim->get_f(sim->ctx, r->m_fixed);
}

static void generic_write_load(sl_adapter *ad, const sl_layout *layout,
                               const double *fuel_kg, double payload_kg)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    float fuel[XP_TANKS] = {0};
    int i;

    /* Keep tanks smartLoad does not manage as they are. */
    sim->get_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    for (i = 0; i < layout->n_tanks; i++) {
        fuel[layout->tanks[i].index] = (float)fuel_kg[i];
    }
    sim->set_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    sim->set_f(sim->ctx, r->m_fixed, (float)payload_kg);
}

static int generic_set_chocks(sl_adapter *ad, int on)
{
    (void)ad;
    (void)on;
    return -1;
}

static int generic_set_gpu(sl_adapter *ad, int on)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;

    if (r->gpu_on == NULL) {
        return -1;
    }
    sim->set_i(sim->ctx, r->gpu_on, on != 0);
    return 0;
}

static int generic_ext_pwr_switch(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;

    if (r->gpu_on == NULL) {
        return -1;
    }
    return sim->get_i(sim->ctx, r->gpu_on) != 0;
}

sl_adapter *sl_adapter_generic(const sl_sim_io *sim)
{
    memset(&g_refs, 0, sizeof(g_refs));
    g_adapter.name = "generic";
    g_adapter.init = generic_init;
    g_adapter.read_phase = generic_read_phase;
    g_adapter.read_load = generic_read_load;
    g_adapter.write_load = generic_write_load;
    g_adapter.set_chocks = generic_set_chocks;
    g_adapter.set_gpu = generic_set_gpu;
    g_adapter.ext_pwr_switch = generic_ext_pwr_switch;
    g_adapter.sim = sim;
    g_adapter.priv = &g_refs;
    return &g_adapter;
}
