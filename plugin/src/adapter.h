/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft adapters read and write the load of a specific aircraft family
 * (docs/SPEC.md, section 9). M1 has the generic adapter only.
 */
#ifndef SL_ADAPTER_H
#define SL_ADAPTER_H

#include "load.h"
#include "phase.h"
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
    void (*write_load)(sl_adapter *ad, const sl_layout *layout,
                       const double *fuel_kg, double payload_kg);
    /* Shows chocks / GPU in the aircraft. 0 = done, -1 = not supported. */
    int (*set_chocks)(sl_adapter *ad, int on);
    int (*set_gpu)(sl_adapter *ad, int on);
    /* Chocks as the aircraft shows them (also placed from outside
     * smartLoad): 1 on, 0 off, -1 unknown. */
    int (*chocks_state)(sl_adapter *ad);
    /* EXT PWR switch in the cockpit: 1 on, 0 off, -1 unknown. */
    int (*ext_pwr_switch)(sl_adapter *ad);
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

#endif /* SL_ADAPTER_H */
