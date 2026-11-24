/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Loopback TCP client for protocol tests.
 */
#ifndef SL_TEST_CLIENT_H
#define SL_TEST_CLIENT_H

#include "app.h"
#include "cJSON.h"
#include "sim_io_mock.h"

#include <stddef.h>
#include <stdint.h>

typedef struct test_client {
    int fd;
    char buf[1 << 17];
    size_t len;
} test_client;

/* Time passed to sl_app_tick() while waiting for data. */
extern double g_recv_dt;

void sleep_ms(long ms);
int client_connect(test_client *c, uint16_t port);
void client_send(test_client *c, const char *text);
/*
 * Ticks the app until a complete line is received, then parses it.
 * Returns NULL on timeout or if the peer closed (*closed is set then).
 * app may be NULL (only reads).
 */
cJSON *client_recv(test_client *c, sl_app *app, int *closed);
const char *msg_type(const cJSON *msg);
const char *payload_str(const cJSON *msg, const char *key);
/* Receives messages until one of the given type arrives. */
cJSON *expect(test_client *c, sl_app *app, const char *type);
/* App on a free port with the mock simulator. */
sl_app *make_app(sl_sim_mock *mock);

#endif /* SL_TEST_CLIENT_H */
