/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SL_CONFIG_MAX_SIZE (256 * 1024)

static const char *level_to_string(sl_log_level level)
{
    switch (level) {
    case SL_LOG_DEBUG:
        return "debug";
    case SL_LOG_INFO:
        return "info";
    case SL_LOG_WARN:
        return "warn";
    case SL_LOG_ERROR:
        return "error";
    }
    return "info";
}

void sl_config_defaults(sl_config *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->port = SL_DEFAULT_PORT;
    cfg->allow_lan = 0;
    cfg->state_push_hz = 2.0;
    cfg->log_level = SL_LOG_INFO;
    sl_turn_default_options(&cfg->turn);
    sl_ground_default_options(&cfg->ground);
    cfg->empty_payload_on_load = 1;
    cfg->default_pax_weight_kg = 84.0;
    cfg->default_bag_weight_kg = 15.0;
    cfg->bags_per_pax = 1.0;
}

/* ---- field helpers ------------------------------------------------------ */

/* Reads a number in [lo, hi] into *out (scaled). Returns 1 if invalid. */
static int get_number(const cJSON *obj, const char *key, double lo,
                      double hi, double scale, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL) {
        return 0;
    }
    if (!cJSON_IsNumber(item) || item->valuedouble < lo
        || item->valuedouble > hi) {
        SL_WARN("config: invalid '%s', must be %g..%g", key, lo, hi);
        return 1;
    }
    *out = item->valuedouble * scale;
    return 0;
}

static int get_bool(const cJSON *obj, const char *key, int *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL) {
        return 0;
    }
    if (!cJSON_IsBool(item)) {
        SL_WARN("config: invalid '%s', must be true/false", key);
        return 1;
    }
    *out = cJSON_IsTrue(item);
    return 0;
}

static int apply_loading(sl_config *cfg, const cJSON *obj)
{
    sl_engine_options *eng = &cfg->turn.engine;
    const cJSON *seq = cJSON_GetObjectItemCaseSensitive(obj, "sequence");
    int bad = 0;

    if (seq != NULL) {
        if (cJSON_IsString(seq) && strcmp(seq->valuestring, "realistic") == 0) {
            eng->parallel = 0;
        } else if (cJSON_IsString(seq)
                   && strcmp(seq->valuestring, "parallel") == 0) {
            eng->parallel = 1;
        } else {
            SL_WARN("config: invalid 'sequence', must be realistic/parallel");
            bad++;
        }
    }
    bad += get_bool(obj, "fuel_with_pax", &eng->fuel_with_pax);
    bad += get_bool(obj, "unload_parallel", &eng->unload_parallel);
    bad += get_bool(obj, "pause_fuel_engines_running",
                    &eng->block_fuel_engines);
    bad += get_bool(obj, "fuel_overfill", &eng->fuel_overfill);
    bad += get_bool(obj, "block_above_limits",
                    &cfg->turn.block_above_limits);
    bad += get_number(obj, "boarding_delay_min", 0.0, 120.0, 60.0,
                      &eng->boarding_delay_s);
    bad += get_number(obj, "fuel_rate_kg_min", 50.0, 5000.0, 1.0,
                      &eng->fuel_rate_kg_min);
    bad += get_bool(obj, "empty_payload_on_load",
                    &cfg->empty_payload_on_load);
    bad += get_number(obj, "default_pax_weight_kg", 30.0, 200.0, 1.0,
                      &cfg->default_pax_weight_kg);
    bad += get_number(obj, "default_bag_weight_kg", 0.0, 100.0, 1.0,
                      &cfg->default_bag_weight_kg);
    bad += get_number(obj, "bags_per_pax", 0.0, 5.0, 1.0,
                      &cfg->bags_per_pax);
    return bad;
}

static int apply_auto(sl_config *cfg, const cJSON *obj)
{
    sl_ground_options *g = &cfg->ground;
    int bad = 0;

    bad += get_bool(obj, "arrival_chocks", &g->arrival_chocks);
    bad += get_bool(obj, "arrival_gpu", &g->arrival_gpu);
    bad += get_bool(obj, "auto_deboard", &g->auto_deboard);
    bad += get_number(obj, "deboard_delay_s", 0.0, 3600.0, 1.0,
                      &g->deboard_delay_s);
    bad += get_number(obj, "arrival_debounce_s", 1.0, 120.0, 1.0,
                      &cfg->turn.arrival_debounce_s);
    bad += get_bool(obj, "departure_gpu", &g->departure_gpu);
    bad += get_bool(obj, "departure_chocks", &g->departure_chocks);
    bad += get_bool(obj, "remove_on_beacon", &g->remove_on_beacon);
    bad += get_bool(obj, "session_start_ground_services", &g->session_start);
    bad += get_bool(obj, "loaded_chocks_release_brake", &g->loaded_chocks);
    bad += get_bool(obj, "arrival_jetway", &g->arrival_jetway);
    bad += get_bool(obj, "departure_jetway", &g->departure_jetway);
    bad += get_bool(obj, "pushback", &g->pushback);
    bad += get_bool(obj, "pushback_planner", &g->pushback_planner);
    return bad;
}

