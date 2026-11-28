/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * M1 protocol flows against the app with the mock simulator.
 */
#include "test.h"

#include "jetway.h"
#include "pushback.h"
#include "test_client.h"

#include "engine.h"
#include "profile.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void tick(sl_app *app, sl_sim_mock *mock, double seconds);

static const cJSON *payload(const cJSON *msg)
{
    return cJSON_GetObjectItemCaseSensitive(msg, "payload");
}

/* Number at a dotted path inside the payload, NAN if missing. */
static double num_at(const cJSON *msg, const char *path)
{
    const cJSON *node = payload(msg);
    char buf[128];
    char *part;
    char *save = NULL;

    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    for (part = strtok_r(buf, ".", &save); part != NULL;
         part = strtok_r(NULL, ".", &save)) {
        node = cJSON_GetObjectItemCaseSensitive(node, part);
    }
    return cJSON_IsNumber(node) ? node->valuedouble : NAN;
}

/* Sends a request and returns the ack or error answering it. */
static cJSON *request(test_client *c, sl_app *app, const char *json)
{
    int i;

    client_send(c, json);
    /* state pushes queued during long ticks come first */
    for (i = 0; i < 1000; i++) {
        cJSON *msg = client_recv(c, app, NULL);
        const char *type;
        if (msg == NULL) {
            return NULL;
        }
        type = msg_type(msg);
        if (cJSON_GetObjectItemCaseSensitive(msg, "id") != NULL
            && (strcmp(type, "ack") == 0 || strcmp(type, "error") == 0)) {
            return msg;
        }
        cJSON_Delete(msg);
    }
    return NULL;
}

static int is_ack(cJSON *msg)
{
    int ok = msg != NULL && strcmp(msg_type(msg), "ack") == 0;

    cJSON_Delete(msg);
    return ok;
}

static int error_code_is(cJSON *msg, const char *code)
{
    int ok = msg != NULL && strcmp(msg_type(msg), "error") == 0
             && strcmp(payload_str(msg, "code"), code) == 0;

    cJSON_Delete(msg);
    return ok;
}

static cJSON *get_state(test_client *c, sl_app *app)
{
    client_send(c, "{\"type\":\"get_state\",\"id\":\"s\"}\n");
    for (;;) {
        cJSON *msg = expect(c, app, "state");
        if (msg == NULL
            || cJSON_GetObjectItemCaseSensitive(msg, "id") != NULL) {
            return msg;
        }
        cJSON_Delete(msg);
    }
}

static void connect_and_greet(test_client *c, sl_app *app)
{
    cJSON *msg;

    CHECK(client_connect(c, sl_app_port(app)) == 0);
    client_send(c, "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(c, app, "welcome");
    CHECK(msg != NULL);
    cJSON_Delete(msg);
}

static void test_aircraft_setup(void)
{
    sl_sim_mock mock;
    sl_app *app;
    test_client c;
    cJSON *msg;
    const cJSON *tanks;

    app = make_app(&mock);
    /* Parked: the default payload was removed, fuel kept. */
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 0.0f);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fuel", 0)
          == 1500.0f);

    CHECK(client_connect(&c, sl_app_port(app)) == 0);
    client_send(&c, "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(&c, app, "options");
    CHECK(msg != NULL);
    CHECK(num_at(msg, "loading.fuel_rate_kg_min") == 600.0);
    cJSON_Delete(msg);
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL && strcmp(payload_str(msg, "adapter"), "generic") == 0);
    tanks = cJSON_GetObjectItemCaseSensitive(payload(msg), "tanks");
    CHECK(cJSON_GetArraySize(tanks) == 3);
    CHECK(strcmp(cJSON_GetArrayItem(tanks, 1)->child->valuestring,
                 "Center") == 0);
    CHECK(fabs(num_at(msg, "limits.fuel_capacity_kg") - 18700.0) < 1.0);
    cJSON_Delete(msg);
    msg = expect(&c, app, "state");
    CHECK(msg != NULL && strcmp(payload_str(msg, "state"), "IDLE") == 0);
    CHECK(num_at(msg, "current.fuel_kg") == 3000.0);
    cJSON_Delete(msg);
    close(c.fd);
    sl_app_destroy(app);

    /* Session start in the air: payload is kept and counted as cargo. */
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_config cfg;
    sl_config_defaults(&cfg);
    cfg.port = 0;
    sl_sim_mock_set(&mock, "sim/flightmodel/failures/onground_any", 0, 0);
    sl_sim_mock_set(&mock, "sim/flightmodel/engine/ENGN_running", 0, 1);
    app = sl_app_create(&cfg, &sim, NULL);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 1500.0f);
    connect_and_greet(&c, app);
    msg = get_state(&c, app);
    CHECK(msg != NULL && strcmp(payload_str(msg, "state"), "DEPARTED") == 0);
    CHECK(num_at(msg, "current.cargo_kg") == 1500.0);
    cJSON_Delete(msg);
    close(c.fd);
    sl_app_destroy(app);
}

static void test_load_and_unload(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    float fuel;

    connect_and_greet(&c, app);

    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"start\",\"id\":1}\n"),
                        "no_loadsheet"));
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_loadsheet\",\"id\":2,"
                "\"payload\":{\"pax\":100}}\n"),
        "bad_value"));
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_loadsheet\",\"id\":3,"
                "\"payload\":{\"pax\":10.5,\"block_fuel_kg\":1}}\n"),
        "bad_value"));
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_loadsheet\",\"id\":4,"
                "\"payload\":{\"pax\":5000,\"block_fuel_kg\":1}}\n"),
        "bad_value"));

    /* Bags default to bags_per_pax (1.0) x pax. */
    CHECK(is_ack(request(
        &c, app,
        "{\"type\":\"set_loadsheet\",\"id\":5,\"payload\":{"
        "\"pax\":120,\"pax_weight_kg\":80,\"cargo_kg\":800,"
        "\"block_fuel_kg\":9000,\"source\":\"manual\","
        "\"flight\":{\"callsign\":\"TEST1\",\"origin\":\"EDDM\","
        "\"destination\":\"LEPA\"}}}\n")));
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "PLANNED") == 0);
    CHECK(num_at(msg, "loadsheet.bags.count") == 120.0);
    CHECK(num_at(msg, "target.pax") == 120.0);
    CHECK(num_at(msg, "target.fuel_kg") == 9000.0);
    cJSON_Delete(msg);

    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_time_factor\",\"id\":6,"
                "\"payload\":{\"factor\":3}}\n"),
        "bad_value"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":7,"
                         "\"payload\":{\"factor\":0}}\n")));
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"start\",\"id\":8,"
                "\"payload\":{\"ops\":[\"pax\",\"tea\"]}}\n"),
        "bad_value"));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":9}\n")));

    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "LOADED") == 0);
    CHECK(num_at(msg, "weights.payload_kg") == 120 * 80 + 120 * 15 + 800);
    cJSON_Delete(msg);
    CHECK(fabsf(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
                - (120 * 80 + 120 * 15 + 800)) < 0.5f);
    fuel = sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fuel", 0)
           + sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fuel", 1)
           + sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fuel", 2);
    /* 9000 kg ordered, 3000 kg on board: a little more is fuelled. */
    CHECK(fuel >= 9000.0f);
    CHECK(fuel <= 9000.0f + sl_engine_overfill_max(6000.0) + 0.5f);

    /* Fuel burnt by the sim is picked up. */
    sl_sim_mock_set(&mock, "sim/flightmodel/weight/m_fuel", 0, 4000.0f);
    msg = get_state(&c, app);
    CHECK(num_at(msg, "current.fuel_kg") < 9000.0);
    cJSON_Delete(msg);

    CHECK(is_ack(request(&c, app, "{\"type\":\"deboard\",\"id\":10}\n")));
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "IDLE") == 0);
    cJSON_Delete(msg);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 0.0f);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"deboard\",\"id\":11}\n"),
                        "nothing_to_unload"));

    close(c.fd);
    sl_app_destroy(app);
}

