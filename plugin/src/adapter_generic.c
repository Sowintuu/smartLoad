/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Generic adapter: standard X-Plane 12 datarefs (docs/SPEC.md, 9.3).
 * Dataref names are still to be verified in the test session.
 * Payload: if the profile maps every zone and hold to an XP12 payload
 * station, the stations are written (exact CG); otherwise m_fixed, which
 * X-Plane itself spreads over the aircraft's stations.
 * Chocks and GPU are X-Plane 12's own ground services: visible chocks via
 * commands, the GPU cart via the ground handling request. gpu_on is only
 * read: it is the aircraft's EXT PWR contactor, which aircraft like the
 * Laminar A330 drive themselves.
 */
#include "adapter.h"

#include "log.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define XP_TANKS 9
#define XP_ENGINES 16
#define XP_GEAR 10
#define XP_DOORS 20
#define XP_STATIONS 9
/* Brake accumulator ratio from which a hydraulic parking brake holds
 * (cold & dark Laminar A330: 0, with hydraulics: 1). */
#define BRAKE_PRESSURE_MIN 0.5f
/* External changes: tolerances. Writes act at once and the check runs
 * before the next write, so no settle time is needed. */
#define EXTERNAL_PAYLOAD_KG 1.0
#define EXTERNAL_FUEL_KG 10.0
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
    sl_dataref m_stations;
    sl_dataref on_ground;
    sl_dataref groundspeed;
    sl_dataref engn_running;
    sl_dataref parking_brake;
    sl_dataref brake_trap;   /* hydraulic parking brake valve, 0 = none */
    sl_dataref brake_accu;   /* brake accumulator pressure ratio */
    sl_dataref beacon;
    sl_dataref seat_belts;   /* 0 off, 1 auto, 2 on (to verify) */
    sl_dataref gpu_on;
    sl_dataref is_chocked;
    sl_dataref gpu_volts;
    sl_dataref door_switch;  /* door_open[]: profile doors only */
    sl_dataref door_ratio;
    sl_simcmd chocks_on;
    sl_simcmd chocks_off;
    sl_simcmd gpu_request;  /* toggles the request */
    int gpu_want;           /* GPU state last asked for, -1 none yet */
    double shown_payload;   /* m_fixed as last written / taken over */
    double shown_fuel;      /* fuel total as last written / taken over */

    int gpu_requested;      /* smartLoad's request is active in X-Plane */
} generic_refs;

static generic_refs g_refs;
static sl_adapter g_adapter;

/* Everything generic_init() looks up, for the dataref probe. */
static const char *const k_datarefs[] = {
    "sim/aircraft/weight/acf_m_empty",
    "sim/aircraft/weight/acf_m_max",
    "sim/aircraft/weight/acf_m_fuel_tot",
    "sim/aircraft/overflow/acf_tank_rat",
    "sim/aircraft/overflow/acf_tank_X",
    "sim/aircraft/engine/acf_num_engines",
    "sim/flightmodel/weight/m_fuel",
    "sim/flightmodel/weight/m_fixed",
    "sim/flightmodel/weight/m_stations",
    "sim/flightmodel/failures/onground_any",
    "sim/flightmodel/position/groundspeed",
    "sim/flightmodel/engine/ENGN_running",
    "sim/flightmodel/controls/parkbrake",
    "sim/aircraft/gear/acf_park_brake_trap",
    "sim/cockpit2/hydraulics/indicators/brake_accumulator_pressure_ratio",
    "sim/cockpit2/switches/beacon_on",
    "sim/cockpit2/switches/fasten_seat_belts",
    "sim/cockpit/electrical/gpu_on",
    "sim/flightmodel2/gear/is_chocked",
    "sim/cockpit2/electrical/GPU_generator_volts",
    "sim/cockpit2/switches/door_open",
    "sim/flightmodel2/misc/door_open_ratio",
    NULL
};

static const char *const k_commands[] = {
    "sim/flight_controls/install_chocks",
    "sim/flight_controls/remove_chocks",
    "sim/ground_ops/toggle_gpu_request",
    NULL
};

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

