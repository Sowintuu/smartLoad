/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ToLiss adapter (docs/SPEC.md, 9.2). ToLiss manages its own weight and
 * balance: smartLoad sets the values of the ToLiss loading interface
 * (passengers, distribution, cargo per hold, fuel on board) and runs
 * AirbusFBW/SetWeightAndCG, which writes payload stations, fuel and CG.
 * Phase detection and the tank layout come from the generic adapter.
 *
 * ToLiss counts every passenger as 100 kg incl. luggage. To give the
 * aircraft the same mass as smartLoad's loadsheet, the holds get bags +
 * freight + pax x (pax weight - 100).
 */
#include "adapter.h"

#include "log.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#define TOLISS_PAX_KG 100.0
#define DEFAULT_APPLY_INTERVAL_S 2.0
#define DEFAULT_EXT_PWR_INDEX 3
#define ELEC_OHP_SIZE 64
/* External changes: settle time after an apply, tolerances. */
#define EXTERNAL_SETTLE_S 2.0
#define EXTERNAL_KG 1.0
#define EXTERNAL_FUEL_KG 10.0

typedef struct toliss_refs {
    sl_adapter *generic;
    sl_dataref no_pax;
    sl_dataref pax_distrib;  /* share of the passengers in the aft cabin */
    sl_dataref fwd_cargo;
    sl_dataref aft_cargo;
    sl_dataref write_fob;
    sl_dataref chocks;
    sl_dataref ext_power;
    sl_dataref ext_power_b;
    sl_dataref elec_ohp;
    sl_dataref pax_door_mode;    /* 0 close, 1 auto, 2 open */
    sl_dataref cargo_door_mode;
    sl_dataref pax_door;         /* open ratio per door */
    sl_dataref cargo_door;
    sl_dataref cg;
    sl_dataref park_brake;       /* parking brake handle, 1 = set */
    sl_simcmd park_brake_release;  /* moves the lever like the pilot */
    sl_dataref seat_belts;       /* signs lit */
    sl_simcmd apply;
    double apply_interval_s;
    int ext_pwr_index;
    double base_fixed_kg;  /* m_fixed besides pax and cargo (crew etc.) */
    /* values of the next apply */
    int pending;
    double since_apply;
    float pax;
    float distrib;
    float fwd_kg;
    float aft_kg;
    float fob_kg;
    /* values the aircraft shows (last applied or taken over) */
    float shown_pax;
    float shown_fwd_kg;
    float shown_aft_kg;
    double shown_fuel_kg;
    double shown_fixed_kg;  /* m_fixed */
} toliss_refs;

static toliss_refs g_refs;
static sl_adapter g_adapter;

/* Everything toliss_init() looks up, for the dataref probe. */
static const char *const k_datarefs[] = {
    "AirbusFBW/NoPax",
    "AirbusFBW/PaxDistrib",
    "AirbusFBW/FwdCargo",
    "AirbusFBW/AftCargo",
    "AirbusFBW/WriteFOB",
    "AirbusFBW/Chocks",
    "AirbusFBW/EnableExternalPower",
    "AirbusFBW/EnableExternalPowerB",
    "AirbusFBW/ElecOHPArray",
    "AirbusFBW/PaxDoorModeArray",
    "AirbusFBW/CargoDoorModeArray",
    "AirbusFBW/PaxDoorArray",
    "AirbusFBW/CargoDoorArray",
    "AirbusFBW/CGLocationPercent",
    "AirbusFBW/ParkBrake",
    "AirbusFBW/SeatBeltSignsOn",
    NULL
};

static const char *const k_commands[] = {
    "AirbusFBW/SetWeightAndCG",
    "toliss_airbus/park_brake_release",
    NULL
};