/* ui.command only comes from the file; "bye" when the plugin stops. */
static void test_ui_options_and_bye(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;

    sl_config_defaults(&cfg);
    cfg.port = 0;
    snprintf(cfg.ui_command, sizeof(cfg.ui_command), "smartload-ui");
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    CHECK(sl_app_client_count(app) == 1);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_options\",\"id\":1,\"payload\":"
                         "{\"ui\":{\"auto_start\":true,"
                         "\"command\":\"other-program\"}}}\n")));
    msg = expect(&c, app, "options");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "ui"),
        "auto_start")));
    cJSON_Delete(msg);
    CHECK(sl_app_config(app)->ui_auto_start == 1);
    CHECK(strcmp(sl_app_config(app)->ui_command, "smartload-ui") == 0);

    sl_app_destroy(app);
    msg = expect(&c, NULL, "bye"); /* the app is gone: only reads */
    CHECK(msg != NULL && strcmp(payload_str(msg, "reason"), "stopping") == 0);
    cJSON_Delete(msg);
    close(c.fd);
}

static void test_real_time_and_options(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    int i;

    connect_and_greet(&c, app);
    /* The jetway docked at session start has arrived. */
    tick(app, &mock, SL_JETWAY_NATIVE_MOVE_S + 1.0);
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_options\",\"id\":1,"
                "\"payload\":{\"loading\":{\"sequence\":\"random\"}}}\n"),
        "bad_value"));
    CHECK(is_ack(request(
        &c, app,
        "{\"type\":\"set_options\",\"id\":2,\"payload\":{\"loading\":"
        "{\"sequence\":\"parallel\",\"fuel_rate_kg_min\":1000}}}\n")));
    msg = expect(&c, app, "options");
    CHECK(msg != NULL
          && strcmp(cJSON_GetObjectItemCaseSensitive(
                        cJSON_GetObjectItemCaseSensitive(payload(msg),
                                                         "loading"),
                        "sequence")
                        ->valuestring,
                    "parallel") == 0);
    cJSON_Delete(msg);

    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":3,\"payload\":"
                         "{\"pax\":60,\"block_fuel_kg\":5000}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":4}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":5,"
                         "\"payload\":{\"factor\":10}}\n")));
    /* 15 real seconds at 10x = 150 simulated seconds. */
    g_recv_dt = 0.0;
    for (i = 0; i < 150; i++) {
        sl_app_tick(app, 0.1);
        mock.time += 0.1;
    }
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "LOADING") == 0);
    CHECK(num_at(msg, "current.pax") > 0.0);
    CHECK(num_at(msg, "current.fuel_kg") > 3000.0);
    CHECK(num_at(msg, "eta_s") > 0.0);
    CHECK(num_at(msg, "ops.fuel.progress") > 0.0);
    cJSON_Delete(msg);

    CHECK(is_ack(request(&c, app, "{\"type\":\"pause\",\"id\":6}\n")));
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "PAUSED") == 0);
    cJSON_Delete(msg);
    CHECK(is_ack(request(&c, app, "{\"type\":\"instant\",\"id\":7}\n")));
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "LOADED") == 0);
    CHECK(num_at(msg, "current.pax") == 60.0);
    cJSON_Delete(msg);
    g_recv_dt = 0.01;

    close(c.fd);
    sl_app_destroy(app);
}

static void test_limits_and_plan(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    const cJSON *exceeded;

    connect_and_greet(&c, app);
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":{"
                "\"pax\":10,\"block_fuel_kg\":1000,"
                "\"fuel\":{\"taxi_kg\":500,\"trip_kg\":600}}}\n"),
        "bad_value"));
    CHECK(error_code_is(
        request(&c, app,
                "{\"type\":\"set_loadsheet\",\"id\":2,\"payload\":{"
                "\"pax\":10,\"block_fuel_kg\":1000,\"plan\":[1]}}\n"),
        "bad_value"));

    /* 105 x 100 kg pax, MZFW 50 t is exceeded (OEW 40.8 t + 10.5 t). */
    CHECK(is_ack(request(
        &c, app,
        "{\"type\":\"set_loadsheet\",\"id\":3,\"payload\":{"
        "\"source\":\"simbrief\",\"pax\":105,\"pax_weight_kg\":100,"
        "\"bags\":{\"count\":0},\"block_fuel_kg\":5505,"
        "\"fuel\":{\"taxi_kg\":200,\"trip_kg\":2619},"
        "\"limits\":{\"mzfw_kg\":50000,\"mtow_kg\":65119,"
        "\"mlw_kg\":62500,\"max_pax\":126},"
        "\"flight\":{\"callsign\":\"DLH2061\",\"registration\":\"D-AXXX\"},"
        "\"plan\":{\"zfw_kg\":51323}}}\n")));
    msg = get_state(&c, app);
    CHECK(num_at(msg, "target_weights.zfw_kg") == 40800.0 + 10500.0);
    CHECK(num_at(msg, "target_weights.tow_kg")
          == 40800.0 + 10500.0 + 5505.0 - 200.0);
    CHECK(num_at(msg, "target_weights.law_kg")
          == 40800.0 + 10500.0 + 5505.0 - 200.0 - 2619.0);
    CHECK(num_at(msg, "limits.mzfw_kg") == 50000.0);
    CHECK(num_at(msg, "limits.mtow_kg") == 65119.0);
    CHECK(num_at(msg, "limits.seats") == 126.0);
    exceeded = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "limits"), "exceeded");
    CHECK(cJSON_GetArraySize(exceeded) == 1
          && strcmp(cJSON_GetArrayItem(exceeded, 0)->valuestring, "MZFW")
                 == 0);
    CHECK(num_at(msg, "loadsheet.plan.zfw_kg") == 51323.0);
    CHECK(num_at(msg, "loadsheet.fuel.trip_kg") == 2619.0);
    CHECK(num_at(msg, "loadsheet.limits.max_pax") == 126.0);
    cJSON_Delete(msg);

    /* Warn only by default; with the option, start is refused. */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_options\",\"id\":4,\"payload\":"
                         "{\"loading\":{\"block_above_limits\":true}}}\n")));
    CHECK(error_code_is(request(&c, app, "{\"type\":\"start\",\"id\":5}\n"),
                        "limit_exceeded"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_options\",\"id\":6,\"payload\":"
                         "{\"loading\":{\"block_above_limits\":false}}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":7}\n")));

    close(c.fd);
    sl_app_destroy(app);
}

static int bool_at(const cJSON *msg, const char *key)
{
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(payload(msg), "ground");

    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(g, key));
}

