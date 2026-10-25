/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Interface for all simulator access. The core never calls XPLM directly, so
 * it can run against the mock implementation in tests and in the dev host.
 * It grows with every milestone (datarefs, commands, ...).
 */
#ifndef SL_SIM_IO_H
#define SL_SIM_IO_H

typedef struct sl_aircraft_info {
    char icao[40];
    char author[256];
    char description[256];
    char acf_file[256];   /* file name of the .acf */
    char acf_path[1024];  /* full path of the .acf */
} sl_aircraft_info;

typedef struct sl_sim_versions {
    int xplane;  /* e.g. 12100 */
    int xplm;    /* e.g. 411 */
} sl_sim_versions;

typedef struct sl_sim_io {
    void *ctx;
    /* Simulator time in seconds, monotonic while the sim runs. */
    double (*sim_time)(void *ctx);
    /* 1 if the simulator is paused. */
    int (*is_paused)(void *ctx);
    /* Identity of the user aircraft. */
    void (*aircraft_info)(void *ctx, sl_aircraft_info *out);
    void (*versions)(void *ctx, sl_sim_versions *out);
} sl_sim_io;

#endif /* SL_SIM_IO_H */