static sl_dataref find(const sl_sim_io *sim, const char *name, int required)
{
    sl_dataref ref = sim->find(sim->ctx, name);

    if (ref == NULL) {
        if (required) {
            SL_ERROR("toliss: dataref %s not found", name);
        } else {
            SL_INFO("toliss: optional dataref %s not found", name);
        }
    }
    return ref;
}

static double tank_sum(sl_adapter *ad, const sl_layout *layout)
{
    toliss_refs *r = ad->priv;
    double fuel[SL_MAX_TANKS] = {0};
    double fixed = 0.0;
    double sum = 0.0;
    int i;

    r->generic->read_load(r->generic, layout, fuel, &fixed);
    for (i = 0; i < layout->n_tanks; i++) {
        sum += fuel[i];
    }
    return sum;
}

static double fixed_mass(sl_adapter *ad, const sl_layout *layout)
{
    toliss_refs *r = ad->priv;
    double fuel[SL_MAX_TANKS] = {0};
    double fixed = 0.0;

    r->generic->read_load(r->generic, layout, fuel, &fixed);
    return fixed;
}

/* The aircraft's current loading values become the reference. */
static void remember_shown(sl_adapter *ad, const sl_layout *layout)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    r->shown_pax = sim->get_f(sim->ctx, r->no_pax);
    r->shown_fwd_kg = sim->get_f(sim->ctx, r->fwd_cargo);
    r->shown_aft_kg = sim->get_f(sim->ctx, r->aft_cargo);
    r->shown_fuel_kg = tank_sum(ad, layout);
    r->shown_fixed_kg = fixed_mass(ad, layout);
}

static int toliss_init(sl_adapter *ad, sl_layout *layout)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    double fuel[SL_MAX_TANKS];
    double fixed = 0.0;
    double loaded;

    if (r->generic->init(r->generic, layout) != 0) {
        return -1;
    }
    r->no_pax = find(sim, "AirbusFBW/NoPax", 1);
    r->pax_distrib = find(sim, "AirbusFBW/PaxDistrib", 0);
    r->fwd_cargo = find(sim, "AirbusFBW/FwdCargo", 1);
    r->aft_cargo = find(sim, "AirbusFBW/AftCargo", 1);
    r->write_fob = find(sim, "AirbusFBW/WriteFOB", 1);
    r->chocks = find(sim, "AirbusFBW/Chocks", 0);
    r->ext_power = find(sim, "AirbusFBW/EnableExternalPower", 0);
    r->ext_power_b = find(sim, "AirbusFBW/EnableExternalPowerB", 0);
    r->elec_ohp = find(sim, "AirbusFBW/ElecOHPArray", 0);
    r->pax_door_mode = find(sim, "AirbusFBW/PaxDoorModeArray", 0);
    r->cargo_door_mode = find(sim, "AirbusFBW/CargoDoorModeArray", 0);
    r->pax_door = find(sim, "AirbusFBW/PaxDoorArray", 0);
    r->cargo_door = find(sim, "AirbusFBW/CargoDoorArray", 0);
    r->cg = find(sim, "AirbusFBW/CGLocationPercent", 0);
    r->park_brake = find(sim, "AirbusFBW/ParkBrake", 0);
    r->seat_belts = find(sim, "AirbusFBW/SeatBeltSignsOn", 0);
    r->park_brake_release =
        sim->find_command(sim->ctx, "toliss_airbus/park_brake_release");
    r->apply = sim->find_command(sim->ctx, "AirbusFBW/SetWeightAndCG");
    if (r->apply == NULL) {
        SL_ERROR("toliss: command AirbusFBW/SetWeightAndCG not found");
    }
    ad->has_chocks = r->chocks != NULL;
    ad->has_gpu = r->ext_power != NULL;
    if (r->no_pax == NULL || r->fwd_cargo == NULL || r->aft_cargo == NULL
        || r->write_fob == NULL || r->apply == NULL) {
        return -1;
    }

    /* Default layout; the profile adds seats and hold limits. */
    memset(layout->zones, 0, sizeof(layout->zones));
    layout->n_zones = 2;
    strcpy(layout->zones[0].name, "Forward cabin");
    strcpy(layout->zones[1].name, "Aft cabin");
    memset(layout->holds, 0, sizeof(layout->holds));
    layout->n_holds = 2;
    strcpy(layout->holds[0].name, "Forward hold");
    strcpy(layout->holds[1].name, "Aft hold");
    /* ToLiss door numbers: pax L1, R1, L2, R2, ...; cargo FWD, AFT. The
     * profile lists all doors of a model. */
    memset(layout->doors, 0, sizeof(layout->doors));
    layout->n_doors = 3;
    strcpy(layout->doors[0].name, "L1");
    layout->doors[0].type = SL_DOOR_PAX;
    layout->doors[0].default_used = 1;
    strcpy(layout->doors[1].name, "FWD cargo");
    layout->doors[1].type = SL_DOOR_CARGO;
    strcpy(layout->doors[2].name, "AFT cargo");
    layout->doors[2].type = SL_DOOR_CARGO;
    layout->doors[2].index = 1;
    layout->holds[0].door = 2;
    layout->holds[1].door = 3;

    /* ToLiss keeps crew and catering in m_fixed: part of the DOW. */
    r->generic->read_load(r->generic, layout, fuel, &fixed);
    loaded = sim->get_f(sim->ctx, r->no_pax) * TOLISS_PAX_KG
             + sim->get_f(sim->ctx, r->fwd_cargo)
             + sim->get_f(sim->ctx, r->aft_cargo);
    r->base_fixed_kg = fixed > loaded ? fixed - loaded : 0.0;
    layout->oew_kg += r->base_fixed_kg;
    remember_shown(ad, layout);
    r->since_apply = 0.0;
    SL_INFO("toliss: DOW %.0f kg (incl. %.0f kg crew/catering), "
            "apply every %.1f s, EXT PWR switch index %d",
            layout->oew_kg, r->base_fixed_kg, r->apply_interval_s,
            r->ext_pwr_index);
    return 0;
}

