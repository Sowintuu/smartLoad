/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft layout (zones, holds, tanks), load state and loadsheet.
 * All masses in kg.
 */
#ifndef SL_LOAD_H
#define SL_LOAD_H

#define SL_MAX_ZONES 8
#define SL_MAX_HOLDS 8
#define SL_MAX_DOORS 16
#define SL_MAX_TANKS 9  /* X-Plane has 9 fuel tank slots */
#define SL_NAME_LEN 32
/* Largest of SL_MAX_ZONES and SL_MAX_HOLDS. */
#define SL_MAX_PARTS 8

typedef struct sl_zone {
    char name[SL_NAME_LEN];
    int seats;    /* 0 = unknown */
    int station;  /* XP12 payload station + 1, 0 = none */
} sl_zone;

typedef struct sl_hold {
    char name[SL_NAME_LEN];
    double max_kg;  /* 0 = unknown */
    /* + 1 so that a zeroed layout means "none": */
    int station;    /* XP12 payload station + 1, 0 = none */
    int door;       /* cargo door (layout index) + 1, 0 = none */
    double rate_kg_min;  /* own loader (bulk/ULD), 0 = shared loader */
} sl_hold;

typedef enum sl_door_type {
    SL_DOOR_PAX = 0,
    SL_DOOR_CARGO
} sl_door_type;

typedef struct sl_door {
    char name[SL_NAME_LEN];   /* e.g. "L1", "FWD cargo" */
    sl_door_type type;
    int index;                /* adapter-specific door number */
    double board_rate;        /* pax/min (pax doors), 0 = default */
    double deboard_rate;
    int default_used;         /* pax doors used without a choice */
} sl_door;

typedef struct sl_tank {
    char name[SL_NAME_LEN];
    int index;           /* X-Plane tank index */
    double capacity_kg;
    int step;            /* fuelling sequence step, 0 = filled first */
} sl_tank;

typedef struct sl_layout {
    int n_zones;
    sl_zone zones[SL_MAX_ZONES];
    int n_holds;
    sl_hold holds[SL_MAX_HOLDS];
    int n_tanks;
    sl_tank tanks[SL_MAX_TANKS];
    int n_doors;               /* 0 = doors not known / not controlled */
    sl_door doors[SL_MAX_DOORS];
    double oew_kg;   /* operating empty weight, 0 = unknown */
    double mtow_kg;  /* 0 = unknown */
    double mzfw_kg;  /* 0 = unknown */
    double mlw_kg;   /* 0 = unknown */
    double fuel_density_kg_l;  /* 0 = unknown (UI shows litres with 0.8) */
} sl_layout;

typedef struct sl_load {
    int pax[SL_MAX_ZONES];
    int bags[SL_MAX_HOLDS];
    double cargo_kg[SL_MAX_HOLDS];  /* freight, without bags */
    double fuel_kg[SL_MAX_TANKS];   /* indexed like layout.tanks */
} sl_load;

/* How passengers are spread over the zones (docs/SPEC.md, 7.2). */
typedef enum sl_distribution {
    SL_DIST_EVEN = 0,  /* by seats */
    SL_DIST_FRONT,     /* front zones first */
    SL_DIST_REAR,      /* rear zones first */
    SL_DIST_RANDOM,    /* by seats with random variation */
    SL_DIST_MANUAL     /* zone_pax */
} sl_distribution;