static void tick(sl_app *app, sl_sim_mock *mock, double seconds)
{
    double t;

    for (t = 0.0; t < seconds; t += 0.1) {
        mock->time += 0.1;
        sl_app_tick(app, 0.1);
    }
}

/* Ticks until the first passengers are aboard (rates are random). */
static int tick_until_boarding(sl_app *app, sl_sim_mock *mock)
{
    sl_status st;
    double t;

    for (t = 0.0; t < 300.0; t += 0.5) {
        tick(app, mock, 0.5);
        sl_app_status(app, &st);
        if (st.pax_on_board > 0) {
            return 1;
        }
    }
    return 0;
}

#define GPU_REF "sim/cockpit/electrical/gpu_on"
#define BRAKE_REF "sim/flightmodel/controls/parkbrake"
#define BEACON_REF "sim/cockpit2/switches/beacon_on"
#define ENGINE_REF "sim/flightmodel/engine/ENGN_running"
#define CHOCKED_REF "sim/flightmodel2/gear/is_chocked"
#define VOLTS_REF "sim/cockpit2/electrical/GPU_generator_volts"
#define GPU_CMD "sim/ground_ops/toggle_gpu_request"

static void test_ground_services(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    sl_status st;

    /* Session start at the gate: X-Plane's chocks and GPU cart in place;
     * the EXT PWR switch is left to the pilot. */
    CHECK(sl_sim_mock_get(&mock, CHOCKED_REF, 0) == 1.0f);
    CHECK(sl_sim_mock_get(&mock, VOLTS_REF, 0) == 115.0f);
    CHECK(sl_sim_mock_get(&mock, GPU_REF, 0) == 0.0f);
    sl_app_status(app, &st);
    CHECK(st.chocks == 1 && st.gpu == 1 && st.state == SL_STATE_IDLE);

    connect_and_greet(&c, app);
    g_recv_dt = 0.0;
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"ground\",\"id\":1,"
                                "\"payload\":{\"chocks\":1}}\n"),
                        "bad_value"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"ground\",\"id\":2,"
                         "\"payload\":{\"gpu\":false}}\n")));
    CHECK(sl_sim_mock_get(&mock, VOLTS_REF, 0) == 0.0f);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"ground\",\"id\":3,"
                         "\"payload\":{\"gpu\":true}}\n")));
    CHECK(sl_sim_mock_get(&mock, VOLTS_REF, 0) == 115.0f);
    CHECK(sl_sim_mock_command_count(&mock, GPU_CMD) == 3);
    msg = get_state(&c, app);
    CHECK(bool_at(msg, "chocks") && bool_at(msg, "gpu"));
    CHECK(!bool_at(msg, "ext_pwr"));
    cJSON_Delete(msg);
    sl_sim_mock_set(&mock, GPU_REF, 0, 1.0f); /* pilot: EXT PWR on */
    msg = get_state(&c, app);
    CHECK(bool_at(msg, "ext_pwr"));
    CHECK(!bool_at(msg, "departure_armed"));
    cJSON_Delete(msg);

    /* Load instantly; LOADED arms the departure rules. */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":4,\"payload\":"
                         "{\"pax\":50,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":5,"
                         "\"payload\":{\"factor\":0}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":6}\n")));
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "LOADED") == 0);
    CHECK(bool_at(msg, "departure_armed"));
    cJSON_Delete(msg);

    /* Loaded: the aircraft rests on the chocks, parking brake released
     * (O-12). The pilot sets it again before pushback. */
    tick(app, &mock, 0.5);
    CHECK(sl_sim_mock_get(&mock, BRAKE_REF, 0) == 0.0f);
    sl_app_status(app, &st);
    CHECK(st.chocks == 1);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.chocks == 0); /* brake set again -> chocks removed */
    sl_app_run_command(app, SL_CMD_CHOCKS_TOGGLE);

    /* EXT PWR off in the cockpit -> GPU removed. */
    sl_sim_mock_set(&mock, GPU_REF, 0, 0.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.gpu == 0 && st.chocks == 1);
    CHECK(sl_sim_mock_get(&mock, VOLTS_REF, 0) == 0.0f);

    /* Beacon on -> chocks removed; engines on -> departed. */
    sl_sim_mock_set(&mock, BEACON_REF, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.chocks == 0);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED);

    /* Arrival: chocks, GPU and deboarding (instant time factor). */
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, BEACON_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 1.0f);
    tick(app, &mock, 11.0);
    sl_app_status(app, &st);
    CHECK(st.chocks == 1 && st.gpu == 1);
    CHECK(sl_sim_mock_get(&mock, CHOCKED_REF, 0) == 1.0f);
    CHECK(sl_sim_mock_get(&mock, VOLTS_REF, 0) == 115.0f);
    CHECK(st.pax_on_board == 0);
    CHECK(st.state == SL_STATE_IDLE);
    g_recv_dt = 0.01;
    close(c.fd);

    /* X-Plane commands. */
    sl_app_run_command(app, SL_CMD_CHOCKS_TOGGLE);
    sl_app_status(app, &st);
    CHECK(st.chocks == 0);
    sl_app_run_command(app, SL_CMD_GPU_TOGGLE);
    sl_app_status(app, &st);
    CHECK(st.gpu == 0);

    /* Chocks placed from X-Plane's menu are taken over, but only after
     * smartLoad's own change has had time to show. */
    CHECK(sl_sim_mock_get(&mock, CHOCKED_REF, 0) == 0.0f);
    sl_sim_mock_set(&mock, CHOCKED_REF, 1, 1.0f);
    tick(app, &mock, 1.0);
    sl_app_status(app, &st);
    CHECK(st.chocks == 0);
    tick(app, &mock, 1.5);
    sl_app_status(app, &st);
    CHECK(st.chocks == 1);
    sl_app_run_command(app, SL_CMD_START); /* no loadsheet: warning only */
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_IDLE);
    CHECK(strcmp(sl_command_name(SL_CMD_READY),
                 "smartLoad/ready_for_departure") == 0);
    sl_app_destroy(app);
}

/* X-Plane loads the aircraft (or a new flight) before placing it: the
 * setup must wait until the sim has settled. */
static void test_deferred_setup(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_config cfg;
    sl_app *app;
    sl_status st;

    sl_config_defaults(&cfg);
    cfg.port = 0;
    sl_sim_mock_set(&mock, "sim/flightmodel/failures/onground_any", 0, 0);
    app = sl_app_create(&cfg, &sim, NULL);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED);

    /* New flight at the gate; X-Plane applies its payload after the
     * message. */
    sl_app_aircraft_loaded(app, 1);
    sl_sim_mock_set(&mock, "sim/flightmodel/failures/onground_any", 0, 1);
    sl_sim_mock_set(&mock, "sim/flightmodel/weight/m_fixed", 0, 800.0f);
    tick(app, &mock, 1.0);
    sl_app_tick(app, 60.0); /* loading time: counts as one short tick */
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 800.0f);

    tick(app, &mock, SL_APP_SETTLE_S);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_IDLE);
    CHECK(st.chocks == 1 && st.gpu == 1);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 0.0f);
    sl_app_destroy(app);
}

#define SET_WEIGHT_CMD "AirbusFBW/SetWeightAndCG"

