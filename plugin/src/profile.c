/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "profile.h"

#include "config.h"
#include "log.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define MAX_PROFILE_FILES 64
/* Loader rates per hold type: belt loader ~15-25 pieces/min, one ULD
 * every 2-4 min. */
#define HOLD_BULK_KG_MIN 300.0
#define HOLD_ULD_KG_MIN 500.0
#define FILE_NAME_LEN 256

/* ---- small regular expressions ------------------------------------------ */

static int lower(char c)
{
    return tolower((unsigned char)c);
}

/* Length of the atom at re: an escaped character or a single one. */
static int atom_len(const char *re)
{
    return re[0] == '\\' && re[1] != '\0' ? 2 : 1;
}

static int atom_matches(const char *re, char c)
{
    if (c == '\0') {
        return 0;
    }
    if (re[0] == '\\' && re[1] != '\0') {
        return lower(re[1]) == lower(c);
    }
    return re[0] == '.' || lower(re[0]) == lower(c);
}

static int match_here(const char *re, const char *t)
{
    int n;

    if (re[0] == '\0') {
        return 1;
    }
    if (re[0] == '$' && re[1] == '\0') {
        return *t == '\0';
    }
    n = atom_len(re);
    if (re[n] == '*') {
        /* Zero or more: try the rest after every possible repetition. */
        do {
            if (match_here(re + n + 1, t)) {
                return 1;
            }
        } while (atom_matches(re, *t++));
        return 0;
    }
    return atom_matches(re, *t) && match_here(re + n, t + 1);
}

int sl_regex_match(const char *pattern, const char *text)
{
    if (pattern[0] == '^') {
        return match_here(pattern + 1, text);
    }
    do {
        if (match_here(pattern, text)) {
            return 1;
        }
    } while (*text++ != '\0');
    return 0;
}

/* ---- parsing ------------------------------------------------------------- */

typedef struct parse_ctx {
    const char *source;
    int errors;
} parse_ctx;

static void field_error(parse_ctx *ctx, const char *field, const char *message)
{
    SL_WARN("profile %s: %s: %s", ctx->source, field, message);
    ctx->errors++;
}

/* Optional number in [lo, hi]. Returns 1 if present and valid. */
static int get_num(parse_ctx *ctx, const cJSON *obj, const char *key,
                   const char *field, double lo, double hi, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL || cJSON_IsNull(item)) {
        return 0;
    }
    if (!cJSON_IsNumber(item) || item->valuedouble < lo
        || item->valuedouble > hi) {
        char msg[96];
        snprintf(msg, sizeof(msg), "must be a number from %g to %g", lo, hi);
        field_error(ctx, field, msg);
        return 0;
    }
    *out = item->valuedouble;
    return 1;
}

/* Optional string. Returns 1 if present and valid. */
static int get_str(parse_ctx *ctx, const cJSON *obj, const char *key,
                   const char *field, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL || cJSON_IsNull(item)) {
        return 0;
    }
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= size) {
        field_error(ctx, field, "must be a string (not too long)");
        return 0;
    }
    snprintf(out, size, "%s", item->valuestring);
    return 1;
}

/* Optional object or array; logs an error if the type is wrong. */
static const cJSON *get_typed(parse_ctx *ctx, const cJSON *obj,
                              const char *key, const char *field, int array)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL || cJSON_IsNull(item)) {
        return NULL;
    }
    if (array ? !cJSON_IsArray(item) : !cJSON_IsObject(item)) {
        field_error(ctx, field,
                    array ? "must be an array" : "must be an object");
        return NULL;
    }
    return item;
}

