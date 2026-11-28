/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_defaults(void)
{
    sl_config cfg;

    sl_config_defaults(&cfg);
    CHECK(cfg.port == SL_DEFAULT_PORT);
    CHECK(cfg.allow_lan == 0);
    CHECK(cfg.state_push_hz == 2.0);
    CHECK(cfg.log_level == SL_LOG_INFO);
}

static void test_parse(void)
{
    sl_config cfg;

    sl_config_defaults(&cfg);
    CHECK(sl_config_parse(&cfg, "{\"port\": 50000, \"allow_lan\": true,"
                                " \"state_push_hz\": 5,"
                                " \"log_level\": \"DEBUG\"}") == 0);
    CHECK(cfg.port == 50000);
    CHECK(cfg.allow_lan == 1);
    CHECK(cfg.state_push_hz == 5.0);
    CHECK(cfg.log_level == SL_LOG_DEBUG);
}

static void test_parse_invalid_values(void)
{
    sl_config cfg;

    sl_config_defaults(&cfg);
    CHECK(sl_config_parse(&cfg, "{\"port\": 70000, \"allow_lan\": 1,"
                                " \"state_push_hz\": 100,"
                                " \"log_level\": 3}") == 0);
    CHECK(cfg.port == SL_DEFAULT_PORT);
    CHECK(cfg.allow_lan == 0);
    CHECK(cfg.state_push_hz == 2.0);
    CHECK(cfg.log_level == SL_LOG_INFO);

    CHECK(sl_config_parse(&cfg, "not json") == -1);
    CHECK(sl_config_parse(&cfg, "[1, 2]") == -1);
}

static void test_load_creates_file(void)
{
    char dir[] = "/tmp/smartload_test_XXXXXX";
    char path[256];
    sl_config cfg;
    FILE *f;

    if (mkdtemp(dir) == NULL) {
        CHECK(!"mkdtemp failed");
        return;
    }
    snprintf(path, sizeof(path), "%s/smartLoad.json", dir);

    CHECK(sl_config_load(&cfg, path) == 0);
    CHECK(cfg.port == SL_DEFAULT_PORT);
    f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f != NULL) {
        fclose(f);
    }

    cfg.port = 51000;
    CHECK(sl_config_save(&cfg, path) == 0);
    CHECK(sl_config_load(&cfg, path) == 0);
    CHECK(cfg.port == 51000);

    f = fopen(path, "wb");
    if (f != NULL) {
        fputs("{broken", f);
        fclose(f);
    }
    CHECK(sl_config_load(&cfg, path) == -1);
    CHECK(cfg.port == SL_DEFAULT_PORT);

    remove(path);
    rmdir(dir);
}

static void test_loading_options(void)
{
    sl_config cfg;
    sl_config other;
    cJSON *json;

    sl_config_defaults(&cfg);
    CHECK(cfg.turn.engine.parallel == 0);
    CHECK(cfg.empty_payload_on_load == 1);
    CHECK(sl_config_parse(&cfg,
                          "{\"continue_when_paused\": true, \"loading\": {"
                          "\"sequence\": \"parallel\","
                          " \"fuel_with_pax\": false,"
                          " \"boarding_delay_min\": 5,"
                          " \"fuel_rate_kg_min\": 1200,"
                          " \"empty_payload_on_load\": false,"
                          " \"default_pax_weight_kg\": 90,"
                          " \"bags_per_pax\": 0.8}}") == 0);
    CHECK(cfg.turn.continue_when_paused == 1);
    CHECK(cfg.turn.engine.parallel == 1);
    CHECK(cfg.turn.engine.fuel_with_pax == 0);
    CHECK(cfg.turn.engine.boarding_delay_s == 300.0);
    CHECK(cfg.turn.engine.fuel_rate_kg_min == 1200.0);
    CHECK(cfg.empty_payload_on_load == 0);
    CHECK(cfg.default_pax_weight_kg == 90.0);
    CHECK(cfg.bags_per_pax == 0.8);

    /* The options JSON reads back into the same values. */
    json = sl_config_options_json(&cfg);
    sl_config_defaults(&other);
    CHECK(sl_config_apply(&other, json) == 0);
    CHECK(other.turn.engine.parallel == 1);
    CHECK(other.turn.engine.boarding_delay_s == 300.0);
    CHECK(other.bags_per_pax == 0.8);
    cJSON_Delete(json);

    /* Invalid values are counted and ignored. */
    CHECK(sl_config_parse(&cfg, "{\"loading\": {\"sequence\": \"x\","
                                " \"fuel_rate_kg_min\": 1}}") == 0);
    CHECK(cfg.turn.engine.fuel_rate_kg_min == 1200.0);
    json = cJSON_Parse("{\"loading\": {\"fuel_rate_kg_min\": 1}}");
    CHECK(sl_config_apply(&cfg, json) == 1);
    cJSON_Delete(json);
    CHECK(sl_config_apply(&cfg, NULL) == -1);
}