static sl_simcmd find_cmd(const sl_sim_io *sim, const char *name)
{
    sl_simcmd cmd = sim->find_command(sim->ctx, name);

    if (cmd == NULL) {
        SL_INFO("generic: optional command %s not found", name);
    }
    return cmd;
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

static double sum_fuel(const sl_sim_io *sim, const generic_refs *r,
                       const sl_layout *layout)
{
    float fuel[XP_TANKS] = {0};
    double sum = 0.0;
    int i;

    sim->get_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    for (i = 0; i < layout->n_tanks; i++) {
        sum += fuel[layout->tanks[i].index];
    }
    return sum;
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
    r->m_stations = find(sim, "sim/flightmodel/weight/m_stations", 0);
    r->on_ground = find(sim, "sim/flightmodel/failures/onground_any", 1);
    r->groundspeed = find(sim, "sim/flightmodel/position/groundspeed", 1);
    r->engn_running = find(sim, "sim/flightmodel/engine/ENGN_running", 1);
    r->parking_brake = find(sim, "sim/flightmodel/controls/parkbrake", 1);
    r->brake_trap = find(sim, "sim/aircraft/gear/acf_park_brake_trap", 0);
    r->brake_accu = find(
        sim, "sim/cockpit2/hydraulics/indicators/"
             "brake_accumulator_pressure_ratio", 0);
    r->beacon = find(sim, "sim/cockpit2/switches/beacon_on", 1);
    r->seat_belts = find(sim, "sim/cockpit2/switches/fasten_seat_belts", 0);
    if (r->seat_belts == NULL) {
        r->seat_belts =
            find(sim, "sim/cockpit/switches/fasten_seat_belts", 0);
    }
    r->gpu_on = find(sim, "sim/cockpit/electrical/gpu_on", 0);
    r->is_chocked = find(sim, "sim/flightmodel2/gear/is_chocked", 0);
    r->gpu_volts =
        find(sim, "sim/cockpit2/electrical/GPU_generator_volts", 0);
    r->door_switch = find(sim, "sim/cockpit2/switches/door_open", 0);
    r->door_ratio = find(sim, "sim/flightmodel2/misc/door_open_ratio", 0);
    r->chocks_on = find_cmd(sim, "sim/flight_controls/install_chocks");
    r->chocks_off = find_cmd(sim, "sim/flight_controls/remove_chocks");
    r->gpu_request = find_cmd(sim, "sim/ground_ops/toggle_gpu_request");
    r->gpu_want = -1;
    r->gpu_requested = 0;
    ad->has_chocks = r->chocks_on != NULL && r->chocks_off != NULL;
    ad->has_gpu = r->gpu_request != NULL && r->gpu_volts != NULL;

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
    /* What the aircraft shows now is the starting point. */
    r->shown_payload = sim->get_f(sim->ctx, r->m_fixed);
    r->shown_fuel = sum_fuel(sim, r, layout);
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
    phase->brake_holds =
        phase->parking_brake
        && (r->brake_trap == NULL || r->brake_accu == NULL
            || sim->get_i(sim->ctx, r->brake_trap) == 0
            || sim->get_f(sim->ctx, r->brake_accu) >= BRAKE_PRESSURE_MIN);
    phase->beacon = sim->get_i(sim->ctx, r->beacon) != 0;
    /* AUTO counts as on: on the ground with the gear down the signs are
     * lit in AUTO. */
    phase->seat_belts = r->seat_belts != NULL
                            ? sim->get_i(sim->ctx, r->seat_belts) != 0
                            : -1;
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

/* Every zone and hold has a station (profile). */
static int stations_mapped(const sl_layout *layout)
{
    int i;

    for (i = 0; i < layout->n_zones; i++) {
        if (layout->zones[i].station == 0) {
            return 0;
        }
    }
    for (i = 0; i < layout->n_holds; i++) {
        if (layout->holds[i].station == 0) {
            return 0;
        }
    }
    return layout->n_zones + layout->n_holds > 0;
}

/* Writes pax, bags and freight to the mapped stations; 0 if not mapped. */
static int write_stations(const sl_sim_io *sim, const generic_refs *r,
                          const sl_layout *layout, const sl_load *load,
                          double pax_weight_kg, double bag_weight_kg)
{
    float mass[XP_STATIONS] = {0};
    int i;

    if (r->m_stations == NULL || !stations_mapped(layout)) {
        return 0;
    }
    for (i = 0; i < layout->n_zones; i++) {
        mass[layout->zones[i].station - 1] +=
            (float)(load->pax[i] * pax_weight_kg);
    }
    for (i = 0; i < layout->n_holds; i++) {
        mass[layout->holds[i].station - 1] +=
            (float)(load->bags[i] * bag_weight_kg + load->cargo_kg[i]);
    }
    /* X-Plane keeps m_fixed as the sum of the stations. */
    sim->set_vf(sim->ctx, r->m_stations, mass, 0, XP_STATIONS);
    return 1;
}

static void generic_write_load(sl_adapter *ad, const sl_layout *layout,
                               const sl_load *load, double pax_weight_kg,
                               double bag_weight_kg, int final)
{
    const double *fuel_kg = load->fuel_kg;
    double payload_kg =
        sl_load_payload(load, layout, pax_weight_kg, bag_weight_kg);
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    float fuel[XP_TANKS] = {0};
    int i;

    (void)final; /* written at once */
    /* Keep tanks smartLoad does not manage as they are. */
    sim->get_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    for (i = 0; i < layout->n_tanks; i++) {
        fuel[layout->tanks[i].index] = (float)fuel_kg[i];
    }
    sim->set_vf(sim->ctx, r->m_fuel, fuel, 0, XP_TANKS);
    if (!write_stations(sim, r, layout, load, pax_weight_kg, bag_weight_kg)) {
        sim->set_f(sim->ctx, r->m_fixed, (float)payload_kg);
    }
    r->shown_payload = payload_kg;
    r->shown_fuel = sl_load_fuel(load, layout);
}

/*
 * Only a total is known: pax and bags stay, the rest is freight; if the
 * payload is below pax and bags, everything counts as freight (as when an
 * aircraft is loaded with unknown payload).
 */
static void payload_to_load(const sl_layout *layout, const sl_load *known,
                            double payload, double pax_weight_kg,
                            double bag_weight_kg, sl_load *out)
{
    double pax_bags = sl_load_pax(known, layout) * pax_weight_kg
                      + sl_load_bags(known, layout) * bag_weight_kg;
    double freight = sl_load_cargo(known, layout);
    int i;

    if (payload + 0.5 < pax_bags) {
        memset(out->pax, 0, sizeof(out->pax));
        memset(out->bags, 0, sizeof(out->bags));
        memset(out->cargo_kg, 0, sizeof(out->cargo_kg));
        out->cargo_kg[0] = payload;
        return;
    }
    for (i = 0; i < layout->n_holds; i++) {
        /* keep the split over the holds */
        out->cargo_kg[i] = freight > 0.0
                               ? known->cargo_kg[i] / freight
                                     * (payload - pax_bags)
                               : (i == 0 ? payload - pax_bags : 0.0);
    }
}

static int generic_external_change(sl_adapter *ad, const sl_layout *layout,
                                   const sl_load *known,
                                   double pax_weight_kg,
                                   double bag_weight_kg, int fuel_active,
                                   sl_load *out)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    double payload = sim->get_f(sim->ctx, r->m_fixed);
    double fuel = sum_fuel(sim, r, layout);
    int payload_changed;
    int fuel_changed;
    float tanks[XP_TANKS] = {0};
    int i;

    payload_changed = fabs(payload - r->shown_payload) > EXTERNAL_PAYLOAD_KG;
    fuel_changed = fuel_active
                   && fabs(fuel - r->shown_fuel) > EXTERNAL_FUEL_KG;
    if (!payload_changed && !fuel_changed) {
        return 0;
    }
    *out = *known;
    if (payload_changed) {
        payload_to_load(layout, known, payload, pax_weight_kg, bag_weight_kg,
                        out);
    }
    sim->get_vf(sim->ctx, r->m_fuel, tanks, 0, XP_TANKS);
    for (i = 0; i < layout->n_tanks; i++) {
        out->fuel_kg[i] = tanks[layout->tanks[i].index];
    }
    r->shown_payload = payload;
    r->shown_fuel = fuel;
    return 1;
}

static int generic_set_chocks(sl_adapter *ad, int on)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;

    if (!ad->has_chocks) {
        return -1;
    }
    sim->command_once(sim->ctx, on ? r->chocks_on : r->chocks_off);
    return 0;
}