static void parse_match(parse_ctx *ctx, sl_profile *p, const cJSON *m)
{
    const cJSON *icao;

    get_str(ctx, m, "acf_file", "match.acf_file", p->match_acf,
            sizeof(p->match_acf));
    get_str(ctx, m, "author", "match.author", p->match_author,
            sizeof(p->match_author));
    icao = cJSON_GetObjectItemCaseSensitive(m, "icao");
    if (cJSON_IsString(icao)) {
        get_str(ctx, m, "icao", "match.icao", p->match_icao[0],
                sizeof(p->match_icao[0]));
        p->n_match_icao = p->match_icao[0][0] != '\0';
    } else if (cJSON_IsArray(icao)) {
        const cJSON *it;
        cJSON_ArrayForEach(it, icao) {
            if (!cJSON_IsString(it) || strlen(it->valuestring) >= 8
                || p->n_match_icao >= SL_PROFILE_MAX_ICAO) {
                field_error(ctx, "match.icao", "up to 4 short strings");
                break;
            }
            snprintf(p->match_icao[p->n_match_icao++], 8, "%s",
                     it->valuestring);
        }
    } else if (icao != NULL && !cJSON_IsNull(icao)) {
        field_error(ctx, "match.icao", "must be a string or an array");
    }
}

static void parse_weights(parse_ctx *ctx, sl_profile *p, const cJSON *w)
{
    const cJSON *variants;
    const cJSON *it;

    get_num(ctx, w, "oew_kg", "weights.oew_kg", 0, 1e6, &p->oew_kg);
    get_num(ctx, w, "mzfw_kg", "weights.mzfw_kg", 0, 1e6, &p->mzfw_kg);
    get_num(ctx, w, "mtow_kg", "weights.mtow_kg", 0, 1e6, &p->mtow_kg);
    get_num(ctx, w, "mlw_kg", "weights.mlw_kg", 0, 1e6, &p->mlw_kg);
    get_num(ctx, w, "pax_weight_kg", "weights.pax_weight_kg", 30, 200,
            &p->pax_weight_kg);
    get_num(ctx, w, "bag_weight_kg", "weights.bag_weight_kg", 0, 100,
            &p->bag_weight_kg);
    variants = get_typed(ctx, w, "variants", "weights.variants", 1);
    cJSON_ArrayForEach(it, variants) {
        sl_profile_variant *v;
        if (p->n_variants >= SL_PROFILE_MAX_VARIANTS || !cJSON_IsObject(it)) {
            field_error(ctx, "weights.variants", "up to 4 objects");
            break;
        }
        v = &p->variants[p->n_variants++];
        get_str(ctx, it, "name", "weights.variants.name", v->name,
                sizeof(v->name));
        if (!get_num(ctx, it, "min_sim_mtow_kg",
                     "weights.variants.min_sim_mtow_kg", 0, 1e6,
                     &v->min_sim_mtow_kg)) {
            field_error(ctx, "weights.variants.min_sim_mtow_kg", "required");
        }
        get_num(ctx, it, "mzfw_kg", "weights.variants.mzfw_kg", 0, 1e6,
                &v->mzfw_kg);
        get_num(ctx, it, "mtow_kg", "weights.variants.mtow_kg", 0, 1e6,
                &v->mtow_kg);
        get_num(ctx, it, "mlw_kg", "weights.variants.mlw_kg", 0, 1e6,
                &v->mlw_kg);
    }
}

/* Optional XP12 payload station (0-8); returned + 1, 0 = none. */
static int get_station(parse_ctx *ctx, const cJSON *obj, const char *field)
{
    double station = -1.0;

    if (get_num(ctx, obj, "station", field, 0, 8, &station)) {
        return (int)station + 1;
    }
    return 0;
}

static void parse_doors(parse_ctx *ctx, sl_profile *p, const cJSON *doors)
{
    const cJSON *it;

    cJSON_ArrayForEach(it, doors) {
        sl_door *d;
        char type[16] = "";
        double index = -1.0;
        if (p->n_doors >= SL_MAX_DOORS || !cJSON_IsObject(it)) {
            field_error(ctx, "doors", "up to 16 objects");
            break;
        }
        d = &p->doors[p->n_doors++];
        if (!get_str(ctx, it, "id", "doors.id", d->name, sizeof(d->name))
            || d->name[0] == '\0') {
            field_error(ctx, "doors.id", "required");
        }
        get_str(ctx, it, "type", "doors.type", type, sizeof(type));
        if (strcmp(type, "pax") == 0) {
            d->type = SL_DOOR_PAX;
        } else if (strcmp(type, "cargo") == 0) {
            d->type = SL_DOOR_CARGO;
        } else {
            field_error(ctx, "doors.type", "must be \"pax\" or \"cargo\"");
        }
        if (!get_num(ctx, it, "index", "doors.index", 0, 63, &index)) {
            field_error(ctx, "doors.index", "required");
        }
        d->index = (int)index;
        get_num(ctx, it, "boarding_rate", "doors.boarding_rate", 1, 60,
                &d->board_rate);
        get_num(ctx, it, "deboarding_rate", "doors.deboarding_rate", 1, 60,
                &d->deboard_rate);
        d->default_used = cJSON_IsTrue(
            cJSON_GetObjectItemCaseSensitive(it, "default"));
    }
}

