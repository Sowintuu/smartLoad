/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "net.h"

#include "log.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#error "Windows networking is not implemented yet (milestone M6)"
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#if defined(MSG_NOSIGNAL)
#define SL_SEND_FLAGS MSG_NOSIGNAL
#else
#define SL_SEND_FLAGS 0
#endif

#define SL_READ_CHUNK 4096

typedef struct sl_client {
    int fd;          /* -1 = slot unused */
    int id;
    char *rbuf;      /* SL_NET_MAX_LINE + 1 bytes */
    size_t rlen;
    int discarding;  /* current line too long, skip until newline */
    char *wbuf;
    size_t wlen;
    size_t wcap;
    int closing;     /* close once wbuf is flushed */
} sl_client;

struct sl_net {
    int listen_fd;
    uint16_t port;
    int next_id;
    sl_client clients[SL_NET_MAX_CLIENTS];
    sl_net_line_cb on_line;
    sl_net_conn_cb on_conn;
    void *user;
};

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void set_nosigpipe(int fd)
{
#if defined(SO_NOSIGPIPE)
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)fd;
#endif
}

sl_net *sl_net_create(const char *bind_addr, uint16_t port,
                      sl_net_line_cb on_line, sl_net_conn_cb on_conn,
                      void *user)
{
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    int one = 1;
    int i;
    sl_net *net = calloc(1, sizeof(*net));

    if (net == NULL) {
        return NULL;
    }
    net->on_line = on_line;
    net->on_conn = on_conn;
    net->user = user;
    net->next_id = 1;
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        net->clients[i].fd = -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        SL_ERROR("net: invalid bind address '%s'", bind_addr);
        free(net);
        return NULL;
    }

    net->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (net->listen_fd < 0) {
        SL_ERROR("net: socket() failed: %s", strerror(errno));
        free(net);
        return NULL;
    }
    setsockopt(net->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    if (bind(net->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        SL_ERROR("net: cannot bind %s:%u: %s", bind_addr, (unsigned)port,
                 strerror(errno));
        close(net->listen_fd);
        free(net);
        return NULL;
    }
    if (listen(net->listen_fd, SL_NET_MAX_CLIENTS) != 0
        || set_nonblocking(net->listen_fd) != 0) {
        SL_ERROR("net: listen failed: %s", strerror(errno));
        close(net->listen_fd);
        free(net);
        return NULL;
    }
    if (getsockname(net->listen_fd, (struct sockaddr *)&addr, &addr_len)
        == 0) {
        net->port = ntohs(addr.sin_port);
    } else {
        net->port = port;
    }
    SL_INFO("net: listening on %s:%u", bind_addr, (unsigned)net->port);
    return net;
}

static void client_free(sl_net *net, sl_client *c, int notify)
{
    int id = c->id;

    if (c->fd >= 0) {
        close(c->fd);
    }
    free(c->rbuf);
    free(c->wbuf);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
    if (notify && net->on_conn != NULL) {
        net->on_conn(net->user, id, 0);
    }
}

void sl_net_destroy(sl_net *net)
{
    int i;

    if (net == NULL) {
        return;
    }
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (net->clients[i].fd >= 0) {
            client_free(net, &net->clients[i], 0);
        }
    }
    close(net->listen_fd);
    free(net);
}

static sl_client *find_client(sl_net *net, int client_id)
{
    int i;

    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (net->clients[i].fd >= 0 && net->clients[i].id == client_id) {
            return &net->clients[i];
        }
    }
    return NULL;
}

static int queue_bytes(sl_client *c, const char *data, size_t len)
{
    if (c->wlen + len > SL_NET_MAX_PENDING) {
        return -1;
    }
    if (c->wlen + len > c->wcap) {
        size_t cap = c->wcap == 0 ? 4096 : c->wcap;
        char *buf;
        while (cap < c->wlen + len) {
            cap *= 2;
        }
        buf = realloc(c->wbuf, cap);
        if (buf == NULL) {
            return -1;
        }
        c->wbuf = buf;
        c->wcap = cap;
    }
    memcpy(c->wbuf + c->wlen, data, len);
    c->wlen += len;
    return 0;
}

static int client_queue_line(sl_client *c, const char *line, size_t len)
{
    if (queue_bytes(c, line, len) != 0 || queue_bytes(c, "\n", 1) != 0) {
        return -1;
    }
    return 0;
}

/* Returns 0 if the client is still alive, -1 if it must be dropped. */
static int client_flush(sl_client *c)
{
    while (c->wlen > 0) {
        ssize_t n = send(c->fd, c->wbuf, c->wlen, SL_SEND_FLAGS);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0;
            }
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        memmove(c->wbuf, c->wbuf + n, c->wlen - (size_t)n);
        c->wlen -= (size_t)n;
    }
    return c->closing ? -1 : 0;
}