static void toliss_read_phase(sl_adapter *ad, sl_phase *phase)
{
    toliss_refs *r = ad->priv;

    r->generic->read_phase(r->generic, phase);
    if (r->seat_belts != NULL) {
        phase->seat_belts =
            ad->sim->get_i(ad->sim->ctx, r->seat_belts) != 0;
    }
}

/* ToLiss owns the parking brake: move its lever (command, with animation
 * and sound), else its handle dataref, not X-Plane's ratio. */
static int toliss_release_parking_brake(sl_adapter *ad)
{
    toliss_refs *r = ad->priv;

    if (r->park_brake_release != NULL) {
        ad->sim->command_once(ad->sim->ctx, r->park_brake_release);
        return 0;
    }
    if (r->park_brake == NULL) {
        return r->generic->release_parking_brake(r->generic);
    }
    ad->sim->set_i(ad->sim->ctx, r->park_brake, 0);
    return 0;
}

static void toliss_read_load(sl_adapter *ad, const sl_layout *layout,
                             double *fuel_kg, double *payload_kg)
{
    toliss_refs *r = ad->priv;
    double fixed = 0.0;

    r->generic->read_load(r->generic, layout, fuel_kg, &fixed);
    *payload_kg = fixed > r->base_fixed_kg ? fixed - r->base_fixed_kg : 0.0;
}

