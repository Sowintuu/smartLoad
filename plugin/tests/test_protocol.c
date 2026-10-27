/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Talks to the core over a real loopback TCP connection.
 */
#include "test.h"
#include "test_client.h"

#include "net.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_handshake(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    const cJSON *id;

    CHECK(app != NULL && sl_app_port(app) != 0);
    CHECK(client_connect(&c, sl_app_port(app)) == 0);

    /* Anything before hello is rejected. */
    client_send(&c, "{\"type\":\"get_state\",\"id\":1}\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL);
    CHECK(strcmp(payload_str(msg, "code"), "hello_required") == 0);
    cJSON_Delete(msg);

    client_send(&c, "{\"type\":\"hello\",\"id\":7,"
                    "\"payload\":{\"client\":\"test\",\"protocol\":1}}\n");
    msg = expect(&c, app, "welcome");
    CHECK(msg != NULL);
    id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    CHECK(cJSON_IsNumber(id) && id->valueint == 7);
    CHECK(strcmp(payload_str(msg, "plugin"), "smartLoad") == 0);
    cJSON_Delete(msg);

    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL);
    CHECK(strcmp(payload_str(msg, "icao"), "A319") == 0);
    cJSON_Delete(msg);

    msg = expect(&c, app, "state");
    CHECK(msg != NULL);
    CHECK(strcmp(payload_str(msg, "state"), "IDLE") == 0);
    cJSON_Delete(msg);

    /* String ids are echoed as well. */
    client_send(&c, "{\"type\":\"get_aircraft\",\"id\":\"abc\"}\n");
    msg = expect(&c, app, "aircraft");
    id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    CHECK(cJSON_IsString(id) && strcmp(id->valuestring, "abc") == 0);
    cJSON_Delete(msg);

    /* Aircraft change is pushed. */
    snprintf(mock.aircraft.icao, sizeof(mock.aircraft.icao), "A346");
    sl_app_aircraft_changed(app);
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL && strcmp(payload_str(msg, "icao"), "A346") == 0);
    cJSON_Delete(msg);

    close(c.fd);
    sl_app_destroy(app);
}

static void test_errors(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    char *big;

    CHECK(client_connect(&c, sl_app_port(app)) == 0);

    client_send(&c, "{\"type\":\"hello\",\"payload\":{\"protocol\":99}}\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL
          && strcmp(payload_str(msg, "code"), "protocol_unsupported") == 0);
    cJSON_Delete(msg);

    client_send(&c, "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(&c, app, "welcome");
    CHECK(msg != NULL);
    cJSON_Delete(msg);

    client_send(&c, "this is not json\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL && strcmp(payload_str(msg, "code"), "bad_json") == 0);
    cJSON_Delete(msg);

    client_send(&c, "{\"id\":3}\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL && strcmp(payload_str(msg, "code"), "bad_message") == 0);
    cJSON_Delete(msg);

    client_send(&c, "{\"type\":\"fly_to_moon\"}\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL && strcmp(payload_str(msg, "code"), "unknown_type") == 0);
    cJSON_Delete(msg);

    /* Probe: the mock has every dataref of the generic adapter. */
    client_send(&c, "{\"type\":\"probe\"}\n");
    msg = expect(&c, app, "probe_result");
    CHECK(msg != NULL);
    if (msg != NULL) {
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(msg, "payload");
        const cJSON *items = cJSON_GetObjectItemCaseSensitive(p, "items");
        CHECK(cJSON_GetObjectItemCaseSensitive(p, "missing")->valueint == 0);
        CHECK(cJSON_GetArraySize(items) == 25);
        CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
            cJSON_GetArrayItem(items, 0), "writable")));
    }
    cJSON_Delete(msg);

    /* Export needs the plugin folder (none in this test). */
    client_send(&c, "{\"type\":\"export_profile\"}\n");
    msg = expect(&c, app, "error");
    CHECK(msg != NULL
          && strcmp(payload_str(msg, "code"), "export_failed") == 0);
    cJSON_Delete(msg);

    /* A too long line is dropped, the connection survives. */
    big = malloc(SL_NET_MAX_LINE + 100);
    memset(big, 'x', SL_NET_MAX_LINE + 98);
    big[SL_NET_MAX_LINE + 98] = '\n';
    big[SL_NET_MAX_LINE + 99] = '\0';
    client_send(&c, big);
    free(big);
    client_send(&c, "{\"type\":\"get_state\",\"id\":5}\n");
    msg = expect(&c, app, "state");
    CHECK(msg != NULL && cJSON_GetObjectItemCaseSensitive(msg, "id") != NULL);
    cJSON_Delete(msg);

    /* Split and CRLF terminated messages are reassembled. */
    client_send(&c, "{\"type\":\"get_");
    sl_app_tick(app, 0.01);
    client_send(&c, "aircraft\"}\r\n");
    msg = expect(&c, app, "aircraft");
    CHECK(msg != NULL);
    cJSON_Delete(msg);

    close(c.fd);
    sl_app_destroy(app);
}

static void test_client_limit(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client clients[SL_NET_MAX_CLIENTS];
    test_client extra;
    cJSON *msg;
    int closed = 0;
    int i;

    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        CHECK(client_connect(&clients[i], sl_app_port(app)) == 0);
        sl_app_tick(app, 0.01);
    }
    CHECK(client_connect(&extra, sl_app_port(app)) == 0);
    msg = client_recv(&extra, app, &closed);
    CHECK(msg != NULL
          && strcmp(payload_str(msg, "code"), "too_many_clients") == 0);
    cJSON_Delete(msg);
    msg = client_recv(&extra, app, &closed);
    CHECK(msg == NULL && closed);
    close(extra.fd);

    /* A slot becomes free after a disconnect. */
    close(clients[0].fd);
    for (i = 0; i < 10; i++) {
        sl_app_tick(app, 0.01);
        sleep_ms(2);
    }
    CHECK(client_connect(&clients[0], sl_app_port(app)) == 0);
    client_send(&clients[0],
                "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(&clients[0], app, "welcome");
    CHECK(msg != NULL);
    cJSON_Delete(msg);

    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        close(clients[i].fd);
    }
    sl_app_destroy(app);
}

static void test_state_push(void)
{
    sl_sim_mock mock;
    sl_app *app = make_app(&mock);
    test_client c;
    cJSON *msg;
    int states = 0;
    int i;

    CHECK(client_connect(&c, sl_app_port(app)) == 0);
    client_send(&c, "{\"type\":\"hello\",\"payload\":{\"protocol\":1}}\n");
    msg = expect(&c, app, "state"); /* the one after welcome */
    cJSON_Delete(msg);

    /* 2 Hz default: 3 s of ticks give about 6 pushes. */
    for (i = 0; i < 30; i++) {
        sl_app_tick(app, 0.1);
    }
    g_recv_dt = 0.0; /* no further pushes while draining */
    for (;;) {
        msg = client_recv(&c, app, NULL);
        if (msg == NULL) {
            break;
        }
        if (strcmp(msg_type(msg), "state") == 0) {
            states++;
        }
        cJSON_Delete(msg);
        if (states > 10) {
            break;
        }
    }
    g_recv_dt = 0.01;
    CHECK(states >= 5 && states <= 7);

    close(c.fd);
    sl_app_destroy(app);
}

void test_protocol(void)
{
    test_handshake();
    test_errors();
    test_client_limit();
    test_state_push();
}