/* A ToLiss as the mock shows it: last loading kept (97 pax). */
static sl_sim_io make_toliss(sl_sim_mock *mock)
{
    sl_sim_io sim = sl_sim_mock_init(mock);

    snprintf(mock->aircraft.author, sizeof(mock->aircraft.author),
             "Gliding Kiwi");
    sl_sim_mock_define(mock, "AirbusFBW/NoPax", 1);
    sl_sim_mock_set(mock, "AirbusFBW/NoPax", 0, 97.0f);
    sl_sim_mock_define(mock, "AirbusFBW/PaxDistrib", 1);
    sl_sim_mock_define(mock, "AirbusFBW/FwdCargo", 1);
    sl_sim_mock_define(mock, "AirbusFBW/AftCargo", 1);
    sl_sim_mock_define(mock, "AirbusFBW/WriteFOB", 1);
    sl_sim_mock_define(mock, "AirbusFBW/Chocks", 1);
    sl_sim_mock_define(mock, "AirbusFBW/EnableExternalPower", 1);
    sl_sim_mock_define(mock, "AirbusFBW/ElecOHPArray", 16);
    sl_sim_mock_define(mock, "AirbusFBW/PaxDoorModeArray", 8);
    sl_sim_mock_define(mock, "AirbusFBW/CargoDoorModeArray", 4);
    sl_sim_mock_define(mock, "AirbusFBW/PaxDoorArray", 16);
    sl_sim_mock_define(mock, "AirbusFBW/CargoDoorArray", 4);
    sl_sim_mock_define(mock, "AirbusFBW/CGLocationPercent", 1);
    sl_sim_mock_set(mock, "AirbusFBW/CGLocationPercent", 0, 27.5f);
    sl_sim_mock_define(mock, "AirbusFBW/ParkBrake", 1);
    sl_sim_mock_set(mock, "AirbusFBW/ParkBrake", 0, 1.0f);
    sl_sim_mock_define(mock, "AirbusFBW/SeatBeltSignsOn", 1);
    sl_sim_mock_define_command(mock, "toliss_airbus/park_brake_release");
    sl_sim_mock_define_command(mock, SET_WEIGHT_CMD);
    sl_sim_mock_set(mock, "sim/flightmodel/weight/m_fixed", 0, 11500.0f);
    return sim;
}

static void test_toliss(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = make_toliss(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;
    sl_status st;
    int applies;

    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);

    /* Parked: emptied through the ToLiss interface; crew/catering (1800 kg
     * in m_fixed) count as DOW. */
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/NoPax", 0) == 0.0f);
    CHECK(sl_sim_mock_command_count(&mock, SET_WEIGHT_CMD) == 1);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 1800.0f);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/Chocks", 0) == 1.0f);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/EnableExternalPower", 0)
          == 1.0f);
    /* Flight start on the chocks: parking brake lever released (8.5). */
    tick(app, &mock, 0.5);
    CHECK(sl_sim_mock_command_count(&mock, "toliss_airbus/park_brake_release")
          == 1);

    connect_and_greet(&c, app);
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL && strcmp(payload_str(msg, "adapter"), "toliss") == 0);
    CHECK(num_at(msg, "limits.oew_kg") == 40800.0 + 1800.0);
    cJSON_Delete(msg);

    /* Real-time loading: applied at most every 2 s. */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":100,\"cargo_kg\":1000,"
                         "\"block_fuel_kg\":5000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":3}\n")));
    applies = sl_sim_mock_command_count(&mock, SET_WEIGHT_CMD);
    tick(app, &mock, 20.0);
    applies = sl_sim_mock_command_count(&mock, SET_WEIGHT_CMD) - applies;
    CHECK(applies >= 5 && applies <= 11);

    /* Finish: final values at once, with the mass of smartLoad's load:
     * holds = 100 bags x 15 + 1000 + 100 x (84 - 100) = 900 kg. */
    CHECK(is_ack(request(&c, app, "{\"type\":\"instant\",\"id\":4}\n")));
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_LOADED);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/NoPax", 0) == 100.0f);
    CHECK(fabs(sl_sim_mock_get(&mock, "AirbusFBW/FwdCargo", 0)
               + sl_sim_mock_get(&mock, "AirbusFBW/AftCargo", 0) - 900.0)
          < 0.5);
    CHECK(fabs(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
               - (1800.0 + 100 * 84.0 + 100 * 15.0 + 1000.0))
          < 0.5);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/WriteFOB", 0) >= 5000.0f);
    /* Loaded: chocks in place, the ToLiss parking brake lever released
     * with its own command (once more; the mock lever does not move). */
    tick(app, &mock, 1.0);
    CHECK(sl_sim_mock_command_count(&mock, "toliss_airbus/park_brake_release")
          == 2);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/PaxDistrib", 0) > 0.3f
          && sl_sim_mock_get(&mock, "AirbusFBW/PaxDistrib", 0) < 0.7f);

    /* Probe: ToLiss names after the generic ones; EnableExternalPowerB is
     * not in the mock. */
    msg = sl_app_probe(app);
    CHECK(cJSON_GetObjectItemCaseSensitive(msg, "missing")->valueint == 1);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(msg, "adapter")
                     ->valuestring,
                 "toliss")
          == 0);
    cJSON_Delete(msg);

    msg = get_state(&c, app);
    CHECK(num_at(msg, "cg_mac_pct") == 27.5);
    cJSON_Delete(msg);

    /* EXT PWR pushbutton from ElecOHPArray[3]. */
    sl_sim_mock_set(&mock, "AirbusFBW/ElecOHPArray", 3, 1.0f);
    msg = get_state(&c, app);
    CHECK(bool_at(msg, "ext_pwr"));
    cJSON_Delete(msg);
    close(c.fd);
    sl_app_destroy(app);

    /* Not a ToLiss although its datarefs exist (flown earlier). */
    sim = make_toliss(&mock);
    snprintf(mock.aircraft.author, sizeof(mock.aircraft.author), "Laminar");
    app = sl_app_create(&cfg, &sim, NULL);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/NoPax", 0) == 97.0f);
    CHECK(sl_sim_mock_command_count(&mock, SET_WEIGHT_CMD) == 0);
    sl_app_destroy(app);
}

#define PAX_MODE "AirbusFBW/PaxDoorModeArray"
#define CARGO_MODE "AirbusFBW/CargoDoorModeArray"

static int op_blocked_by(const cJSON *state, const char *op, const char *why)
{
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(payload(state), "ops"), op),
        "blocked");
    return cJSON_IsString(b) && strstr(b->valuestring, why) != NULL;
}

