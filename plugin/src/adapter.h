/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft adapters read and write the load of a specific aircraft family
 * (docs/SPEC.md, section 9): the generic adapter (standard X-Plane
 * datarefs) and the ToLiss adapter.
 */
#ifndef SL_ADAPTER_H
#define SL_ADAPTER_H

#include "load.h"
#include "phase.h"
#include "profile.h"
#include "sim_io.h"

typedef struct sl_adapter sl_adapter;

struct sl_adapter {
    const char *name;
    /* Looks up datarefs and fills the layout. Returns 0 on success. */
    int (*init)(sl_adapter *ad, sl_layout *layout);
    void (*read_phase)(sl_adapter *ad, sl_phase *phase);
    /* Fuel per layout tank and total payload (pax, bags, freight). */
    void (*read_load)(sl_adapter *ad, const sl_layout *layout,
                      double *fuel_kg, double *payload_kg);
    /* Optional (may be NULL): pax per zone and cargo per hold as the
     * aircraft knows them. Returns 1 if load was filled. */
    int (*read_payload)(sl_adapter *ad, const sl_layout *layout,
                        sl_load *load);
    /* Writes the load. final = no operation running any more: the
     * aircraft must show this load now (adapters may delay others). */
    void (*write_load)(sl_adapter *ad, const sl_layout *layout,
                       const sl_load *load, double pax_weight_kg,
                       double bag_weight_kg, int final);
    /* Optional: called every tick with real seconds. */
    void (*update)(sl_adapter *ad, double dt);
    /*
     * Optional: 1 if the aircraft's load was changed outside smartLoad
     * (docs/SPEC.md, 7.7) since the adapter's last write, with the new load
     * in out (known: smartLoad's current load). Fuel is only compared while
     * smartLoad fuels (fuel_active), as engines and APU burn fuel.
     */
    int (*external_change)(sl_adapter *ad, const sl_layout *layout,
                           const sl_load *known, double pax_weight_kg,
                           double bag_weight_kg, int fuel_active,
                           sl_load *out);
    /* Optional: releases the parking brake. 0 = done, -1 = not
     * supported. */
    int (*release_parking_brake)(sl_adapter *ad);
    /* Shows chocks / GPU in the aircraft. 0 = done, -1 = not supported. */
    int (*set_chocks)(sl_adapter *ad, int on);
    int (*set_gpu)(sl_adapter *ad, int on);
    /* Chocks as the aircraft shows them (also placed from outside
     * smartLoad): 1 on, 0 off, -1 unknown. */
    int (*chocks_state)(sl_adapter *ad);
    /* Doors of the layout: open/close (0 = done, -1 = not supported) and
     * how far open (0..1, -1 = unknown). May be NULL. */
    int (*set_door)(sl_adapter *ad, const sl_door *door, int open);
    double (*door_open)(sl_adapter *ad, const sl_door *door);
    /* Optional: centre of gravity in % MAC, -1 = unknown. */
    double (*cg_mac)(sl_adapter *ad);
    /* EXT PWR switch in the cockpit: 1 on, 0 off, -1 unknown. */
    int (*ext_pwr_switch)(sl_adapter *ad);
    /* Names the adapter uses (NULL-terminated), for the dataref probe;
     * base: adapter whose names are used as well (may be NULL). */
    const char *const *datarefs;
    const char *const *commands;
    const sl_adapter *base;
    /* Set by init: the aircraft shows chocks / GPU itself. */
    int has_chocks;
    int has_gpu;
    const sl_sim_io *sim;
    void *priv;
};

/*
 * Generic adapter on top of the standard X-Plane datarefs. The returned
 * adapter is static; sim must stay valid while it is used.
 */
sl_adapter *sl_adapter_generic(const sl_sim_io *sim);

/*
 * ToLiss adapter (docs/SPEC.md, 9.2). profile may be NULL (defaults);
 * it is copied. Static like the generic adapter.
 */
sl_adapter *sl_adapter_toliss(const sl_sim_io *sim, const sl_profile *profile);

/*
 * 1 if the aircraft is a ToLiss: author "Gliding Kiwi" / "ToLiss" or a
 * "ToLiss" folder. Dataref existence is no proof: X-Plane keeps the
 * datarefs of an aircraft flown earlier in the session.
 */
int sl_adapter_is_toliss(const sl_aircraft_info *info);

#endif /* SL_ADAPTER_H */
