/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Plugin configuration (smartLoad.json in the plugin folder).
 */
#ifndef SL_CONFIG_H
#define SL_CONFIG_H

#include "cJSON.h"
#include "ground.h"
#include "log.h"
#include "turn.h"

#include <stdint.h>

#define SL_DEFAULT_PORT 52525

typedef struct sl_config {
    uint16_t port;
    int allow_lan;
    double state_push_hz;
    sl_log_level log_level;
    /* Loading */
    sl_turn_options turn;
    sl_ground_options ground;
    int empty_payload_on_load;  /* remove payload when an aircraft loads */
    double default_pax_weight_kg;
    double default_bag_weight_kg;
    double bags_per_pax;
    /* Control window (docs/SPEC.md, 12.6) */
    int ui_auto_start;    /* start it when a flight is loaded */
    char ui_command[1024]; /* "" = bundled app; only from the file */
} sl_config;

void sl_config_defaults(sl_config *cfg);

/*
 * Applies a JSON object to cfg. Missing or invalid fields keep their current
 * value (invalid ones are logged and counted). Returns the number of invalid
 * fields, or -1 if json is not an object.
 */
int sl_config_apply(sl_config *cfg, const cJSON *json);

/* Same for a JSON text. Returns 0 on success, -1 if not a JSON object. */
int sl_config_parse(sl_config *cfg, const char *json_text);

/* The user-changeable options as sent to the UI (caller frees). */
cJSON *sl_config_options_json(const sl_config *cfg);

/*
 * Loads the file into cfg (defaults first). If the file does not exist, it is
 * created with the defaults. Returns 0 on success, -1 on error (cfg holds
 * the defaults then).
 */
int sl_config_load(sl_config *cfg, const char *path);

/*
 * Reads a small text file (up to 256 KiB) into a NUL-terminated
 * buffer the caller frees. NULL if missing, too large or unreadable.
 */
char *sl_read_file(const char *path);

/* Writes cfg to path. Returns 0 on success. */
int sl_config_save(const sl_config *cfg, const char *path);

#endif /* SL_CONFIG_H */