static int toliss_read_payload(sl_adapter *ad, const sl_layout *layout,
                               sl_load *load)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    int pax = (int)lround(sim->get_f(sim->ctx, r->no_pax));
    double aft_share = r->pax_distrib != NULL
                           ? sim->get_f(sim->ctx, r->pax_distrib)
                           : 0.5;
    double seats[SL_MAX_ZONES];
    int i;

    if (pax < 0) {
        pax = 0;
    }
    if (layout->n_zones == 2) {
        seats[0] = 1.0 - aft_share;
        seats[1] = aft_share;
    } else {
        for (i = 0; i < layout->n_zones; i++) {
            seats[i] = layout->zones[i].seats;
        }
    }
    sl_split_int(pax, seats, layout->n_zones, load->pax);
    /* Bags are not known to ToLiss: everything in the holds is freight. */
    load->cargo_kg[0] = sim->get_f(sim->ctx, r->fwd_cargo);
    if (layout->n_holds > 1) {
        load->cargo_kg[1] = sim->get_f(sim->ctx, r->aft_cargo);
    } else {
        load->cargo_kg[0] += sim->get_f(sim->ctx, r->aft_cargo);
    }
    return 1;
}

static void apply_now(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    sim->set_f(sim->ctx, r->no_pax, r->pax);
    if (r->pax_distrib != NULL) {
        sim->set_f(sim->ctx, r->pax_distrib, r->distrib);
    }
    sim->set_f(sim->ctx, r->fwd_cargo, r->fwd_kg);
    sim->set_f(sim->ctx, r->aft_cargo, r->aft_kg);
    sim->set_f(sim->ctx, r->write_fob, r->fob_kg);
    sim->command_once(sim->ctx, r->apply);
    r->pending = 0;
    r->since_apply = 0.0;
    r->shown_pax = r->pax;
    r->shown_fwd_kg = r->fwd_kg;
    r->shown_aft_kg = r->aft_kg;
    r->shown_fuel_kg = r->fob_kg;
    r->shown_fixed_kg = r->base_fixed_kg + r->pax * TOLISS_PAX_KG
                        + r->fwd_kg + r->aft_kg;
}

/*
 * The ISCS (or another tool) changed the loading values, or applied other
 * weights, or fuelled. Not compared right after smartLoad's own apply.
 */
static int toliss_external_change(sl_adapter *ad, const sl_layout *layout,
                                  const sl_load *known, double pax_weight_kg,
                                  double bag_weight_kg, int fuel_active,
                                  sl_load *out)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    double fixed = 0.0;
    double fuel[SL_MAX_TANKS] = {0};
    sl_load sim_load;
    int pax_changed;
    int fwd_changed;
    int aft_changed;
    int changed;
    int i;

    (void)pax_weight_kg;
    (void)bag_weight_kg;
    r->generic->read_load(r->generic, layout, fuel, &fixed);
    /* The loading values only change by an apply or by someone else. */
    pax_changed = fabs(sim->get_f(sim->ctx, r->no_pax) - r->shown_pax) > 0.5;
    fwd_changed = fabs(sim->get_f(sim->ctx, r->fwd_cargo) - r->shown_fwd_kg)
                  > EXTERNAL_KG;
    aft_changed = fabs(sim->get_f(sim->ctx, r->aft_cargo) - r->shown_aft_kg)
                  > EXTERNAL_KG;
    changed = pax_changed || fwd_changed || aft_changed;
    /* Weights and fuel follow an apply possibly a frame later. */
    if (!changed && r->since_apply >= EXTERNAL_SETTLE_S) {
        changed = fabs(fixed - r->shown_fixed_kg) > EXTERNAL_KG
                  || (fuel_active
                      && fabs(tank_sum(ad, layout) - r->shown_fuel_kg)
                             > EXTERNAL_FUEL_KG);
        /* weights changed by another tool: take everything */
        pax_changed = fwd_changed = aft_changed = changed;
    }
    if (!changed) {
        return 0;
    }
    /* Take over only what changed: ToLiss's hold values mix bags,
     * freight and smartLoad's pax weight correction, so unchanged holds
     * keep smartLoad's bags and freight. A changed hold is freight, as
     * in ToLiss. */
    memset(&sim_load, 0, sizeof(sim_load));
    toliss_read_payload(ad, layout, &sim_load);
    *out = *known;
    if (pax_changed) {
        memcpy(out->pax, sim_load.pax, sizeof(out->pax));
    }
    if (fwd_changed) {
        out->bags[0] = 0;
        out->cargo_kg[0] = sim_load.cargo_kg[0];
    }
    if (aft_changed) {
        for (i = 1; i < layout->n_holds; i++) {
            out->bags[i] = 0;
            out->cargo_kg[i] = 0.0;
        }
        if (layout->n_holds > 1) {
            out->cargo_kg[1] = sim_load.cargo_kg[1];
        } else if (!fwd_changed) {
            /* one hold: it holds both values */
            out->bags[0] = 0;
            out->cargo_kg[0] = sim_load.cargo_kg[0];
        }
    }
    for (i = 0; i < layout->n_tanks; i++) {
        out->fuel_kg[i] = fuel[i];
    }
    /* Ours is outdated: never apply it over the new values. */
    r->pending = 0;
    remember_shown(ad, layout);
    return 1;
}

