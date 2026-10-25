/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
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

void test_config(void)
{
    test_defaults();
    test_parse();
    test_parse_invalid_values();
    test_load_creates_file();
}
