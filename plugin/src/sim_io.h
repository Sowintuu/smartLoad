/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Interface for all simulator access. The core never calls XPLM directly, so
 * it can run against the mock implementation in tests and in the dev host.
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

/* Opaque dataref handle, NULL = not found. */
typedef void *sl_dataref;
/* Dataref type bits (same values as XPLMDataTypeID). */
#define SL_TYPE_INT 1
#define SL_TYPE_FLOAT 2
#define SL_TYPE_DOUBLE 4
#define SL_TYPE_FLOAT_ARRAY 8
#define SL_TYPE_INT_ARRAY 16
#define SL_TYPE_DATA 32

/* Opaque handle of an X-Plane command, NULL = not found. */
typedef void *sl_simcmd;

typedef struct sl_sim_io {
    void *ctx;
    /* Simulator time in seconds, monotonic while the sim runs. */
    double (*sim_time)(void *ctx);
    /* 1 if the simulator is paused. */
    int (*is_paused)(void *ctx);
    /* Identity of the user aircraft. */
    void (*aircraft_info)(void *ctx, sl_aircraft_info *out);
    void (*versions)(void *ctx, sl_sim_versions *out);

    /* Datarefs. Getters return 0 for a NULL handle. */
    sl_dataref (*find)(void *ctx, const char *name);
    int (*get_i)(void *ctx, sl_dataref ref);
    float (*get_f)(void *ctx, sl_dataref ref);
    void (*set_i)(void *ctx, sl_dataref ref, int value);
    void (*set_f)(void *ctx, sl_dataref ref, float value);
    /* Array access; returns the number of elements read. */
    int (*get_vf)(void *ctx, sl_dataref ref, float *out, int offset,
                  int count);
    int (*get_vi)(void *ctx, sl_dataref ref, int *out, int offset,
                  int count);
    void (*set_vf)(void *ctx, sl_dataref ref, const float *values,
                   int offset, int count);
    void (*set_vi)(void *ctx, sl_dataref ref, const int *values, int offset,
                   int count);

    /* Type bits (SL_TYPE_*) of a dataref; *writable set to 0/1. */
    int (*dataref_info)(void *ctx, sl_dataref ref, int *writable);

    /* X-Plane commands. Running a NULL handle does nothing. */
    sl_simcmd (*find_command)(void *ctx, const char *name);
    void (*command_once)(void *ctx, sl_simcmd cmd);

    /* 1 if the plugin with this signature is loaded and enabled. */
    int (*plugin_enabled)(void *ctx, const char *signature);
} sl_sim_io;

#endif /* SL_SIM_IO_H */
