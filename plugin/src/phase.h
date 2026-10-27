/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft state used for flight-phase detection (docs/SPEC.md, 8.1).
 */
#ifndef SL_PHASE_H
#define SL_PHASE_H

#define SL_KT_TO_MS 0.514444

typedef struct sl_phase {
    int on_ground;
    double groundspeed_ms;
    int engines_running;  /* at least one engine running */
    int parking_brake;    /* set */
    int beacon;           /* on */
    int brake_holds;      /* parking brake set and able to hold the
                             aircraft (hydraulic brakes: pressure) */
    int seat_belts;       /* seat belt signs: 1 on, 0 off, -1 unknown */
} sl_phase;

#endif /* SL_PHASE_H */