/* Hold type bulk/ULD with default rates (docs/SPEC.md, 7.3). */
static void parse_hold_rate(parse_ctx *ctx, const cJSON *obj, sl_hold *h)
{
    char type[8] = "";

    if (get_str(ctx, obj, "type", "holds.type", type, sizeof(type))) {
        if (strcmp(type, "bulk") == 0) {
            h->rate_kg_min = HOLD_BULK_KG_MIN;
        } else if (strcmp(type, "uld") == 0) {
            h->rate_kg_min = HOLD_ULD_KG_MIN;
        } else {
            field_error(ctx, "holds.type", "must be \"bulk\" or \"uld\"");
        }
    }
    get_num(ctx, obj, "rate_kg_min", "holds.rate_kg_min", 10, 5000,
            &h->rate_kg_min);
}

/* holds[].door names a cargo door; stored as layout door index + 1. */
static void resolve_hold_doors(parse_ctx *ctx, sl_profile *p)
{
    int i;
    int j;

    for (i = 0; i < p->n_holds; i++) {
        if (p->hold_door[i][0] == '\0') {
            continue;
        }
        for (j = 0; j < p->n_doors; j++) {
            if (strcmp(p->doors[j].name, p->hold_door[i]) == 0
                && p->doors[j].type == SL_DOOR_CARGO) {
                p->holds[i].door = j + 1;
            }
        }
        if (p->holds[i].door == 0) {
            field_error(ctx, "holds.door", "no cargo door with this id");
        }
    }
}

static void parse_zones(parse_ctx *ctx, sl_profile *p, const cJSON *zones)
{
    const cJSON *it;

    cJSON_ArrayForEach(it, zones) {
        sl_zone *z;
        double seats = 0.0;
        if (p->n_zones >= SL_MAX_ZONES || !cJSON_IsObject(it)) {
            field_error(ctx, "cabin.zones", "up to 8 objects");
            break;
        }
        z = &p->zones[p->n_zones++];
        if (!get_str(ctx, it, "name", "cabin.zones.name", z->name,
                     sizeof(z->name))) {
            get_str(ctx, it, "id", "cabin.zones.id", z->name,
                    sizeof(z->name));
        }
        if (!get_num(ctx, it, "seats", "cabin.zones.seats", 1, 999, &seats)) {
            field_error(ctx, "cabin.zones.seats", "required");
        }
        z->seats = (int)seats;
        z->station = get_station(ctx, it, "cabin.zones.station");
    }
}

static void parse_holds(parse_ctx *ctx, sl_profile *p, const cJSON *holds)
{
    const cJSON *it;

    cJSON_ArrayForEach(it, holds) {
        sl_hold *h;
        if (p->n_holds >= SL_MAX_HOLDS || !cJSON_IsObject(it)) {
            field_error(ctx, "holds", "up to 8 objects");
            break;
        }
        h = &p->holds[p->n_holds++];
        if (!get_str(ctx, it, "name", "holds.name", h->name,
                     sizeof(h->name))) {
            get_str(ctx, it, "id", "holds.id", h->name, sizeof(h->name));
        }
        get_num(ctx, it, "max_kg", "holds.max_kg", 0, 200000, &h->max_kg);
        h->station = get_station(ctx, it, "holds.station");
        parse_hold_rate(ctx, it, h);
        get_str(ctx, it, "door", "holds.door", p->hold_door[p->n_holds - 1],
                sizeof(p->hold_door[0]));
    }
}