static int apply_ui(sl_config *cfg, const cJSON *obj)
{
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(obj, "command");
    int bad = get_bool(obj, "auto_start", &cfg->ui_auto_start);

    if (cmd != NULL) {
        if (!cJSON_IsString(cmd)
            || strlen(cmd->valuestring) >= sizeof(cfg->ui_command)) {
            SL_WARN("config: invalid 'command', must be a text below %u "
                    "characters", (unsigned)sizeof(cfg->ui_command));
            bad++;
        } else {
            snprintf(cfg->ui_command, sizeof(cfg->ui_command), "%s",
                     cmd->valuestring);
        }
    }
    return bad;
}

int sl_config_apply(sl_config *cfg, const cJSON *json)
{
    const cJSON *item;
    double value;
    int bad = 0;

    if (!cJSON_IsObject(json)) {
        return -1;
    }

    value = cfg->port;
    bad += get_number(json, "port", 1.0, 65535.0, 1.0, &value);
    cfg->port = (uint16_t)value;
    bad += get_bool(json, "allow_lan", &cfg->allow_lan);
    bad += get_number(json, "state_push_hz", 0.1, 20.0, 1.0,
                      &cfg->state_push_hz);
    item = cJSON_GetObjectItemCaseSensitive(json, "log_level");
    if (item != NULL) {
        if (cJSON_IsString(item)) {
            cfg->log_level =
                sl_log_level_from_string(item->valuestring, cfg->log_level);
        } else {
            SL_WARN("config: invalid 'log_level'");
            bad++;
        }
    }
    bad += get_bool(json, "continue_when_paused",
                    &cfg->turn.continue_when_paused);

    item = cJSON_GetObjectItemCaseSensitive(json, "loading");
    if (item != NULL) {
        if (cJSON_IsObject(item)) {
            bad += apply_loading(cfg, item);
        } else {
            SL_WARN("config: 'loading' must be an object");
            bad++;
        }
    }
    item = cJSON_GetObjectItemCaseSensitive(json, "auto");
    if (item != NULL) {
        if (cJSON_IsObject(item)) {
            bad += apply_auto(cfg, item);
        } else {
            SL_WARN("config: 'auto' must be an object");
            bad++;
        }
    }
    item = cJSON_GetObjectItemCaseSensitive(json, "ui");
    if (item != NULL) {
        if (cJSON_IsObject(item)) {
            bad += apply_ui(cfg, item);
        } else {
            SL_WARN("config: 'ui' must be an object");
            bad++;
        }
    }
    return bad;
}

int sl_config_parse(sl_config *cfg, const char *json_text)
{
    cJSON *root = cJSON_Parse(json_text);
    int rc = sl_config_apply(cfg, root);

    cJSON_Delete(root);
    return rc < 0 ? -1 : 0;
}

