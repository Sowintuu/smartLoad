/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Plugin configuration (smartLoad.json in the plugin folder).
 */
#ifndef SL_CONFIG_H
#define SL_CONFIG_H

#include "log.h"

#include <stdint.h>

#define SL_DEFAULT_PORT 52525

typedef struct sl_config {
    uint16_t port;
    int allow_lan;
    double state_push_hz;
    sl_log_level log_level;
} sl_config;

void sl_config_defaults(sl_config *cfg);

/*
 * Parses a JSON document into cfg. Missing or invalid fields keep their
 * current value (invalid ones are logged). Returns 0 on success, -1 if the
 * text is not a JSON object.
 */
int sl_config_parse(sl_config *cfg, const char *json_text);

/*
 * Loads the file into cfg (defaults first). If the file does not exist, it is
 * created with the defaults. Returns 0 on success, -1 on error (cfg holds
 * the defaults then).
 */
int sl_config_load(sl_config *cfg, const char *path);

/* Writes cfg to path. Returns 0 on success. */
int sl_config_save(const sl_config *cfg, const char *path);

#endif /* SL_CONFIG_H */