static void toliss_write_load(sl_adapter *ad, const sl_layout *layout,
                              const sl_load *load, double pax_weight_kg,
                              double bag_weight_kg, int final)
{
    toliss_refs *r = ad->priv;
    int pax = sl_load_pax(load, layout);
    double fwd = load->bags[0] * bag_weight_kg + load->cargo_kg[0];
    double aft = 0.0;
    double correction = pax * (pax_weight_kg - TOLISS_PAX_KG);
    double fwd_share;
    int i;

    for (i = 1; i < layout->n_holds; i++) {
        aft += load->bags[i] * bag_weight_kg + load->cargo_kg[i];
    }
    /* Spread the correction like the hold load; holds never below 0. */
    fwd_share = fwd + aft > 0.0 ? fwd / (fwd + aft) : 0.0;
    fwd = fmax(0.0, fwd + correction * fwd_share);
    aft = fmax(0.0, aft + correction * (1.0 - fwd_share));

    r->pax = (float)pax;
    if (layout->n_zones == 2 && pax > 0) {
        r->distrib = (float)load->pax[1] / (float)pax;
    } else {
        r->distrib = 0.5f;
    }
    r->fwd_kg = (float)fwd;
    r->aft_kg = (float)aft;
    r->fob_kg = (float)sl_load_fuel(load, layout);
    r->pending = 1;
    if (final || r->since_apply >= r->apply_interval_s) {
        apply_now(ad);
    }
}

static void toliss_update(sl_adapter *ad, double dt)
{
    toliss_refs *r = ad->priv;

    r->since_apply += dt;
    if (r->pending && r->since_apply >= r->apply_interval_s) {
        apply_now(ad);
    }
}

static int toliss_set_chocks(sl_adapter *ad, int on)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    if (r->chocks == NULL) {
        return -1;
    }
    sim->set_i(sim->ctx, r->chocks, on != 0);
    return 0;
}

static int toliss_chocks_state(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    return r->chocks != NULL ? sim->get_i(sim->ctx, r->chocks) != 0 : -1;
}

/* The GPU is "available" in ToLiss terms; EXT PWR stays with the pilot. */
static int toliss_set_gpu(sl_adapter *ad, int on)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    if (r->ext_power == NULL) {
        return -1;
    }
    sim->set_i(sim->ctx, r->ext_power, on != 0);
    if (r->ext_power_b != NULL) {
        sim->set_i(sim->ctx, r->ext_power_b, on != 0);
    }
    return 0;
}

static int toliss_set_door(sl_adapter *ad, const sl_door *door, int open)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    sl_dataref mode = door->type == SL_DOOR_PAX ? r->pax_door_mode
                                                : r->cargo_door_mode;
    /* OPEN / CLOSE, never AUTO: smartLoad controls the doors. */
    int value = open ? 2 : 0;

    if (mode == NULL) {
        return -1;
    }
    sim->set_vi(sim->ctx, mode, &value, door->index, 1);
    return 0;
}