cJSON *sl_config_options_json(const sl_config *cfg)
{
    const sl_engine_options *eng = &cfg->turn.engine;
    const sl_ground_options *g = &cfg->ground;
    cJSON *root = cJSON_CreateObject();
    cJSON *loading = cJSON_AddObjectToObject(root, "loading");
    cJSON *autos = cJSON_AddObjectToObject(root, "auto");
    cJSON *ui = cJSON_AddObjectToObject(root, "ui");

    /* ui.command is not sent: it is only set in the file, see
     * sl_config_save(). */
    cJSON_AddBoolToObject(ui, "auto_start", cfg->ui_auto_start);
    cJSON_AddBoolToObject(root, "continue_when_paused",
                          cfg->turn.continue_when_paused);
    cJSON_AddStringToObject(loading, "sequence",
                            eng->parallel ? "parallel" : "realistic");
    cJSON_AddBoolToObject(loading, "fuel_with_pax", eng->fuel_with_pax);
    cJSON_AddBoolToObject(loading, "unload_parallel", eng->unload_parallel);
    cJSON_AddBoolToObject(loading, "pause_fuel_engines_running",
                          eng->block_fuel_engines);
    cJSON_AddBoolToObject(loading, "fuel_overfill", eng->fuel_overfill);
    cJSON_AddBoolToObject(loading, "block_above_limits",
                          cfg->turn.block_above_limits);
    cJSON_AddNumberToObject(loading, "boarding_delay_min",
                            eng->boarding_delay_s / 60.0);
    cJSON_AddNumberToObject(loading, "fuel_rate_kg_min",
                            eng->fuel_rate_kg_min);
    cJSON_AddBoolToObject(loading, "empty_payload_on_load",
                          cfg->empty_payload_on_load);
    cJSON_AddNumberToObject(loading, "default_pax_weight_kg",
                            cfg->default_pax_weight_kg);
    cJSON_AddNumberToObject(loading, "default_bag_weight_kg",
                            cfg->default_bag_weight_kg);
    cJSON_AddNumberToObject(loading, "bags_per_pax", cfg->bags_per_pax);

    cJSON_AddBoolToObject(autos, "arrival_chocks", g->arrival_chocks);
    cJSON_AddBoolToObject(autos, "arrival_gpu", g->arrival_gpu);
    cJSON_AddBoolToObject(autos, "auto_deboard", g->auto_deboard);
    cJSON_AddNumberToObject(autos, "deboard_delay_s", g->deboard_delay_s);
    cJSON_AddNumberToObject(autos, "arrival_debounce_s",
                            cfg->turn.arrival_debounce_s);
    cJSON_AddBoolToObject(autos, "departure_gpu", g->departure_gpu);
    cJSON_AddBoolToObject(autos, "departure_chocks", g->departure_chocks);
    cJSON_AddBoolToObject(autos, "remove_on_beacon", g->remove_on_beacon);
    cJSON_AddBoolToObject(autos, "loaded_chocks_release_brake",
                          g->loaded_chocks);
    cJSON_AddBoolToObject(autos, "session_start_ground_services",
                          g->session_start);
    cJSON_AddBoolToObject(autos, "arrival_jetway", g->arrival_jetway);
    cJSON_AddBoolToObject(autos, "departure_jetway", g->departure_jetway);
    cJSON_AddBoolToObject(autos, "pushback", g->pushback);
    cJSON_AddBoolToObject(autos, "pushback_planner", g->pushback_planner);
    return root;
}

/* ---- files -------------------------------------------------------------- */

char *sl_read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long size;

    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0
        || size > SL_CONFIG_MAX_SIZE || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)size + 1);
    if (buf != NULL) {
        size_t n = fread(buf, 1, (size_t)size, f);
        buf[n] = '\0';
    }
    fclose(f);
    return buf;
}

int sl_config_load(sl_config *cfg, const char *path)
{
    char *text;
    FILE *probe;

    sl_config_defaults(cfg);
    probe = fopen(path, "rb");
    if (probe == NULL) {
        SL_INFO("config: %s not found, creating it with defaults", path);
        return sl_config_save(cfg, path);
    }
    fclose(probe);

    text = sl_read_file(path);
    if (text == NULL) {
        SL_ERROR("config: cannot read %s, using defaults", path);
        return -1;
    }
    if (sl_config_parse(cfg, text) != 0) {
        SL_ERROR("config: %s is not a valid JSON object, using defaults",
                 path);
        sl_config_defaults(cfg);
        free(text);
        return -1;
    }
    free(text);
    return 0;
}

int sl_config_save(const sl_config *cfg, const char *path)
{
    cJSON *root = sl_config_options_json(cfg);
    char *text;
    FILE *f;
    int rc = -1;

    if (root == NULL) {
        return -1;
    }
    cJSON_AddNumberToObject(root, "port", cfg->port);
    cJSON_AddBoolToObject(root, "allow_lan", cfg->allow_lan);
    cJSON_AddNumberToObject(root, "state_push_hz", cfg->state_push_hz);
    cJSON_AddStringToObject(root, "log_level",
                            level_to_string(cfg->log_level));
    cJSON_AddStringToObject(cJSON_GetObjectItemCaseSensitive(root, "ui"),
                            "command", cfg->ui_command);
    text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text == NULL) {
        return -1;
    }
    f = fopen(path, "wb");
    if (f != NULL) {
        if (fputs(text, f) >= 0 && fputc('\n', f) != EOF) {
            rc = 0;
        }
        if (fclose(f) != 0) {
            rc = -1;
        }
    }
    if (rc != 0) {
        SL_ERROR("config: cannot write %s", path);
    }
    cJSON_free(text);
    return rc;
}