static void test_doors_and_distribution(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = make_toliss(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;
    sl_status st;

    sl_config_defaults(&cfg);
    cfg.port = 0;
    /* ToLiss AUTO mode: doors open at the gate */
    sl_sim_mock_set(&mock, PAX_MODE, 0, 1.0f);
    sl_sim_mock_set(&mock, "AirbusFBW/PaxDoorArray", 0, 1.0f);
    app = sl_app_create(&cfg, &sim, NULL);
    /* Taken over: everything closed. */
    CHECK(sl_sim_mock_get(&mock, PAX_MODE, 0) == 0.0f);
    CHECK(sl_sim_mock_get(&mock, CARGO_MODE, 1) == 0.0f);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/PaxDoorArray", 0) == 0.0f);

    connect_and_greet(&c, app);
    /* Invalid door / zone values */
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"set_loadsheet\",\"id\":1,"
                                "\"payload\":{\"pax\":10,\"block_fuel_kg\":"
                                "4500,\"doors\":[\"L9\"]}}\n"),
                        "bad_value"));
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"set_loadsheet\",\"id\":2,"
                                "\"payload\":{\"pax\":10,\"block_fuel_kg\":"
                                "4500,\"pax_zones\":[3,4]}}\n"),
                        "bad_value"));
    /* Manual zones and holds */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":3,\"payload\":"
                         "{\"pax\":100,\"pax_zones\":[20,80],\"bags\":"
                         "{\"count\":0},\"hold_cargo_kg\":[300,0],"
                         "\"block_fuel_kg\":4500,\"doors\":[\"L1\"]}}\n")));
    msg = get_state(&c, app);
    CHECK(num_at(msg, "target.pax") == 100.0);
    CHECK(num_at(msg, "target.cargo_kg") == 300.0);
    CHECK(strcmp(payload_str(msg, "state"), "PLANNED") == 0);
    cJSON_Delete(msg);

    /* Start: L1 and the forward cargo door open, the aft one stays shut */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":4,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":5}\n")));
    tick(app, &mock, 1.0);
    /* The jetway docked at session start is still moving (X-Plane's,
     * 45 s): L1 waits for it. */
    CHECK(sl_sim_mock_get(&mock, PAX_MODE, 0) == 0.0f);
    CHECK(sl_sim_mock_get(&mock, CARGO_MODE, 0) == 2.0f);
    CHECK(sl_sim_mock_get(&mock, CARGO_MODE, 1) == 0.0f);
    tick(app, &mock, SL_JETWAY_NATIVE_MOVE_S);
    CHECK(sl_sim_mock_get(&mock, PAX_MODE, 0) == 2.0f);

    /* The user closes L1 during boarding: boarding waits. */
    CHECK(tick_until_boarding(app, &mock));
    sl_app_status(app, &st);
    CHECK(st.pax_on_board > 0 && st.pax_on_board < 100);
    sl_sim_mock_set(&mock, "AirbusFBW/PaxDoorArray", 0, 0.0f);
    tick(app, &mock, 1.0);
    msg = get_state(&c, app);
    CHECK(op_blocked_by(msg, "pax", "waiting for door"));
    cJSON_Delete(msg);
    sl_sim_mock_set(&mock, "AirbusFBW/PaxDoorArray", 0, 1.0f);
    tick(app, &mock, 0.5);

    /* Done: the doors close 1-3 min (sim time) after the work. */
    CHECK(is_ack(request(&c, app, "{\"type\":\"instant\",\"id\":6}\n")));
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_LOADED && st.pax_on_board == 100);
    tick(app, &mock, 1.0);
    CHECK(sl_sim_mock_get(&mock, PAX_MODE, 0) == 2.0f);
    tick(app, &mock, 20.0); /* 200 s sim time at 10x */
    CHECK(sl_sim_mock_get(&mock, PAX_MODE, 0) == 0.0f);
    CHECK(sl_sim_mock_get(&mock, CARGO_MODE, 0) == 0.0f);
    /* Boarded, doors closed: the jetway retracts 1-2 min later. */
    tick(app, &mock, 13.0);
    sl_app_status(app, &st);
    CHECK(st.jetway == 0);
    CHECK(sl_sim_mock_command_count(&mock, "sim/ground_ops/jetway") == 2);
    close(c.fd);
    sl_app_destroy(app);
}

#define FIXED_REF "sim/flightmodel/weight/m_fixed"

static void test_external_changes(void)
{
    double bags;
    sl_sim_mock mock;
    sl_sim_io sim;
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;
    sl_status st;

    /* Generic, idle: 500 kg put in with X-Plane's W&B dialog. */
    app = make_app(&mock);
    connect_and_greet(&c, app);
    sl_sim_mock_set(&mock, FIXED_REF, 0, 500.0f);
    tick(app, &mock, 3.0);
    msg = get_state(&c, app);
    CHECK(num_at(msg, "current.cargo_kg") == 500.0);
    CHECK(strcmp(payload_str(msg, "state"), "IDLE") == 0);
    cJSON_Delete(msg);

    /* Generic, boarding: someone removes the payload -> paused, all of it
     * counted as freight (0 kg). */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":100,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":3}\n")));
    CHECK(tick_until_boarding(app, &mock));
    sl_app_status(app, &st);
    CHECK(st.pax_on_board > 0 && st.state == SL_STATE_LOADING);
    sl_sim_mock_set(&mock, FIXED_REF, 0, 0.0f);
    tick(app, &mock, 3.0);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_PAUSED && st.pax_on_board == 0);
    /* No fight: the next ticks leave the aircraft alone. */
    tick(app, &mock, 5.0);
    CHECK(sl_sim_mock_get(&mock, FIXED_REF, 0) == 0.0f);
    close(c.fd);
    sl_app_destroy(app);

    /* ToLiss: ISCS sets 50 pax during boarding. */
    sim = make_toliss(&mock);
    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":100,\"block_fuel_kg\":4500}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":3}\n")));
    CHECK(tick_until_boarding(app, &mock));
    sl_app_status(app, &st);
    CHECK(st.pax_on_board > 0 && st.state == SL_STATE_LOADING);
    sl_sim_mock_set(&mock, "AirbusFBW/NoPax", 0, 50.0f);
    tick(app, &mock, 0.1);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_PAUSED && st.pax_on_board == 50);
    /* Only the pax changed: the bags loaded so far stay (a re-read of the
     * holds would count them as freight, bags 0). */
    msg = get_state(&c, app);
    bags = num_at(msg, "current.bags");
    cJSON_Delete(msg);
    CHECK(bags > 0.0);
    tick(app, &mock, 5.0);
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/NoPax", 0) == 50.0f);
    /* Resume: smartLoad boards the rest from there. */
    CHECK(is_ack(request(&c, app, "{\"type\":\"resume\",\"id\":4}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"instant\",\"id\":5}\n")));
    CHECK(sl_sim_mock_get(&mock, "AirbusFBW/NoPax", 0) == 100.0f);
    close(c.fd);
    sl_app_destroy(app);
}

/* A profile mapping zones and holds to payload stations: exact CG. */
static void test_stations(void)
{
    char dir[] = "/tmp/sl_stations_XXXXXX";
    char path[256];
    sl_sim_mock mock;
    sl_sim_io sim;
    sl_config cfg;
    sl_app *app;
    test_client c;
    FILE *f;

    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/smartLoad.json", dir);
    f = fopen(path, "wb");
    if (f != NULL) {
        fputs("{\"schema_version\":1,\"id\":\"st\",\"cabin\":{\"zones\":["
              "{\"name\":\"F\",\"seats\":50,\"station\":0},"
              "{\"name\":\"A\",\"seats\":50,\"station\":2}]},"
              "\"holds\":[{\"name\":\"H\",\"station\":3}]}",
              f);
        fclose(f);
    }
    sim = sl_sim_mock_init(&mock);
    snprintf(mock.aircraft.acf_path, sizeof(mock.aircraft.acf_path),
             "%s/mock.acf", dir);
    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":100,\"bags\":{\"count\":10},"
                         "\"cargo_kg\":350,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":0}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":3}\n")));
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_stations", 0)
          == 50 * 84.0f);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_stations", 2)
          == 50 * 84.0f);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_stations", 3)
          == 10 * 15.0f + 350.0f);
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 100 * 84.0f + 500.0f);
    close(c.fd);
    sl_app_destroy(app);
    remove(path);
    rmdir(dir);
}

