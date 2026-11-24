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
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
typedef SOCKET sl_sock;
typedef int sl_ssize;
#define SL_BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sl_sock;
typedef ssize_t sl_ssize;
#define SL_BAD_SOCK (-1)
#define sock_close close
#endif

#if defined(MSG_NOSIGNAL)
#define SL_SEND_FLAGS MSG_NOSIGNAL
#else
#define SL_SEND_FLAGS 0
#endif

#define SL_READ_CHUNK 4096

/* ---- socket portability ------------------------------------------------ */

#if defined(_WIN32)
static int g_wsa_users;

static int sock_init(void)
{
    WSADATA data;

    if (g_wsa_users++ > 0) {
        return 0;
    }
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        g_wsa_users = 0;
        return -1;
    }
    return 0;
}

static void sock_done(void)
{
    if (g_wsa_users > 0 && --g_wsa_users == 0) {
        WSACleanup();
    }
}

static int sock_would_block(void)
{
    return WSAGetLastError() == WSAEWOULDBLOCK;
}

static int sock_interrupted(void)
{
    return WSAGetLastError() == WSAEINTR;
}

static const char *sock_error(void)
{
    static char text[32];

    snprintf(text, sizeof(text), "error %d", WSAGetLastError());
    return text;
}

static int set_nonblocking(sl_sock fd)
{
    u_long on = 1;

    return ioctlsocket(fd, FIONBIO, &on) == 0 ? 0 : -1;
}
#else
static int sock_init(void)
{
    return 0;
}

static void sock_done(void)
{
}

static int sock_would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK;
}

static int sock_interrupted(void)
{
    return errno == EINTR;
}

static const char *sock_error(void)
{
    return strerror(errno);
}