static double toliss_door_open(sl_adapter *ad, const sl_door *door)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    sl_dataref ref = door->type == SL_DOOR_PAX ? r->pax_door : r->cargo_door;
    float ratio = 0.0f;

    if (ref == NULL
        || sim->get_vf(sim->ctx, ref, &ratio, door->index, 1) != 1) {
        return -1.0;
    }
    return ratio;
}

static double toliss_cg_mac(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;

    return r->cg != NULL ? sim->get_f(sim->ctx, r->cg) : -1.0;
}

static int toliss_ext_pwr_switch(sl_adapter *ad)
{
    const sl_sim_io *sim = ad->sim;
    toliss_refs *r = ad->priv;
    int values[ELEC_OHP_SIZE] = {0};
    int n;

    if (r->elec_ohp == NULL) {
        return -1;
    }
    n = sim->get_vi(sim->ctx, r->elec_ohp, values, 0, ELEC_OHP_SIZE);
    return r->ext_pwr_index < n ? values[r->ext_pwr_index] != 0 : -1;
}

static int contains_nocase(const char *text, const char *part)
{
    size_t n = strlen(part);

    for (; *text != '\0'; text++) {
        size_t i = 0;
        while (i < n && text[i] != '\0'
               && tolower((unsigned char)text[i]) == part[i]) {
            i++;
        }
        if (i == n) {
            return 1;
        }
    }
    return 0;
}

int sl_adapter_is_toliss(const sl_aircraft_info *info)
{
    /* part strings in lower case */
    return contains_nocase(info->author, "gliding kiwi")
           || contains_nocase(info->author, "glidingkiwi")
           || contains_nocase(info->author, "toliss")
           || contains_nocase(info->acf_path, "toliss");
}

sl_adapter *sl_adapter_toliss(const sl_sim_io *sim, const sl_profile *profile)
{
    memset(&g_refs, 0, sizeof(g_refs));
    g_refs.generic = sl_adapter_generic(sim);
    g_refs.apply_interval_s = DEFAULT_APPLY_INTERVAL_S;
    g_refs.ext_pwr_index = DEFAULT_EXT_PWR_INDEX;
    if (profile != NULL) {
        if (profile->apply_interval_s > 0.0) {
            g_refs.apply_interval_s = profile->apply_interval_s;
        }
        if (profile->ext_pwr_index >= 0) {
            g_refs.ext_pwr_index = profile->ext_pwr_index;
        }
    }
    if (g_refs.ext_pwr_index >= ELEC_OHP_SIZE) {
        g_refs.ext_pwr_index = DEFAULT_EXT_PWR_INDEX;
    }
    memset(&g_adapter, 0, sizeof(g_adapter));
    g_adapter.name = "toliss";
    g_adapter.init = toliss_init;
    g_adapter.read_phase = toliss_read_phase;
    g_adapter.read_load = toliss_read_load;
    g_adapter.read_payload = toliss_read_payload;
    g_adapter.write_load = toliss_write_load;
    g_adapter.update = toliss_update;
    g_adapter.external_change = toliss_external_change;
    g_adapter.release_parking_brake = toliss_release_parking_brake;
    g_adapter.set_chocks = toliss_set_chocks;
    g_adapter.set_gpu = toliss_set_gpu;
    g_adapter.chocks_state = toliss_chocks_state;
    g_adapter.ext_pwr_switch = toliss_ext_pwr_switch;
    g_adapter.set_door = toliss_set_door;
    g_adapter.door_open = toliss_door_open;
    g_adapter.cg_mac = toliss_cg_mac;
    g_adapter.datarefs = k_datarefs;
    g_adapter.commands = k_commands;
    g_adapter.base = g_refs.generic;
    g_adapter.sim = sim;
    g_adapter.priv = &g_refs;
    return &g_adapter;
}