/* Pax after 60 s (10x) of a seeded run with pax only, then fuel added. */
static int seeded_run(int *fuel_running)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    sl_status st;

    connect_and_greet(&c, app);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":150,\"block_fuel_kg\":9000,"
                         "\"seed\":7}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"start\",\"id\":3,"
                         "\"payload\":{\"ops\":[\"pax\"]}}\n")));
    tick(app, &mock, 60.0);
    msg = get_state(&c, app);
    CHECK(strcmp(payload_str(msg, "state"), "LOADING") == 0);
    CHECK(num_at(msg, "loadsheet.seed") == 7.0);
    CHECK(num_at(msg, "current.fuel_kg") == 3000.0); /* no fuelling yet */
    cJSON_Delete(msg);
    /* "Start fuelling" while boarding runs */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"start\",\"id\":4,"
                         "\"payload\":{\"ops\":[\"fuel\"]}}\n")));
    tick(app, &mock, 60.0); /* includes the fuel truck's setup */
    msg = get_state(&c, app);
    *fuel_running = num_at(msg, "current.fuel_kg") > 3000.0;
    cJSON_Delete(msg);
    sl_app_status(app, &st);
    close(c.fd);
    sl_app_destroy(app);
    return st.pax_on_board;
}

static void test_seed_and_single_ops(void)
{
    int fuel_a = 0;
    int fuel_b = 0;
    int pax_a = seeded_run(&fuel_a);
    int pax_b = seeded_run(&fuel_b);

    CHECK(pax_a > 0 && pax_a == pax_b);
    CHECK(fuel_a && fuel_b);
}

/* Expert: adapter override and per-flight door rates. */
static void test_adapter_override_and_door_rates(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = make_toliss(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;

    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"set_loadsheet\",\"id\":1,"
                                "\"payload\":{\"pax\":10,\"block_fuel_kg\":"
                                "4500,\"door_rates\":{\"L7\":20}}}\n"),
                        "bad_value"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":2,\"payload\":"
                         "{\"pax\":10,\"block_fuel_kg\":4500,"
                         "\"door_rates\":{\"L1\":30}}}\n")));
    msg = get_state(&c, app);
    CHECK(num_at(msg, "loadsheet.door_rates.L1") == 30.0);
    cJSON_Delete(msg);

    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"set_adapter\",\"id\":3,"
                                "\"payload\":{\"adapter\":\"other\"}}\n"),
                        "bad_value"));
    /* Not with a loadsheet: setting up again would reset the turnaround */
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"set_adapter\",\"id\":5,"
                                "\"payload\":{\"adapter\":\"generic\"}}"
                                "\n"),
                        "invalid_state"));
    sl_app_destroy(app);
    close(c.fd);
    /* In IDLE; the payload stays (another adapter, same load) */
    sim = make_toliss(&mock);
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    sl_sim_mock_set(&mock, "sim/flightmodel/weight/m_fixed", 0, 6000.0f);
    tick(app, &mock, 0.5);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_adapter\",\"id\":4,"
                         "\"payload\":{\"adapter\":\"generic\"}}\n")));
    CHECK(sl_sim_mock_get(&mock, "sim/flightmodel/weight/m_fixed", 0)
          == 6000.0f);
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL && strcmp(payload_str(msg, "adapter"), "generic") == 0);
    CHECK(msg != NULL
          && strcmp(payload_str(msg, "adapter_override"), "generic") == 0);
    cJSON_Delete(msg);
    /* A new aircraft forgets the override. */
    sl_app_aircraft_loaded(app, 1);
    tick(app, &mock, SL_APP_SETTLE_S + 0.5);
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL && strcmp(payload_str(msg, "adapter"), "toliss") == 0);
    cJSON_Delete(msg);
    close(c.fd);
    sl_app_destroy(app);
}

/* The exported skeleton is a valid profile that matches the aircraft. */
static void test_export(void)
{
    char dir[] = "/tmp/sl_export_XXXXXX";
    char cfg_path[256];
    char path[1024];
    sl_sim_mock mock;
    sl_sim_io sim;
    sl_config cfg;
    sl_profile p;
    sl_aircraft_info info;
    sl_app *app;

    CHECK(mkdtemp(dir) != NULL);
    sim = sl_sim_mock_init(&mock);
    snprintf(mock.aircraft.acf_file, sizeof(mock.aircraft.acf_file),
             "My A319.acf");
    info = mock.aircraft;
    sl_config_defaults(&cfg);
    cfg.port = 0;
    snprintf(cfg_path, sizeof(cfg_path), "%s/smartLoad.json", dir);
    app = sl_app_create(&cfg, &sim, cfg_path);
    CHECK(sl_app_export_profile(app, path, sizeof(path)) == 0);
    CHECK(strstr(path, "/exports/my_a319.json") != NULL);
    CHECK(sl_profile_load(&p, path) == 0);
    CHECK(sl_profile_match(&p, &info) == 2);
    CHECK(strcmp(p.adapter, "generic") == 0 && p.mtow_kg == 75500.0);
    CHECK(p.n_tanks == 3 && p.tanks[1].step == 1);
    sl_app_destroy(app);
    remove(path);
    snprintf(path, sizeof(path), "%s/exports", dir);
    rmdir(path);
    rmdir(dir);
}

#define JW_TOGGLE "sim/ground_ops/jetway"
#define JW_STATUS "opensam/jetway/status"

static const char *ground_str(const cJSON *msg, const char *key)
{
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(payload(msg), "ground");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(g, key);

    return cJSON_IsString(v) ? v->valuestring : "";
}

static void test_jetway_native(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    sl_status st;
    int deboarding;
    int waited = 0;
    int i;

    /* Session start at a gate: X-Plane's jetway docks (45 s). */
    CHECK(client_connect(&c, sl_app_port(app)) == 0);
    client_send(&c, "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(&c, app, "aircraft");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "capabilities"),
        "jetway")));
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(
                     cJSON_GetObjectItemCaseSensitive(payload(msg),
                                                      "capabilities"),
                     "jetway_provider")->valuestring,
                 "native") == 0);
    cJSON_Delete(msg);
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 1);
    msg = get_state(&c, app);
    CHECK(bool_at(msg, "jetway"));
    CHECK(strcmp(ground_str(msg, "jetway_status"), "moving") == 0);
    cJSON_Delete(msg);
    g_recv_dt = 0.0;
    tick(app, &mock, SL_JETWAY_NATIVE_MOVE_S + 1.0);
    msg = get_state(&c, app);
    CHECK(strcmp(ground_str(msg, "jetway_status"), "docked") == 0);
    cJSON_Delete(msg);

    /* Manual: request and X-Plane command. */
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"ground\",\"id\":1,"
                                "\"payload\":{\"jetway\":1}}\n"),
                        "bad_value"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"ground\",\"id\":2,"
                         "\"payload\":{\"jetway\":false}}\n")));
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 2);
    sl_app_run_command(app, SL_CMD_JETWAY_TOGGLE);
    sl_app_status(app, &st);
    CHECK(st.jetway == 1);
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 3);
    CHECK(strcmp(sl_command_name(SL_CMD_JETWAY_TOGGLE),
                 "smartLoad/jetway_toggle") == 0);

    /* Departure with the jetway docked: retracted at once. */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":3,\"payload\":"
                         "{\"pax\":50,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":4,"
                         "\"payload\":{\"factor\":0}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":5}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":6,"
                         "\"payload\":{\"factor\":1}}\n")));
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED && st.jetway == 0);
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 4);

    /* Arrival: the jetway docks after 30-90 s, deboarding (60 s) waits
     * until it is docked. */
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 1.0f);
    deboarding = 0;
    for (i = 0; i < 300 && !deboarding; i++) {
        tick(app, &mock, 1.0);
        msg = get_state(&c, app);
        waited |= bool_at(msg, "deboard_wait_jetway");
        deboarding = strcmp(payload_str(msg, "state"), "UNLOADING") == 0;
        if (deboarding) {
            CHECK(strcmp(ground_str(msg, "jetway_status"), "docked") == 0);
        }
        cJSON_Delete(msg);
    }
    CHECK(deboarding && waited);
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 5);
    g_recv_dt = 0.01;
    close(c.fd);
    sl_app_destroy(app);
}