typedef struct sl_loadsheet {
    int pax;
    sl_distribution distribution;
    int zone_pax[SL_MAX_ZONES];          /* SL_DIST_MANUAL */
    int manual_holds;                    /* hold_cargo_kg given */
    double hold_cargo_kg[SL_MAX_HOLDS];  /* freight per hold */
    unsigned door_mask;   /* pax doors to use (layout bits), 0 = default */
    double door_rate[SL_MAX_DOORS];  /* boarding pax/min, 0 = layout's */
    unsigned long long seed;   /* SL_DIST_RANDOM, and loading if has_seed */
    int has_seed;              /* given by the user: reproducible run */
    double pax_weight_kg;
    int bags;
    double bag_weight_kg;
    double cargo_kg;
    double block_fuel_kg;
    double taxi_fuel_kg;  /* for TOW, 0 = unknown */
    double trip_fuel_kg;  /* for LAW, 0 = unknown */
    /* Limits from the flight plan (e.g. SimBrief), 0 = unknown */
    double mzfw_kg;
    double mtow_kg;
    double mlw_kg;
    int max_pax;
    char source[16];
    char callsign[16];
    char origin[8];
    char destination[8];
} sl_loadsheet;

/* Weights of a load. ramp = zfw + fuel, tow = ramp - taxi, law = tow - trip
 * (law 0 = unknown, no trip fuel) */
typedef struct sl_weights {
    double oew;
    double payload;
    double zfw;
    double fuel;
    double ramp;
    double tow;
    double law;
} sl_weights;

/* Effective limits (smallest known value of aircraft and loadsheet). */
typedef struct sl_limits {
    double mzfw_kg;  /* 0 = unknown */
    double mtow_kg;
    double mlw_kg;
    double fuel_capacity_kg;
    int seats;
} sl_limits;

/* Exceeded limits (bit mask). */
enum {
    SL_LIMIT_MZFW = 1 << 0,
    SL_LIMIT_MTOW = 1 << 1,
    SL_LIMIT_MLW = 1 << 2,
    SL_LIMIT_SEATS = 1 << 3
};

/* Warnings found while distributing a loadsheet (bit mask). */
enum {
    SL_DIST_PAX_CLAMPED = 1 << 0,   /* more pax than seats */
    SL_DIST_FUEL_CLAMPED = 1 << 1,  /* more fuel than tank capacity */
    SL_DIST_HOLD_OVERLOAD = 1 << 2  /* a hold is above its max weight */
};

int sl_load_pax(const sl_load *load, const sl_layout *layout);
int sl_load_bags(const sl_load *load, const sl_layout *layout);
double sl_load_cargo(const sl_load *load, const sl_layout *layout);
double sl_load_fuel(const sl_load *load, const sl_layout *layout);
/* Pax, bags and freight mass. */
double sl_load_payload(const sl_load *load, const sl_layout *layout,
                       double pax_weight_kg, double bag_weight_kg);

int sl_layout_seats(const sl_layout *layout);   /* 0 = unknown */
double sl_layout_fuel_capacity(const sl_layout *layout);

/*
 * Computes the target load for a loadsheet: pax over zones (by seats),
 * bags and freight over holds (by max weight), fuel over tanks (by
 * sequence step, then by capacity). Returns SL_DIST_* warnings.
 */
int sl_load_distribute(const sl_loadsheet *sheet, const sl_layout *layout,
                       sl_load *target);

/*
 * Distributes total fuel over the tanks by sequence step, then by capacity
 * (fuel above the capacity is dropped).
 */
void sl_load_distribute_fuel(double total, const sl_layout *layout,
                             double *fuel_kg);

/* sheet may be NULL (aircraft limits only). */
void sl_limits_effective(const sl_layout *layout, const sl_loadsheet *sheet,
                         sl_limits *out);

/* sheet may be NULL (no taxi / trip fuel). */
void sl_weights_compute(const sl_load *load, const sl_layout *layout,
                        double pax_weight_kg, double bag_weight_kg,
                        const sl_loadsheet *sheet, sl_weights *out);

/* Returns SL_LIMIT_* bits for weights and pax above the limits. */
int sl_limits_exceeded(const sl_weights *w, int pax, const sl_limits *lim);

/*
 * Splits total into n (<= SL_MAX_PARTS) integer parts proportional to
 * weights (largest remainder method). All weights 0 = even split.
 */
void sl_split_int(int total, const double *weights, int n, int *out);

#endif /* SL_LOAD_H */
