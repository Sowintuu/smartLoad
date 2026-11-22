/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "jetway.h"
#include "sim_io_mock.h"

#include <string.h>

#define TOGGLE "sim/ground_ops/jetway"
#define DOCK "openSAM/dock_jwy"
#define UNDOCK "openSAM/undock_jwy"
#define STATUS "opensam/jetway/status"

static void run(sl_jetway *jw, double seconds, int *result)
{
    double t;

    for (t = 0.0; t < seconds; t += 0.5) {
        *result |= sl_jetway_update(jw, 0.5);
    }
}

static void test_native(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_jetway jw;
    int result = 0;

    sl_jetway_init(&jw, &sim);
    CHECK(jw.provider == SL_JETWAY_NATIVE);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_RETRACTED);
    CHECK(sl_jetway_external(&jw) == -1);

    /* A toggle: sent only when smartLoad's state changes. */
    sl_jetway_set(&jw, 1);
    sl_jetway_set(&jw, 1);
    CHECK(sl_sim_mock_command_count(&mock, TOGGLE) == 1);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_MOVING);
    run(&jw, SL_JETWAY_NATIVE_MOVE_S - 1.0, &result);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_MOVING);
    run(&jw, 1.5, &result);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_DOCKED);
    sl_jetway_set(&jw, 0);
    CHECK(sl_sim_mock_command_count(&mock, TOGGLE) == 2);
    run(&jw, SL_JETWAY_NATIVE_MOVE_S + 1.0, &result);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_RETRACTED);
    CHECK(result == 0);

    /* Found again later: the state is kept. */
    sl_jetway_set(&jw, 1);
    sl_jetway_detect(&jw);
    CHECK(jw.want == 1 && sl_jetway_status_get(&jw) == SL_JW_MOVING);
    /* New flight: retracted, no command. */
    sl_jetway_reset(&jw);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_RETRACTED);
    CHECK(sl_sim_mock_command_count(&mock, TOGGLE) == 3);
}

static void test_opensam(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_jetway jw;
    int result = 0;

    /* openSAM loads after smartLoad: found on the next detection. */
    sl_jetway_init(&jw, &sim);
    CHECK(jw.provider == SL_JETWAY_NATIVE);
    sl_sim_mock_add_opensam(&mock);
    sl_jetway_detect(&jw);
    CHECK(jw.provider == SL_JETWAY_OPENSAM);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_RETRACTED);
    CHECK(sl_jetway_external(&jw) == 0);

    /* Dock: the status follows openSAM. */
    sl_jetway_set(&jw, 1);
    CHECK(sl_sim_mock_command_count(&mock, DOCK) == 1);
    CHECK(sl_sim_mock_command_count(&mock, TOGGLE) == 0);
    sl_sim_mock_set(&mock, STATUS, 0, -1.0f); /* in transit */
    CHECK(sl_jetway_status_get(&jw) == SL_JW_MOVING);
    CHECK(sl_jetway_external(&jw) == -1);
    run(&jw, 30.0, &result);
    sl_sim_mock_set(&mock, STATUS, 0, 2.0f);
    run(&jw, 0.5, &result);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_DOCKED);
    CHECK(sl_jetway_external(&jw) == 1);
    sl_jetway_set(&jw, 1); /* already docked: no command */
    CHECK(sl_sim_mock_command_count(&mock, DOCK) == 1);

    /* Retracted from openSAM's menu: seen as external. */
    sl_sim_mock_set(&mock, STATUS, 0, 1.0f);
    CHECK(sl_jetway_external(&jw) == 0);
    sl_jetway_set(&jw, 0); /* taken over: nothing to send */
    CHECK(sl_sim_mock_command_count(&mock, UNDOCK) == 0);
    CHECK(result == 0);

    /* No jetway at this stand: the request ends after 20 s. */
    sl_sim_mock_set(&mock, STATUS, 0, 0.0f);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_NONE);
    sl_jetway_set(&jw, 1);
    sl_sim_mock_set(&mock, STATUS, 0, 0.0f); /* the mock docks at once */
    run(&jw, SL_JETWAY_NO_JETWAY_S - 1.0, &result);
    CHECK(result == 0);
    run(&jw, 2.0, &result);
    CHECK(result == SL_JETWAY_NO_JETWAY);
    CHECK(jw.want == 0);

    /* Cannot dock: gives up after the timeout and sends it back. */
    result = 0;
    sl_sim_mock_set(&mock, STATUS, 0, 1.0f);
    sl_jetway_set(&jw, 1);
    sl_sim_mock_set(&mock, STATUS, 0, -1.0f);
    run(&jw, SL_JETWAY_TIMEOUT_S - 1.0, &result);
    CHECK(result == 0);
    run(&jw, 2.0, &result);
    CHECK(result == SL_JETWAY_FAILED);
    CHECK(sl_sim_mock_command_count(&mock, UNDOCK) == 1);
}

static void test_no_control(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_jetway jw;
    int i;

    for (i = 0; i < mock.n_cmds; i++) {
        if (strcmp(mock.cmds[i].name, TOGGLE) == 0) {
            mock.cmds[i].name[0] = '\0'; /* X-Plane without jetways */
        }
    }
    sl_jetway_init(&jw, &sim);
    CHECK(jw.provider == SL_JETWAY_NO_CONTROL);
    sl_jetway_set(&jw, 1);
    CHECK(sl_jetway_status_get(&jw) == SL_JW_UNKNOWN);
    CHECK(strcmp(sl_jetway_status_name(SL_JW_DOCKED), "docked") == 0);
    CHECK(strcmp(sl_jetway_provider_name(jw.provider), "none") == 0);
}

void test_jetway(void)
{
    test_native();
    test_opensam();
    test_no_control();
}