static void test_jetway_opensam(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    cJSON *msg;
    sl_status st;
    int i;

    sl_sim_mock_add_opensam(&mock);
    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);
    CHECK(sl_sim_mock_command_count(&mock, "openSAM/dock_jwy") == 1);
    CHECK(sl_sim_mock_command_count(&mock, JW_TOGGLE) == 0);
    connect_and_greet(&c, app);
    msg = get_state(&c, app);
    CHECK(strcmp(ground_str(msg, "jetway_status"), "docked") == 0);
    cJSON_Delete(msg);

    /* Retracted from openSAM's menu: taken over. */
    g_recv_dt = 0.0;
    sl_sim_mock_set(&mock, JW_STATUS, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.jetway == 0);
    CHECK(sl_sim_mock_command_count(&mock, "openSAM/undock_jwy") == 0);

    /* No jetway at this stand: the request ends. */
    sl_sim_mock_set(&mock, JW_STATUS, 0, 0.0f);
    sl_app_run_command(app, SL_CMD_JETWAY_TOGGLE);
    sl_sim_mock_set(&mock, JW_STATUS, 0, 0.0f); /* the mock docked */
    sl_app_status(app, &st);
    CHECK(st.jetway == 1);
    tick(app, &mock, SL_JETWAY_NO_JETWAY_S + 1.0);
    sl_app_status(app, &st);
    CHECK(st.jetway == 0);

    /* Boarding waits while the jetway moves. */
    sl_sim_mock_set(&mock, JW_STATUS, 0, 1.0f);
    sl_app_run_command(app, SL_CMD_JETWAY_TOGGLE);
    sl_sim_mock_set(&mock, JW_STATUS, 0, -1.0f);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":1,\"payload\":"
                         "{\"pax\":50,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":2,"
                         "\"payload\":{\"factor\":10}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":3}\n")));
    msg = NULL;
    for (i = 0; i < 110; i++) {
        tick(app, &mock, 1.0);
        cJSON_Delete(msg);
        msg = get_state(&c, app);
        if (op_blocked_by(msg, "pax", "waiting for jetway")) {
            break;
        }
    }
    CHECK(op_blocked_by(msg, "pax", "waiting for jetway"));
    cJSON_Delete(msg);
    sl_sim_mock_set(&mock, JW_STATUS, 0, 2.0f);
    tick(app, &mock, 0.5);
    msg = get_state(&c, app);
    CHECK(!op_blocked_by(msg, "pax", "waiting for jetway"));
    cJSON_Delete(msg);
    g_recv_dt = 0.01;
    close(c.fd);
    sl_app_destroy(app);
}

static void test_jetway_no_control(void)
{
    sl_sim_mock mock;
    sl_sim_io sim = sl_sim_mock_init(&mock);
    sl_config cfg;
    sl_app *app;
    test_client c;
    int i;

    for (i = 0; i < mock.n_cmds; i++) {
        if (strcmp(mock.cmds[i].name, JW_TOGGLE) == 0) {
            mock.cmds[i].name[0] = '\0';
        }
    }
    sl_config_defaults(&cfg);
    cfg.port = 0;
    app = sl_app_create(&cfg, &sim, NULL);
    connect_and_greet(&c, app);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"ground\",\"id\":1,"
                                "\"payload\":{\"jetway\":true}}\n"),
                        "no_jetway"));
    close(c.fd);
    sl_app_destroy(app);
}

/* ---- Better Pushback (docs/SPEC.md, 8.8) -------------------------------- */

static const char *pb_str(const cJSON *msg, const char *key)
{
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(payload(msg),
                                                      "pushback");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);

    return cJSON_IsString(v) ? v->valuestring : "";
}

static int pb_waits_for(const cJSON *msg, const char *what)
{
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(payload(msg),
                                                      "pushback");
    const cJSON *item;

    cJSON_ArrayForEach(item,
                       cJSON_GetObjectItemCaseSensitive(o, "waiting_for")) {
        if (cJSON_IsString(item) && strcmp(item->valuestring, what) == 0) {
            return 1;
        }
    }
    return 0;
}

static const char *pb_status(test_client *c, sl_app *app)
{
    static char status[32];
    cJSON *msg = get_state(c, app);

    snprintf(status, sizeof(status), "%s", pb_str(msg, "status"));
    cJSON_Delete(msg);
    return status;
}

