/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "config.h"

#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>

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
    cfg->port = SL_DEFAULT_PORT;
    cfg->allow_lan = 0;
    cfg->state_push_hz = 2.0;
    cfg->log_level = SL_LOG_INFO;
}

int sl_config_parse(sl_config *cfg, const char *json_text)
{
    cJSON *root = cJSON_Parse(json_text);
    const cJSON *item;

    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return -1;
    }

    item = cJSON_GetObjectItemCaseSensitive(root, "port");
    if (item != NULL) {
        if (cJSON_IsNumber(item) && item->valuedouble >= 1
            && item->valuedouble <= 65535) {
            cfg->port = (uint16_t)item->valuedouble;
        } else {
            SL_WARN("config: invalid 'port', using %u", (unsigned)cfg->port);
        }
    }

    item = cJSON_GetObjectItemCaseSensitive(root, "allow_lan");
    if (item != NULL) {
        if (cJSON_IsBool(item)) {
            cfg->allow_lan = cJSON_IsTrue(item);
        } else {
            SL_WARN("config: invalid 'allow_lan', must be true/false");
        }
    }

    item = cJSON_GetObjectItemCaseSensitive(root, "state_push_hz");
    if (item != NULL) {
        if (cJSON_IsNumber(item) && item->valuedouble >= 0.1
            && item->valuedouble <= 20.0) {
            cfg->state_push_hz = item->valuedouble;
        } else {
            SL_WARN("config: invalid 'state_push_hz', must be 0.1..20");
        }
    }

    item = cJSON_GetObjectItemCaseSensitive(root, "log_level");
    if (item != NULL) {
        if (cJSON_IsString(item)) {
            cfg->log_level =
                sl_log_level_from_string(item->valuestring, cfg->log_level);
        } else {
            SL_WARN("config: invalid 'log_level'");
        }
    }

    cJSON_Delete(root);
    return 0;
}

static char *read_file(const char *path)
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

    text = read_file(path);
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
    cJSON *root = cJSON_CreateObject();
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
