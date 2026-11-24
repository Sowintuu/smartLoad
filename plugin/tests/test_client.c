/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Loopback TCP client for protocol tests.
 */
#include "test_client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* Time passed to sl_app_tick() while waiting for data. */
double g_recv_dt = 0.01;

void sleep_ms(long ms)
{
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};

    nanosleep(&ts, NULL);
}

int client_connect(test_client *c, uint16_t port)
{
    struct sockaddr_in addr;

    memset(c, 0, sizeof(*c));
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (c->fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(c->fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(c->fd);
        return -1;
    }
    fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL, 0) | O_NONBLOCK);
    return 0;
}

void client_send(test_client *c, const char *text)
{
    size_t len = strlen(text);
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(c->fd, text + off, len - off, 0);
        if (n > 0) {
            off += (size_t)n;
        } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
            return;
        }
    }
}

/*
 * Ticks the app until a complete line is received, then parses it.
 * Returns NULL on timeout or if the peer closed (*closed is set then).
 */
cJSON *client_recv(test_client *c, sl_app *app, int *closed)
{
    int round;

    if (closed != NULL) {
        *closed = 0;
    }
    for (round = 0; round < 200; round++) {
        char *nl = memchr(c->buf, '\n', c->len);
        ssize_t n;

        if (nl != NULL) {
            size_t line_len = (size_t)(nl - c->buf);
            cJSON *msg = cJSON_ParseWithLength(c->buf, line_len);
            memmove(c->buf, nl + 1, c->len - line_len - 1);
            c->len -= line_len + 1;
            return msg;
        }
        if (app != NULL) {
            sl_app_tick(app, g_recv_dt);
        }
        n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - c->len, 0);
        if (n > 0) {
            c->len += (size_t)n;
            continue;
        }
        if (n == 0) {
            if (closed != NULL) {
                *closed = 1;
            }
            return NULL;
        }
        sleep_ms(2);
    }
    return NULL;
}

const char *msg_type(const cJSON *msg)
{
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(msg, "type");

    return cJSON_IsString(t) ? t->valuestring : "";
}

const char *payload_str(const cJSON *msg, const char *key)
{
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(msg, "payload");
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(p, key);

    return cJSON_IsString(v) ? v->valuestring : "";
}

/* Receives messages until one of the given type arrives (skips "state"). */
cJSON *expect(test_client *c, sl_app *app, const char *type)
{
    int i;

    for (i = 0; i < 50; i++) {
        cJSON *msg = client_recv(c, app, NULL);
        if (msg == NULL) {
            return NULL;
        }
        if (strcmp(msg_type(msg), type) == 0) {
            return msg;
        }
        cJSON_Delete(msg);
    }
    return NULL;
}

sl_app *make_app(sl_sim_mock *mock)
{
    sl_config cfg;
    sl_sim_io sim = sl_sim_mock_init(mock);

    sl_config_defaults(&cfg);
    cfg.port = 0; /* any free port */
    return sl_app_create(&cfg, &sim, NULL);
}