static sl_profile_tank *tank_by_index(sl_profile *p, int index)
{
    int i;

    for (i = 0; i < p->n_tanks; i++) {
        if (p->tanks[i].index == index) {
            return &p->tanks[i];
        }
    }
    if (p->n_tanks >= SL_MAX_TANKS) {
        return NULL;
    }
    p->tanks[p->n_tanks].index = index;
    p->tanks[p->n_tanks].name[0] = '\0';
    p->tanks[p->n_tanks].step = -1;
    return &p->tanks[p->n_tanks++];
}

static void parse_fuel(parse_ctx *ctx, sl_profile *p, const cJSON *f)
{
    const cJSON *tanks;
    const cJSON *seq;
    const cJSON *it;
    int step = 0;

    get_num(ctx, f, "rate_kg_min", "fuel.rate_kg_min", 50, 10000,
            &p->fuel_rate_kg_min);
    get_num(ctx, f, "density_kg_l", "fuel.density_kg_l", 0.6, 1.0,
            &p->fuel_density_kg_l);
    tanks = get_typed(ctx, f, "tanks", "fuel.tanks", 1);
    cJSON_ArrayForEach(it, tanks) {
        double index = -1.0;
        sl_profile_tank *t;
        if (!get_num(ctx, it, "index", "fuel.tanks.index", 0,
                     SL_MAX_TANKS - 1, &index)) {
            field_error(ctx, "fuel.tanks.index", "required");
            continue;
        }
        t = tank_by_index(p, (int)index);
        if (t != NULL) {
            get_str(ctx, it, "name", "fuel.tanks.name", t->name,
                    sizeof(t->name));
        }
    }
    seq = get_typed(ctx, f, "sequence", "fuel.sequence", 1);
    cJSON_ArrayForEach(it, seq) {
        const cJSON *idx;
        if (!cJSON_IsArray(it)) {
            field_error(ctx, "fuel.sequence", "must be a list of tank lists");
            break;
        }
        cJSON_ArrayForEach(idx, it) {
            sl_profile_tank *t;
            if (!cJSON_IsNumber(idx) || idx->valueint < 0
                || idx->valueint >= SL_MAX_TANKS) {
                field_error(ctx, "fuel.sequence", "tank indexes 0-8");
                continue;
            }
            t = tank_by_index(p, idx->valueint);
            if (t != NULL) {
                t->step = step;
            }
        }
        step++;
    }
}

int sl_profile_parse(sl_profile *p, const cJSON *json, const char *source)
{
    parse_ctx ctx;
    const cJSON *obj;
    double version = 0.0;
    double index = -1.0;

    ctx.source = source;
    ctx.errors = 0;
    memset(p, 0, sizeof(*p));
    p->ext_pwr_index = -1;
    snprintf(p->path, sizeof(p->path), "%s", source);
    snprintf(p->status, sizeof(p->status), "untested");
    if (!cJSON_IsObject(json)) {
        field_error(&ctx, "(file)", "not a JSON object");
        return ctx.errors;
    }
    if (!get_num(&ctx, json, "schema_version", "schema_version", 1, 1,
                 &version)) {
        field_error(&ctx, "schema_version", "must be 1");
    }
    if (!get_str(&ctx, json, "id", "id", p->id, sizeof(p->id))
        || p->id[0] == '\0') {
        field_error(&ctx, "id", "required");
    }
    get_str(&ctx, json, "name", "name", p->name, sizeof(p->name));
    if (p->name[0] == '\0') {
        snprintf(p->name, sizeof(p->name), "%s", p->id);
    }
    if (get_str(&ctx, json, "status", "status", p->status,
                sizeof(p->status))
        && strcmp(p->status, "tested") != 0
        && strcmp(p->status, "untested") != 0) {
        field_error(&ctx, "status", "must be \"tested\" or \"untested\"");
    }
    if (get_str(&ctx, json, "adapter", "adapter", p->adapter,
                sizeof(p->adapter))
        && strcmp(p->adapter, "generic") != 0
        && strcmp(p->adapter, "toliss") != 0) {
        field_error(&ctx, "adapter", "must be \"generic\" or \"toliss\"");
    }

    if ((obj = get_typed(&ctx, json, "match", "match", 0)) != NULL) {
        parse_match(&ctx, p, obj);
    }
    if ((obj = get_typed(&ctx, json, "weights", "weights", 0)) != NULL) {
        parse_weights(&ctx, p, obj);
    }
    if ((obj = get_typed(&ctx, json, "cabin", "cabin", 0)) != NULL) {
        parse_zones(&ctx, p,
                    get_typed(&ctx, obj, "zones", "cabin.zones", 1));
    }
    parse_doors(&ctx, p, get_typed(&ctx, json, "doors", "doors", 1));
    parse_holds(&ctx, p, get_typed(&ctx, json, "holds", "holds", 1));
    resolve_hold_doors(&ctx, p);
    if ((obj = get_typed(&ctx, json, "fuel", "fuel", 0)) != NULL) {
        parse_fuel(&ctx, p, obj);
    }
    if ((obj = get_typed(&ctx, json, "toliss", "toliss", 0)) != NULL) {
        get_num(&ctx, obj, "apply_interval_s", "toliss.apply_interval_s",
                0.1, 60, &p->apply_interval_s);
        if (get_num(&ctx, obj, "ext_pwr_index", "toliss.ext_pwr_index", 0,
                    63, &index)) {
            p->ext_pwr_index = (int)index;
        }
    }
    /* "mac" and "ground" are not used yet. */
    return ctx.errors;
}

