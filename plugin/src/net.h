/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Non-blocking TCP server with newline-delimited messages. Everything runs in
 * the caller's thread: sl_net_poll() is called from the flight loop.
 */
#ifndef SL_NET_H
#define SL_NET_H

#include <stddef.h>
#include <stdint.h>

#define SL_NET_MAX_CLIENTS 4
/* Maximum length of one received line, without the newline. */
#define SL_NET_MAX_LINE 65536
/* A client with more unsent data than this is disconnected. */
#define SL_NET_MAX_PENDING (1024 * 1024)

typedef struct sl_net sl_net;

/* A complete line was received (newline stripped, NUL-terminated). */
typedef void (*sl_net_line_cb)(void *user, int client_id, const char *line,
                               size_t len);
/* A client connected (connected = 1) or disconnected (connected = 0). */
typedef void (*sl_net_conn_cb)(void *user, int client_id, int connected);

/*
 * Creates the server and starts listening. bind_addr is an IPv4 address
 * ("127.0.0.1" or "0.0.0.0"). port 0 picks a free port (for tests).
 * Returns NULL on error (logged).
 */
sl_net *sl_net_create(const char *bind_addr, uint16_t port,
                      sl_net_line_cb on_line, sl_net_conn_cb on_conn,
                      void *user);
/* Closes all connections and the listening socket. NULL is allowed. */
void sl_net_destroy(sl_net *net);

/* Accepts new clients, reads input, flushes output. Never blocks. */
void sl_net_poll(sl_net *net);

/*
 * Queues one line (a newline is appended) for a client. Returns 0 on success,
 * -1 if the client does not exist or its queue is full (client is dropped).
 */
int sl_net_send(sl_net *net, int client_id, const char *line, size_t len);
/* Queues one line for all clients. */
void sl_net_broadcast(sl_net *net, const char *line, size_t len);
/* Disconnects a client after its pending output is flushed. */
void sl_net_close_client(sl_net *net, int client_id);

/* Sends pending output once without reading or blocking (e.g. a last
 * message before sl_net_destroy). */
void sl_net_flush(sl_net *net);

int sl_net_client_count(const sl_net *net);
/* Port the server is actually bound to. */
uint16_t sl_net_port(const sl_net *net);

#endif /* SL_NET_H */