static int set_nonblocking(sl_sock fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
#endif

static int set_opt(sl_sock fd, int level, int name, int value)
{
    /* Windows takes const char *, POSIX const void * */
    return setsockopt(fd, level, name, (const char *)&value, sizeof(value));
}

typedef struct sl_client {
    sl_sock fd;      /* SL_BAD_SOCK = slot unused */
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
    sl_sock listen_fd;
    uint16_t port;
    int next_id;
    sl_client clients[SL_NET_MAX_CLIENTS];
    sl_net_line_cb on_line;
    sl_net_conn_cb on_conn;
    void *user;
};

/* Started programs (the control window, docs/SPEC.md 12.6) must not
 * inherit our sockets, or the port stays in use after X-Plane quits. */
static void set_no_inherit(sl_sock fd)
{
#if defined(_WIN32)
    SetHandleInformation((HANDLE)fd, HANDLE_FLAG_INHERIT, 0);
#else
    int flags = fcntl(fd, F_GETFD, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
#endif
}

static void set_nosigpipe(sl_sock fd)
{
#if defined(SO_NOSIGPIPE)
    set_opt(fd, SOL_SOCKET, SO_NOSIGPIPE, 1);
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
    int i;
    sl_net *net = calloc(1, sizeof(*net));

    if (net == NULL) {
        return NULL;
    }
    if (sock_init() != 0) {
        SL_ERROR("net: socket library not available");
        free(net);
        return NULL;
    }
    net->on_line = on_line;
    net->on_conn = on_conn;
    net->user = user;
    net->next_id = 1;
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        net->clients[i].fd = SL_BAD_SOCK;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        SL_ERROR("net: invalid bind address '%s'", bind_addr);
        sock_done();
        free(net);
        return NULL;
    }

    net->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (net->listen_fd == SL_BAD_SOCK) {
        SL_ERROR("net: socket() failed: %s", sock_error());
        sock_done();
        free(net);
        return NULL;
    }
    set_no_inherit(net->listen_fd);
#if !defined(_WIN32)
    /* On Windows SO_REUSEADDR would let a second process steal the port. */
    set_opt(net->listen_fd, SOL_SOCKET, SO_REUSEADDR, 1);
#endif

    if (bind(net->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        SL_ERROR("net: cannot bind %s:%u: %s", bind_addr, (unsigned)port,
                 sock_error());
        sock_close(net->listen_fd);
        sock_done();
        free(net);
        return NULL;
    }
    if (listen(net->listen_fd, SL_NET_MAX_CLIENTS) != 0
        || set_nonblocking(net->listen_fd) != 0) {
        SL_ERROR("net: listen failed: %s", sock_error());
        sock_close(net->listen_fd);
        sock_done();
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

    if (c->fd != SL_BAD_SOCK) {
        sock_close(c->fd);
    }
    free(c->rbuf);
    free(c->wbuf);
    memset(c, 0, sizeof(*c));
    c->fd = SL_BAD_SOCK;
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
        if (net->clients[i].fd != SL_BAD_SOCK) {
            client_free(net, &net->clients[i], 0);
        }
    }
    sock_close(net->listen_fd);
    sock_done();
    free(net);
}

static sl_client *find_client(sl_net *net, int client_id)
{
    int i;

    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (net->clients[i].fd != SL_BAD_SOCK
            && net->clients[i].id == client_id) {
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
        sl_ssize n = send(c->fd, c->wbuf, (int)c->wlen, SL_SEND_FLAGS);
        if (n < 0) {
            if (sock_would_block()) {
                return 0;
            }
            if (sock_interrupted()) {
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
        sl_sock fd = accept(net->listen_fd, NULL, NULL);
        sl_client *slot = NULL;
        int i;

        if (fd == SL_BAD_SOCK) {
            return; /* EAGAIN or error: try again next poll */
        }
        set_no_inherit(fd);
        for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
            if (net->clients[i].fd == SL_BAD_SOCK) {
                slot = &net->clients[i];
                break;
            }
        }
        if (slot == NULL) {
            static const char msg[] =
                "{\"type\":\"error\",\"payload\":"
                "{\"code\":\"too_many_clients\","
                "\"message\":\"Too many clients connected\"}}\n";
            SL_WARN("net: rejecting client, %d clients connected",
                    SL_NET_MAX_CLIENTS);
            set_nosigpipe(fd);
            (void)send(fd, msg, (int)(sizeof(msg) - 1), SL_SEND_FLAGS);
            sock_close(fd);
            continue;
        }
        if (set_nonblocking(fd) != 0) {
            sock_close(fd);
            continue;
        }
        set_nosigpipe(fd);
        set_opt(fd, IPPROTO_TCP, TCP_NODELAY, 1);
        slot->rbuf = malloc(SL_NET_MAX_LINE + 1);
        if (slot->rbuf == NULL) {
            sock_close(fd);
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
                    if (c->fd == SL_BAD_SOCK || c->id != id) {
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
        sl_ssize n = recv(c->fd, chunk, (int)sizeof(chunk), 0);
        if (n > 0) {
            process_input(net, c, chunk, (size_t)n);
            if (c->fd == SL_BAD_SOCK || c->id != id) {
                return 0; /* already freed by a callback */
            }
            continue;
        }
        if (n == 0) {
            return -1; /* orderly shutdown by peer */
        }
        if (sock_would_block()) {
            return 0;
        }
        if (sock_interrupted()) {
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
        if (c->fd == SL_BAD_SOCK) {
            continue;
        }
        id = c->id;
        if (!c->closing && client_read(net, c) != 0) {
            SL_INFO("net: client %d disconnected", id);
            client_free(net, c, 1);
            continue;
        }
        if (c->fd != SL_BAD_SOCK && c->id == id && client_flush(c) != 0) {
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
        if (net->clients[i].fd != SL_BAD_SOCK) {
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
        if (net->clients[i].fd != SL_BAD_SOCK) {
            count++;
        }
    }
    return count;
}

uint16_t sl_net_port(const sl_net *net)
{
    return net != NULL ? net->port : 0;
}

void sl_net_flush(sl_net *net)
{
    int i;

    if (net == NULL) {
        return;
    }
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        sl_client *c = &net->clients[i];
        if (c->fd != SL_BAD_SOCK) {
            (void)client_flush(c);
        }
    }
}