static void test_pushback_flow(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    sl_status st;
    int i;

    /* Without Better Pushback. */
    connect_and_greet(&c, app);
    CHECK(strcmp(pb_status(&c, app), "unavailable") == 0);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"pushback\",\"id\":1,"
                                "\"payload\":{\"action\":\"plan\"}}\n"),
                        "pushback_unavailable"));
    /* Flight start on the chocks: the parking brake is released. */
    CHECK(sl_sim_mock_get(&mock, BRAKE_REF, 0) == 0.0f);

    sl_sim_mock_add_better_pushback(&mock);
    tick(app, &mock, SL_BP_DETECT_S + 0.5);
    msg = get_state(&c, app);
    CHECK(strcmp(pb_str(msg, "status"), "waiting") == 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "pushback"),
        "available")));
    cJSON_Delete(msg);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"pushback\",\"id\":2,"
                                "\"payload\":{\"action\":\"start\"}}\n"),
                        "bad_value"));

    /* Requested by default, waits for everything; no planning before the
     * truck is connected, Request only after Cancel. */
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"pushback\",\"id\":3,"
                                "\"payload\":{\"action\":\"plan\"}}\n"),
                        "invalid_state"));
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"pushback\",\"id\":3,"
                                "\"payload\":{\"action\":\"request\"}}"
                                "\n"),
                        "invalid_state"));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"pushback\",\"id\":3,"
                         "\"payload\":{\"action\":\"cancel\"}}\n")));
    CHECK(strcmp(pb_status(&c, app), "not_requested") == 0);
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"pushback\",\"id\":3,"
                         "\"payload\":{\"action\":\"request\"}}\n")));
    tick(app, &mock, 0.5);
    msg = get_state(&c, app);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "pushback"),
        "requested")));
    CHECK(strcmp(pb_str(msg, "status"), "waiting") == 0);
    CHECK(pb_waits_for(msg, "loading") && pb_waits_for(msg, "chocks")
          && pb_waits_for(msg, "gpu") && pb_waits_for(msg, "jetway")
          && pb_waits_for(msg, "parking_brake")
          && !pb_waits_for(msg, "stopped"));
    cJSON_Delete(msg);

    /* Loaded (instant, ground crew too). */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_loadsheet\",\"id\":4,\"payload\":"
                         "{\"pax\":50,\"block_fuel_kg\":3000}}\n")));
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_time_factor\",\"id\":5,"
                         "\"payload\":{\"factor\":0}}\n")));
    CHECK(is_ack(request(&c, app, "{\"type\":\"start\",\"id\":6}\n")));
    tick(app, &mock, 0.5);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_LOADED);
    /* Jetway retracting (boarded): no longer waited for. */
    msg = get_state(&c, app);
    CHECK(!pb_waits_for(msg, "loading") && !pb_waits_for(msg, "jetway"));
    CHECK(pb_waits_for(msg, "chocks") && pb_waits_for(msg, "gpu"));
    cJSON_Delete(msg);

    /* EXT PWR off, parking brake set: GPU and chocks removed, the truck
     * is called. */
    sl_sim_mock_set(&mock, GPU_REF, 0, 1.0f);
    tick(app, &mock, 0.5);
    sl_sim_mock_set(&mock, GPU_REF, 0, 0.0f);
    tick(app, &mock, 0.5);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/connect_first")
          == 0);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 1.0f);
    tick(app, &mock, 1.0);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/connect_first")
          == 1);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/start") == 0);
    CHECK(strcmp(pb_status(&c, app), "driving_up") == 0);

    /* No chocks while the truck is there. */
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"ground\",\"id\":7,"
                                "\"payload\":{\"chocks\":true}}\n"),
                        "pushback_active"));

    /* Connected; the pilot releases the brake (smartLoad does not). */
    sl_sim_mock_set(&mock, "bp/connected", 0, 1.0f);
    sl_sim_mock_set(&mock, "bp/anim/lift", 0, 1.0f);
    tick(app, &mock, 5.0);
    CHECK(strcmp(pb_status(&c, app), "waiting_route") == 0);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/start") == 0);
    /* Cleared by ATC: the planner opens (smartLoad/pushback_plan). */
    sl_app_run_command(app, SL_CMD_PUSHBACK_PLAN);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/start") == 1);
    sl_sim_mock_set(&mock, "bp/plan_complete", 0, 1.0f);
    tick(app, &mock, 0.5);
    msg = get_state(&c, app);
    CHECK(strcmp(pb_str(msg, "status"), "connected") == 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(payload(msg), "pushback"),
        "planned")));
    cJSON_Delete(msg);
    CHECK(sl_sim_mock_get(&mock, BRAKE_REF, 0) == 1.0f);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 0.0f);
    sl_sim_mock_set(&mock, "sim/flightmodel/position/groundspeed", 0, 1.0f);
    tick(app, &mock, 1.0);
    CHECK(strcmp(pb_status(&c, app), "pushing") == 0);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED);

    /* End of the route: the pilot sets the brake, smartLoad says "OK to
     * disconnect". */
    sl_sim_mock_set(&mock, "bp/op_complete", 0, 1.0f);
    sl_sim_mock_set(&mock, "sim/flightmodel/position/groundspeed", 0, 0.0f);
    tick(app, &mock, 5.0);
    CHECK(strcmp(pb_status(&c, app), "stopped") == 0);
    CHECK(sl_sim_mock_get(&mock, BRAKE_REF, 0) == 0.0f);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/disconnect")
          == 0);
    sl_sim_mock_set(&mock, BRAKE_REF, 0, 1.0f);
    tick(app, &mock, 1.0);
    CHECK(strcmp(pb_status(&c, app), "disconnecting") == 0);
    CHECK(sl_sim_mock_command_count(&mock, "BetterPushback/disconnect")
          >= 1);
    sl_sim_mock_set(&mock, "bp/connected", 0, 0.0f);
    sl_sim_mock_set(&mock, "bp/anim/clear_signal", 0, 1.0f);
    tick(app, &mock, 1.0);
    msg = get_state(&c, app);
    CHECK(strcmp(pb_str(msg, "status"), "released") == 0);
    CHECK(strcmp(pb_str(msg, "clear_side"), "right") == 0);
    cJSON_Delete(msg);
    sl_sim_mock_set(&mock, "bp/started", 0, 0.0f);
    sl_sim_mock_set(&mock, "bp/op_complete", 0, 0.0f);
    sl_sim_mock_set(&mock, "bp/plan_complete", 0, 0.0f);
    sl_sim_mock_set(&mock, "bp/anim/clear_signal", 0, 0.0f);

    /* Engines and beacon off after the pushback: no arrival until the
     * engines have run. */
    tick(app, &mock, 30.0);
    sl_app_status(app, &st);
    CHECK(st.state == SL_STATE_DEPARTED && st.chocks == 0);
    CHECK(strcmp(pb_status(&c, app), "released") == 0);
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 1.0f);
    tick(app, &mock, 1.0);
    sl_sim_mock_set(&mock, ENGINE_REF, 0, 0.0f);
    for (i = 0; i < 30 && st.state == SL_STATE_DEPARTED; i++) {
        tick(app, &mock, 1.0);
        sl_app_status(app, &st);
    }
    CHECK(st.state != SL_STATE_DEPARTED); /* arrived (instant: unloaded) */
    CHECK(strcmp(pb_status(&c, app), "waiting") == 0);

    /* Option off: status "off", requests refused; command names. */
    CHECK(is_ack(request(&c, app,
                         "{\"type\":\"set_options\",\"id\":8,\"payload\":"
                         "{\"auto\":{\"pushback\":false}}}\n")));
    tick(app, &mock, 0.5);
    CHECK(strcmp(pb_status(&c, app), "off") == 0);
    CHECK(error_code_is(request(&c, app,
                                "{\"type\":\"pushback\",\"id\":9,"
                                "\"payload\":{\"action\":\"plan\"}}\n"),
                        "pushback_unavailable"));
    CHECK(strcmp(sl_command_name(SL_CMD_PUSHBACK_REQUEST),
                 "smartLoad/pushback_request") == 0);
    CHECK(strcmp(sl_command_name(SL_CMD_PUSHBACK_PLAN),
                 "smartLoad/pushback_plan") == 0);
    CHECK(strcmp(sl_command_name(SL_CMD_PUSHBACK_CANCEL),
                 "smartLoad/pushback_cancel") == 0);
    close(c.fd);
    sl_app_destroy(app);
}

void test_app(void)
{
    test_pushback_flow();
    test_jetway_native();
    test_jetway_opensam();
    test_jetway_no_control();
    test_export();
    test_adapter_override_and_door_rates();
    test_seed_and_single_ops();
    test_stations();
    test_external_changes();
    test_doors_and_distribution();
    test_toliss();
    test_deferred_setup();
    test_ground_services();
    test_limits_and_plan();
    test_aircraft_setup();
    test_load_and_unload();
    test_real_time_and_options();
    test_ui_options_and_bye();
}