int sl_profile_load(sl_profile *p, const char *path)
{
    char *text = sl_read_file(path);
    cJSON *json;
    int errors;

    if (text == NULL) {
        memset(p, 0, sizeof(*p));
        return -1;
    }
    json = cJSON_Parse(text);
    free(text);
    if (json == NULL) {
        memset(p, 0, sizeof(*p));
        SL_WARN("profile %s: invalid JSON", path);
        return -1;
    }
    errors = sl_profile_parse(p, json, path);
    cJSON_Delete(json);
    return errors == 0 ? 0 : -1;
}

/* ---- matching ------------------------------------------------------------ */

static int contains_nocase(const char *text, const char *part)
{
    size_t n = strlen(part);

    for (; *text != '\0'; text++) {
        size_t i = 0;
        while (i < n && text[i] != '\0' && lower(text[i]) == lower(part[i])) {
            i++;
        }
        if (i == n) {
            return 1;
        }
    }
    return n == 0;
}

static int equal_nocase(const char *a, const char *b)
{
    while (*a != '\0' && lower(*a) == lower(*b)) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int sl_profile_match(const sl_profile *p, const sl_aircraft_info *info)
{
    int score = 0;
    int i;

    if (p->match_acf[0] != '\0') {
        if (!sl_regex_match(p->match_acf, info->acf_file)) {
            return 0;
        }
        score++;
    }
    if (p->n_match_icao > 0) {
        int any = 0;
        for (i = 0; i < p->n_match_icao; i++) {
            any |= equal_nocase(p->match_icao[i], info->icao);
        }
        if (!any) {
            return 0;
        }
        score++;
    }
    if (p->match_author[0] != '\0') {
        if (!contains_nocase(info->author, p->match_author)) {
            return 0;
        }
        score++;
    }
    return score > 0 ? score : -1;
}

/* ---- finding ------------------------------------------------------------- */

static int is_json_name(const char *name)
{
    size_t n = strlen(name);

    return n > 5 && equal_nocase(name + n - 5, ".json");
}

/* Lists the *.json files of dir. Returns the number of names. */
static int list_json(const char *dir, char (*names)[FILE_NAME_LEN], int max)
{
    int n = 0;
#ifdef _WIN32
    char pattern[SL_PROFILE_PATH_LEN];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    snprintf(pattern, sizeof(pattern), "%s\\*.json", dir);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if (n < max && is_json_name(fd.cFileName)
            && strlen(fd.cFileName) < FILE_NAME_LEN) {
            snprintf(names[n++], FILE_NAME_LEN, "%s", fd.cFileName);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    struct dirent *e;

    if (d == NULL) {
        return 0;
    }
    while ((e = readdir(d)) != NULL) {
        if (n < max && is_json_name(e->d_name)
            && strlen(e->d_name) < FILE_NAME_LEN) {
            snprintf(names[n++], FILE_NAME_LEN, "%s", e->d_name);
        }
    }
    closedir(d);
#endif
    return n;
}

static int compare_names(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/*
 * Best match among the *.json files of dir (sorted: same result on every
 * system). Returns the score (> 0) or 0 if nothing matches.
 */
static int best_in_dir(sl_profile *out, const sl_aircraft_info *info,
                       const char *dir)
{
    char path[SL_PROFILE_PATH_LEN];
    char (*names)[FILE_NAME_LEN];
    sl_profile *candidate;
    int best = 0;
    int n;
    int i;

    names = malloc(sizeof(*names) * MAX_PROFILE_FILES);
    candidate = malloc(sizeof(*candidate));
    if (names == NULL || candidate == NULL) {
        free(names);
        free(candidate);
        return 0;
    }
    n = list_json(dir, names, MAX_PROFILE_FILES);
    qsort(names, (size_t)n, sizeof(*names), compare_names);
    for (i = 0; i < n; i++) {
        int score;
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        if (sl_profile_load(candidate, path) != 0) {
            continue;
        }
        score = sl_profile_match(candidate, info);
        if (score > best) {
            best = score;
            *out = *candidate;
        }
    }
    free(names);
    free(candidate);
    return best;
}

int sl_profile_find(sl_profile *out, const sl_aircraft_info *info,
                    const char *profiles_dir)
{
    char path[SL_PROFILE_PATH_LEN];
    const char *slash;

    /* 1. The aircraft's own profile. */
    slash = strrchr(info->acf_path, '/');
    if (slash == NULL) {
        slash = strrchr(info->acf_path, '\\');
    }
    if (slash != NULL) {
        snprintf(path, sizeof(path), "%.*s/smartLoad.json",
                 (int)(slash - info->acf_path), info->acf_path);
        if (sl_profile_load(out, path) == 0) {
            return 1;
        }
    }
    if (profiles_dir == NULL || profiles_dir[0] == '\0') {
        return 0;
    }

    /* 2. The user's own profiles: never part of an update (SkunkCrafts
     * depot), so they survive while the shipped ones get fixes. */
    snprintf(path, sizeof(path), "%s/user", profiles_dir);
    if (best_in_dir(out, info, path) > 0) {
        return 1;
    }

    /* 3. The shipped profiles. */
    return best_in_dir(out, info, profiles_dir) > 0;
}

/* ---- applying ------------------------------------------------------------ */

static void set_if(double *dst, double value)
{
    if (value > 0.0) {
        *dst = value;
    }
}

void sl_profile_apply(const sl_profile *p, sl_layout *layout)
{
    const sl_profile_variant *variant = NULL;
    double sim_mtow = layout->mtow_kg;
    int i;
    int j;

    set_if(&layout->oew_kg, p->oew_kg);
    set_if(&layout->mzfw_kg, p->mzfw_kg);
    set_if(&layout->mtow_kg, p->mtow_kg);
    set_if(&layout->mlw_kg, p->mlw_kg);
    set_if(&layout->fuel_density_kg_l, p->fuel_density_kg_l);
    for (i = 0; i < p->n_variants; i++) {
        if (sim_mtow >= p->variants[i].min_sim_mtow_kg
            && (variant == NULL
                || p->variants[i].min_sim_mtow_kg
                       > variant->min_sim_mtow_kg)) {
            variant = &p->variants[i];
        }
    }
    if (variant != NULL) {
        SL_INFO("profile: weight variant '%s' (sim MTOW %.0f kg)",
                variant->name, sim_mtow);
        set_if(&layout->mzfw_kg, variant->mzfw_kg);
        set_if(&layout->mtow_kg, variant->mtow_kg);
        set_if(&layout->mlw_kg, variant->mlw_kg);
    }

    if (p->n_zones > 0) {
        layout->n_zones = p->n_zones;
        memcpy(layout->zones, p->zones, sizeof(p->zones));
    }
    if (p->n_holds > 0) {
        layout->n_holds = p->n_holds;
        memcpy(layout->holds, p->holds, sizeof(p->holds));
    }
    if (p->n_doors > 0) {
        layout->n_doors = p->n_doors;
        memcpy(layout->doors, p->doors, sizeof(p->doors));
    }
    for (i = 0; i < layout->n_tanks; i++) {
        for (j = 0; j < p->n_tanks; j++) {
            const sl_profile_tank *t = &p->tanks[j];
            if (t->index != layout->tanks[i].index) {
                continue;
            }
            if (t->name[0] != '\0') {
                snprintf(layout->tanks[i].name, sizeof(layout->tanks[i].name),
                         "%s", t->name);
            }
            if (t->step >= 0) {
                layout->tanks[i].step = t->step;
            }
        }
    }
}

/* ---- export -------------------------------------------------------------- */

/* "A340-600.acf" -> "a340-600" (letters, digits, '-', '_' only). */
static void make_id(const char *acf_file, char *out, size_t size)
{
    size_t n = 0;

    for (; *acf_file != '\0' && n + 1 < size; acf_file++) {
        char c = *acf_file;
        if (c == '.' && equal_nocase(acf_file, ".acf")) {
            break;
        }
        out[n++] = isalnum((unsigned char)c) || c == '-' || c == '_'
                       ? (char)lower(c)
                       : '_';
    }
    out[n] = '\0';
    if (n == 0) {
        snprintf(out, size, "aircraft");
    }
}

/* "^a340-600\\.acf$": the file name as a regular expression. */
static void make_acf_regex(const char *acf_file, char *out, size_t size)
{
    size_t n = 0;

    out[n++] = '^';
    for (; *acf_file != '\0' && n + 3 < size; acf_file++) {
        if (strchr(".*^$\\", *acf_file) != NULL) {
            out[n++] = '\\';
        }
        out[n++] = *acf_file;
    }
    out[n++] = '$';
    out[n] = '\0';
}

static int make_dir(const char *dir)
{
#ifdef _WIN32
    return _mkdir(dir) == 0 || errno == EEXIST ? 0 : -1;
#else
    return mkdir(dir, 0755) == 0 || errno == EEXIST ? 0 : -1;
#endif
}

static cJSON *export_json(const sl_aircraft_info *info,
                          const sl_layout *layout, const char *adapter,
                          const char *id)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *obj;
    cJSON *arr;
    char text[300];
    int max_step = 0;
    int step;
    int i;

    cJSON_AddNumberToObject(root, "schema_version", 1);
    cJSON_AddStringToObject(root, "id", id);
    cJSON_AddStringToObject(root, "name",
                            info->description[0] != '\0' ? info->description
                                                         : id);
    cJSON_AddStringToObject(root, "status", "untested");
    cJSON_AddStringToObject(root, "adapter", adapter);
    cJSON_AddStringToObject(root, "source",
                            "exported by smartLoad from the sim; add MZFW, "
                            "MLW, seats and hold limits");
    obj = cJSON_AddObjectToObject(root, "match");
    make_acf_regex(info->acf_file, text, sizeof(text));
    cJSON_AddStringToObject(obj, "acf_file", text);
    if (info->icao[0] != '\0') {
        arr = cJSON_AddArrayToObject(obj, "icao");
        cJSON_AddItemToArray(arr, cJSON_CreateString(info->icao));
    }

    obj = cJSON_AddObjectToObject(root, "weights");
    if (layout->oew_kg > 0.0) {
        cJSON_AddNumberToObject(obj, "oew_kg", layout->oew_kg);
    }
    if (layout->mzfw_kg > 0.0) {
        cJSON_AddNumberToObject(obj, "mzfw_kg", layout->mzfw_kg);
    }
    if (layout->mtow_kg > 0.0) {
        cJSON_AddNumberToObject(obj, "mtow_kg", layout->mtow_kg);
    }
    if (layout->mlw_kg > 0.0) {
        cJSON_AddNumberToObject(obj, "mlw_kg", layout->mlw_kg);
    }

    if (sl_layout_seats(layout) > 0) {
        arr = cJSON_AddArrayToObject(cJSON_AddObjectToObject(root, "cabin"),
                                     "zones");
        for (i = 0; i < layout->n_zones; i++) {
            obj = cJSON_CreateObject();
            cJSON_AddStringToObject(obj, "name", layout->zones[i].name);
            cJSON_AddNumberToObject(obj, "seats", layout->zones[i].seats);
            if (layout->zones[i].station > 0) {
                cJSON_AddNumberToObject(obj, "station",
                                        layout->zones[i].station - 1);
            }
            cJSON_AddItemToArray(arr, obj);
        }
    }
    if (layout->n_doors > 0) {
        arr = cJSON_AddArrayToObject(root, "doors");
        for (i = 0; i < layout->n_doors; i++) {
            const sl_door *d = &layout->doors[i];
            obj = cJSON_CreateObject();
            cJSON_AddStringToObject(obj, "id", d->name);
            cJSON_AddStringToObject(obj, "type",
                                    d->type == SL_DOOR_PAX ? "pax" : "cargo");
            cJSON_AddNumberToObject(obj, "index", d->index);
            if (d->board_rate > 0.0) {
                cJSON_AddNumberToObject(obj, "boarding_rate", d->board_rate);
            }
            if (d->deboard_rate > 0.0) {
                cJSON_AddNumberToObject(obj, "deboarding_rate",
                                        d->deboard_rate);
            }
            if (d->default_used) {
                cJSON_AddBoolToObject(obj, "default", 1);
            }
            cJSON_AddItemToArray(arr, obj);
        }
    }
    arr = cJSON_AddArrayToObject(root, "holds");
    for (i = 0; i < layout->n_holds; i++) {
        const sl_hold *h = &layout->holds[i];
        obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "name", h->name);
        if (h->max_kg > 0.0) {
            cJSON_AddNumberToObject(obj, "max_kg", h->max_kg);
        }
        if (h->door > 0 && h->door <= layout->n_doors) {
            cJSON_AddStringToObject(obj, "door",
                                    layout->doors[h->door - 1].name);
        }
        if (h->station > 0) {
            cJSON_AddNumberToObject(obj, "station", h->station - 1);
        }
        if (h->rate_kg_min > 0.0) {
            cJSON_AddNumberToObject(obj, "rate_kg_min", h->rate_kg_min);
        }
        cJSON_AddItemToArray(arr, obj);
    }

    obj = cJSON_AddObjectToObject(root, "fuel");
    arr = cJSON_AddArrayToObject(obj, "tanks");
    for (i = 0; i < layout->n_tanks; i++) {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddNumberToObject(t, "index", layout->tanks[i].index);
        cJSON_AddStringToObject(t, "name", layout->tanks[i].name);
        cJSON_AddItemToArray(arr, t);
        if (layout->tanks[i].step > max_step) {
            max_step = layout->tanks[i].step;
        }
    }
    arr = cJSON_AddArrayToObject(obj, "sequence");
    for (step = 0; step <= max_step && layout->n_tanks > 0; step++) {
        cJSON *group = cJSON_CreateArray();
        for (i = 0; i < layout->n_tanks; i++) {
            if (layout->tanks[i].step == step) {
                cJSON_AddItemToArray(
                    group, cJSON_CreateNumber(layout->tanks[i].index));
            }
        }
        cJSON_AddItemToArray(arr, group);
    }
    return root;
}

int sl_profile_export(const sl_aircraft_info *info, const sl_layout *layout,
                      const char *adapter, const char *dir, char *path_out,
                      size_t size)
{
    char id[64];
    cJSON *root;
    char *text;
    FILE *f;
    int rc = -1;

    make_id(info->acf_file, id, sizeof(id));
    if (make_dir(dir) != 0) {
        SL_ERROR("export: cannot create %s", dir);
        return -1;
    }
    snprintf(path_out, size, "%s/%s.json", dir, id);
    root = export_json(info, layout, adapter, id);
    text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text == NULL) {
        return -1;
    }
    f = fopen(path_out, "wb");
    if (f != NULL) {
        rc = fputs(text, f) >= 0 && fputs("\n", f) >= 0 ? 0 : -1;
        if (fclose(f) != 0) {
            rc = -1;
        }
    }
    cJSON_free(text);
    if (rc == 0) {
        SL_INFO("export: profile skeleton written to %s", path_out);
    } else {
        SL_ERROR("export: cannot write %s", path_out);
    }
    return rc;
}
