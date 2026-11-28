/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft profiles (docs/SPEC.md, section 10): JSON files that describe
 * an aircraft better than the sim can (limits, cabin zones, cargo holds,
 * tank names and fuelling sequence, adapter settings). Pure logic apart
 * from reading files and listing a directory.
 */
#ifndef SL_PROFILE_H
#define SL_PROFILE_H

#include "cJSON.h"
#include "load.h"
#include "sim_io.h"

#define SL_PROFILE_MAX_ICAO 4
#define SL_PROFILE_MAX_VARIANTS 4
#define SL_PROFILE_PATH_LEN 1024

/* Limits of one weight variant, chosen by the MTOW the sim reports. */
typedef struct sl_profile_variant {
    char name[SL_NAME_LEN];
    double min_sim_mtow_kg;  /* used if the sim MTOW is at least this */
    double mzfw_kg;
    double mtow_kg;
    double mlw_kg;
} sl_profile_variant;

typedef struct sl_profile_tank {
    int index;  /* X-Plane tank index */
    char name[SL_NAME_LEN];
    int step;   /* from fuel.sequence, -1 = not in the sequence */
} sl_profile_tank;

typedef struct sl_profile {
    char path[SL_PROFILE_PATH_LEN];  /* file it was loaded from */
    char id[64];
    char name[64];
    char status[16];   /* "tested" / "untested" */
    char adapter[16];  /* "" = detect */
    /* match; empty / 0 = criterion not given */
    char match_acf[128];   /* regular expression on the .acf file name */
    char match_icao[SL_PROFILE_MAX_ICAO][8];
    int n_match_icao;
    char match_author[64]; /* substring of the author */
    /* weights; 0 = take the value from the sim */
    double oew_kg;
    double mzfw_kg;
    double mtow_kg;
    double mlw_kg;
    double pax_weight_kg;
    double bag_weight_kg;
    int n_variants;
    sl_profile_variant variants[SL_PROFILE_MAX_VARIANTS];
    /* cabin and holds; 0 = keep the adapter's layout */
    int n_zones;
    sl_zone zones[SL_MAX_ZONES];
    int n_holds;
    sl_hold holds[SL_MAX_HOLDS];
    char hold_door[SL_MAX_HOLDS][SL_NAME_LEN];  /* door id, resolved */
    int n_doors;
    sl_door doors[SL_MAX_DOORS];
    /* fuel */
    double fuel_rate_kg_min;  /* 0 = option value */
    double fuel_density_kg_l; /* 0 = unknown */
    int n_tanks;
    sl_profile_tank tanks[SL_MAX_TANKS];
    /* ToLiss adapter */
    double apply_interval_s;  /* 0 = adapter default */
    int ext_pwr_index;        /* ElecOHPArray element, -1 = default */
} sl_profile;

/*
 * Parses a profile. Every error is logged with source and field name;
 * returns the number of errors (0 = valid). The profile is filled as far
 * as possible either way.
 */
int sl_profile_parse(sl_profile *p, const cJSON *json, const char *source);

/* Loads and parses a file. Returns 0 if it is a valid profile. */
int sl_profile_load(sl_profile *p, const char *path);

/*
 * Number of matching criteria (> 0) if all given criteria match the
 * aircraft, 0 if one does not match, -1 if the profile has no criteria.
 */
int sl_profile_match(const sl_profile *p, const sl_aircraft_info *info);

/*
 * Finds the profile for an aircraft: <aircraft folder>/smartLoad.json
 * first (used without matching), then the best match among the *.json
 * files in profiles_dir/user (the user's own profiles), then in
 * profiles_dir (shipped; may be NULL). Invalid files are skipped.
 * Returns 1 if found.
 */
int sl_profile_find(sl_profile *out, const sl_aircraft_info *info,
                    const char *profiles_dir);

/*
 * Applies the profile to a layout filled from the sim: limits (variant by
 * the sim MTOW in layout->mtow_kg), zones, holds, tank names and sequence.
 */
void sl_profile_apply(const sl_profile *p, sl_layout *layout);

/*
 * Writes a profile skeleton for the aircraft (sim values and the current
 * layout) to <dir>/<id>.json, creating dir. The result is a valid profile;
 * values the sim does not know (MZFW, MLW, seats, hold limits) are left
 * out for the user to fill in. Returns 0 and the file in path_out.
 */
int sl_profile_export(const sl_aircraft_info *info, const sl_layout *layout,
                      const char *adapter, const char *dir, char *path_out,
                      size_t size);

/*
 * Small regular expressions: literals, '.', '*', '^', '$' and '\' escapes,
 * case-insensitive, matching anywhere in text unless anchored.
 */
int sl_regex_match(const char *pattern, const char *text);

#endif /* SL_PROFILE_H */