static int generic_chocks_state(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    int chocked[XP_GEAR] = {0};
    int n;
    int i;

    if (!ad->has_chocks || r->is_chocked == NULL) {
        return -1;
    }
    n = sim->get_vi(sim->ctx, r->is_chocked, chocked, 0, XP_GEAR);
    for (i = 0; i < n; i++) {
        if (chocked[i]) {
            return 1;
        }
    }
    return 0;
}

/*
 * The GPU cart is requested and sent away with one toggle command; there
 * is no dataref for the request itself, only the voltage once the cart
 * has arrived (about a minute). So act only when the wanted state changes,
 * and also send away a cart that was called from X-Plane's own menu.
 */
static int generic_set_gpu(sl_adapter *ad, int on)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    int cart;

    if (!ad->has_gpu) {
        return -1;
    }
    on = on != 0;
    if (on == r->gpu_want) {
        return 0;
    }
    r->gpu_want = on;
    cart = sim->get_f(sim->ctx, r->gpu_volts) > 0.0f;
    if (on ? !r->gpu_requested && !cart : r->gpu_requested || cart) {
        sim->command_once(sim->ctx, r->gpu_request);
    }
    r->gpu_requested = on;
    return 0;
}

/* X-Plane's door switches; the profile gives the door numbers. */
static int generic_set_door(sl_adapter *ad, const sl_door *door, int open)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    int value = open != 0;

    if (r->door_switch == NULL || door->index >= XP_DOORS) {
        return -1;
    }
    sim->set_vi(sim->ctx, r->door_switch, &value, door->index, 1);
    return 0;
}