static void test_ui_options(void)
{
    char dir[] = "/tmp/smartload_test_XXXXXX";
    char path[256];
    sl_config cfg;
    cJSON *json;
    const cJSON *ui;

    sl_config_defaults(&cfg);
    CHECK(cfg.ui_auto_start == 0);
    CHECK(cfg.ui_command[0] == '\0');
    CHECK(sl_config_parse(&cfg, "{\"ui\": {\"auto_start\": true,"
                                " \"command\": \"smartload-ui --debug\"}}")
          == 0);
    CHECK(cfg.ui_auto_start == 1);
    CHECK(strcmp(cfg.ui_command, "smartload-ui --debug") == 0);

    /* The command is not part of the options sent to clients. */
    json = sl_config_options_json(&cfg);
    ui = cJSON_GetObjectItemCaseSensitive(json, "ui");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(ui, "auto_start")));
    CHECK(cJSON_GetObjectItemCaseSensitive(ui, "command") == NULL);
    cJSON_Delete(json);

    /* ... but it is kept in the file. */
    if (mkdtemp(dir) == NULL) {
        CHECK(!"mkdtemp failed");
        return;
    }
    snprintf(path, sizeof(path), "%s/smartLoad.json", dir);
    CHECK(sl_config_save(&cfg, path) == 0);
    sl_config_defaults(&cfg);
    CHECK(sl_config_load(&cfg, path) == 0);
    CHECK(cfg.ui_auto_start == 1);
    CHECK(strcmp(cfg.ui_command, "smartload-ui --debug") == 0);
    remove(path);
    rmdir(dir);

    json = cJSON_Parse("{\"ui\": {\"command\": 5, \"auto_start\": 1}}");
    CHECK(sl_config_apply(&cfg, json) == 2);
    cJSON_Delete(json);
    CHECK(strcmp(cfg.ui_command, "smartload-ui --debug") == 0);
    CHECK(sl_config_parse(&cfg, "{\"ui\": []}") == 0);
}

static void test_pushback_options(void)
{
    sl_config cfg;
    sl_config other;
    cJSON *json;

    sl_config_defaults(&cfg);
    CHECK(cfg.ground.pushback == 1 && cfg.ground.pushback_planner == 0);
    CHECK(sl_config_parse(&cfg, "{\"auto\": {\"pushback_planner\": true}}")
          == 0);
    CHECK(cfg.ground.pushback_planner == 1);
    json = sl_config_options_json(&cfg);
    sl_config_defaults(&other);
    CHECK(sl_config_apply(&other, json) == 0);
    CHECK(other.ground.pushback_planner == 1);
    cJSON_Delete(json);
}

void test_config(void)
{
    test_pushback_options();
    test_ui_options();
    test_loading_options();
    test_defaults();
    test_parse();
    test_parse_invalid_values();
    test_load_creates_file();
}