static void accept_clients(sl_net *net)
{
    for (;;) {
        int fd = accept(net->listen_fd, NULL, NULL);
        int one = 1;
        sl_client *slot = NULL;
        int i;

        if (fd < 0) {
            return; /* EAGAIN or error: try again next poll */
        }
        for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
            if (net->clients[i].fd < 0) {
                slot = &net->clients[i];
                break;
            }
        }
        if (slot == NULL) {
            static const char msg[] =
                "{\"type\":\"error\",\"payload\":{\"code\":\"too_many_clients\","
                "\"message\":\"Too many clients connected\"}}\n";
            SL_WARN("net: rejecting client, %d clients connected",
                    SL_NET_MAX_CLIENTS);
            set_nosigpipe(fd);
            (void)send(fd, msg, sizeof(msg) - 1, SL_SEND_FLAGS);
            close(fd);
            continue;
        }
        if (set_nonblocking(fd) != 0) {
            close(fd);
            continue;
        }
        set_nosigpipe(fd);
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        slot->rbuf = malloc(SL_NET_MAX_LINE + 1);
        if (slot->rbuf == NULL) {
            close(fd);
            continue;
        }
        slot->fd = fd;
        slot->id = net->next_id++;
        SL_INFO("net: client %d connected", slot->id);
        if (net->on_conn != NULL) {
            net->on_conn(net->user, slot->id, 1);
        }
    }
}

/* Splits buffered input into lines. */
static void process_input(sl_net *net, sl_client *c, const char *data,
                          size_t len)
{
    size_t i;
    int id = c->id;

    for (i = 0; i < len; i++) {
        char ch = data[i];
        if (ch == '\n') {
            if (c->discarding) {
                c->discarding = 0;
            } else {
                if (c->rlen > 0 && c->rbuf[c->rlen - 1] == '\r') {
                    c->rlen--;
                }
                c->rbuf[c->rlen] = '\0';
                if (c->rlen > 0 && net->on_line != NULL) {
                    net->on_line(net->user, id, c->rbuf, c->rlen);
                    /* The callback may have closed the client. */
                    if (c->fd < 0 || c->id != id) {
                        return;
                    }
                }
            }
            c->rlen = 0;
        } else if (!c->discarding) {
            if (c->rlen >= SL_NET_MAX_LINE) {
                SL_WARN("net: client %d sent a line longer than %d bytes,"
                        " discarded", c->id, SL_NET_MAX_LINE);
                c->discarding = 1;
                c->rlen = 0;
            } else {
                c->rbuf[c->rlen++] = ch;
            }
        }
    }
}

/* Returns 0 if the client is still alive, -1 if it must be dropped. */
static int client_read(sl_net *net, sl_client *c)
{
    char chunk[SL_READ_CHUNK];
    int id = c->id;

    for (;;) {
        ssize_t n = recv(c->fd, chunk, sizeof(chunk), 0);
        if (n > 0) {
            process_input(net, c, chunk, (size_t)n);
            if (c->fd < 0 || c->id != id) {
                return 0; /* already freed by a callback */
            }
            continue;
        }
        if (n == 0) {
            return -1; /* orderly shutdown by peer */
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        if (errno == EINTR) {
            continue;
        }
        return -1;
    }
}

void sl_net_poll(sl_net *net)
{
    int i;

    if (net == NULL) {
        return;
    }
    accept_clients(net);
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        sl_client *c = &net->clients[i];
        int id;
        if (c->fd < 0) {
            continue;
        }
        id = c->id;
        if (!c->closing && client_read(net, c) != 0) {
            SL_INFO("net: client %d disconnected", id);
            client_free(net, c, 1);
            continue;
        }
        if (c->fd >= 0 && c->id == id && client_flush(c) != 0) {
            SL_INFO("net: client %d closed", id);
            client_free(net, c, 1);
        }
    }
}

int sl_net_send(sl_net *net, int client_id, const char *line, size_t len)
{
    sl_client *c;

    if (net == NULL) {
        return -1;
    }
    c = find_client(net, client_id);
    if (c == NULL || c->closing) {
        return -1;
    }
    if (client_queue_line(c, line, len) != 0) {
        SL_WARN("net: client %d does not read its data, disconnecting",
                client_id);
        client_free(net, c, 1);
        return -1;
    }
    return 0;
}

void sl_net_broadcast(sl_net *net, const char *line, size_t len)
{
    int ids[SL_NET_MAX_CLIENTS];
    int count = 0;
    int i;

    if (net == NULL) {
        return;
    }
    /* Collect ids first: sending can drop a client. */
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (net->clients[i].fd >= 0) {
            ids[count++] = net->clients[i].id;
        }
    }
    for (i = 0; i < count; i++) {
        sl_net_send(net, ids[i], line, len);
    }
}

void sl_net_close_client(sl_net *net, int client_id)
{
    sl_client *c;

    if (net == NULL) {
        return;
    }
    c = find_client(net, client_id);
    if (c != NULL) {
        c->closing = 1;
    }
}

int sl_net_client_count(const sl_net *net)
{
    int i;
    int count = 0;

    if (net == NULL) {
        return 0;
    }
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (net->clients[i].fd >= 0) {
            count++;
        }
    }
    return count;
}

uint16_t sl_net_port(const sl_net *net)
{
    return net != NULL ? net->port : 0;
}