static double generic_door_open(sl_adapter *ad, const sl_door *door)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;
    float ratio = 0.0f;

    if (r->door_ratio == NULL || door->index >= XP_DOORS
        || sim->get_vf(sim->ctx, r->door_ratio, &ratio, door->index, 1)
               != 1) {
        return -1.0;
    }
    return ratio;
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

static int generic_release_parking_brake(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    generic_refs *r = ad->priv;

    if (r->parking_brake == NULL) {
        return -1;
    }
    sim->set_f(sim->ctx, r->parking_brake, 0.0f);
    return 0;
}

sl_adapter *sl_adapter_generic(const sl_sim_io *sim)
{
    memset(&g_refs, 0, sizeof(g_refs));
    g_adapter.name = "generic";
    g_adapter.init = generic_init;
    g_adapter.read_phase = generic_read_phase;
    g_adapter.read_load = generic_read_load;
    g_adapter.write_load = generic_write_load;
    g_adapter.read_payload = NULL;
    g_adapter.update = NULL;
    g_adapter.external_change = generic_external_change;
    g_adapter.release_parking_brake = generic_release_parking_brake;
    g_adapter.set_chocks = generic_set_chocks;
    g_adapter.set_gpu = generic_set_gpu;
    g_adapter.chocks_state = generic_chocks_state;
    g_adapter.set_door = generic_set_door;
    g_adapter.door_open = generic_door_open;
    g_adapter.datarefs = k_datarefs;
    g_adapter.commands = k_commands;
    g_adapter.base = NULL;
    g_adapter.ext_pwr_switch = generic_ext_pwr_switch;
    g_adapter.sim = sim;
    g_adapter.priv = &g_refs;
    return &g_adapter;
}
