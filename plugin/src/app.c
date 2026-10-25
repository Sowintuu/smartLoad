/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "app.h"

#include "cJSON.h"
#include "log.h"
#include "net.h"

#include <stdlib.h>
#include <string.h>

/* Seconds between attempts to open the server port after a failure. */
#define SL_NET_RETRY_S 10.0

typedef struct sl_app_client {
    int id;        /* 0 = slot unused */
    int greeted;   /* hello received and accepted */
    int protocol;  /* protocol version announced by the client */
} sl_app_client;

struct sl_app {
    sl_config cfg;
    sl_sim_io sim;
    sl_net *net;
    double net_retry_in;
    double push_in;
    sl_aircraft_info aircraft;
    sl_app_client clients[SL_NET_MAX_CLIENTS];
};

/* ---- message helpers --------------------------------------------------- */

static void send_json(sl_app *app, int client_id, cJSON *msg)
{
    char *text = cJSON_PrintUnformatted(msg);

    if (text == NULL) {
        SL_ERROR("protocol: out of memory while encoding a message");
        return;
    }
    sl_net_send(app->net, client_id, text, strlen(text));
    cJSON_free(text);
}

/*
 * Builds an envelope {type, id?, payload}. Takes ownership of payload (may be
 * NULL), copies req_id (may be NULL).
 */
static cJSON *make_msg(const char *type, cJSON *payload, const cJSON *req_id)
{
    cJSON *msg = cJSON_CreateObject();

    cJSON_AddStringToObject(msg, "type", type);
    if (req_id != NULL) {
        cJSON_AddItemToObject(msg, "id", cJSON_Duplicate(req_id, 1));
    }
    if (payload == NULL) {
        payload = cJSON_CreateObject();
    }
    cJSON_AddItemToObject(msg, "payload", payload);
    return msg;
}

static void send_msg(sl_app *app, int client_id, const char *type,
                     cJSON *payload, const cJSON *req_id)
{
    cJSON *msg = make_msg(type, payload, req_id);

    send_json(app, client_id, msg);
    cJSON_Delete(msg);
}

/* Sends to all clients that completed the hello handshake. */
static void broadcast_msg(sl_app *app, const char *type, cJSON *payload)
{
    cJSON *msg = make_msg(type, payload, NULL);
    char *text = cJSON_PrintUnformatted(msg);
    int i;

    cJSON_Delete(msg);
    if (text == NULL) {
        return;
    }
    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (app->clients[i].id != 0 && app->clients[i].greeted) {
            sl_net_send(app->net, app->clients[i].id, text, strlen(text));
        }
    }
    cJSON_free(text);
}

static void send_error(sl_app *app, int client_id, const cJSON *req_id,
                       const char *code, const char *message)
{
    cJSON *payload = cJSON_CreateObject();

    cJSON_AddStringToObject(payload, "code", code);
    cJSON_AddStringToObject(payload, "message", message);
    send_msg(app, client_id, "error", payload, req_id);
}

/* ---- payload builders --------------------------------------------------- */

static cJSON *welcome_payload(const sl_app *app)
{
    cJSON *p = cJSON_CreateObject();
    sl_sim_versions v;

    memset(&v, 0, sizeof(v));
    if (app->sim.versions != NULL) {
        app->sim.versions(app->sim.ctx, &v);
    }
    cJSON_AddStringToObject(p, "plugin", "smartLoad");
    cJSON_AddStringToObject(p, "plugin_version", SL_VERSION);
    cJSON_AddNumberToObject(p, "protocol", SL_PROTOCOL_VERSION);
    cJSON_AddNumberToObject(p, "xplane_version", v.xplane);
    cJSON_AddNumberToObject(p, "xplm_version", v.xplm);
    return p;
}

static cJSON *aircraft_payload(const sl_app *app)
{
    cJSON *p = cJSON_CreateObject();

    cJSON_AddStringToObject(p, "icao", app->aircraft.icao);
    cJSON_AddStringToObject(p, "author", app->aircraft.author);
    cJSON_AddStringToObject(p, "description", app->aircraft.description);
    cJSON_AddStringToObject(p, "acf_file", app->aircraft.acf_file);
    cJSON_AddStringToObject(p, "acf_path", app->aircraft.acf_path);
    /* Adapters and profiles arrive in M1/M4. */
    cJSON_AddStringToObject(p, "adapter", "none");
    cJSON_AddNullToObject(p, "profile");
    cJSON_AddObjectToObject(p, "capabilities");
    return p;
}

static cJSON *state_payload(const sl_app *app)
{
    cJSON *p = cJSON_CreateObject();
    int paused = app->sim.is_paused != NULL
                     ? app->sim.is_paused(app->sim.ctx)
                     : 0;
    double sim_time = app->sim.sim_time != NULL
                          ? app->sim.sim_time(app->sim.ctx)
                          : 0.0;

    cJSON_AddStringToObject(p, "state", "IDLE");
    cJSON_AddBoolToObject(p, "sim_paused", paused);
    cJSON_AddNumberToObject(p, "sim_time", sim_time);
    cJSON_AddNumberToObject(p, "clients", sl_net_client_count(app->net));
    return p;
}

/* ---- client table ------------------------------------------------------- */

static sl_app_client *client_get(sl_app *app, int id)
{
    int i;

    for (i = 0; i < SL_NET_MAX_CLIENTS; i++) {
        if (app->clients[i].id == id) {
            return &app->clients[i];
        }
    }
    return NULL;
}

static void on_conn(void *user, int client_id, int connected)
{
    sl_app *app = user;
    sl_app_client *c;

    if (connected) {
        c = client_get(app, 0);
        if (c != NULL) {
            memset(c, 0, sizeof(*c));
            c->id = client_id;
        }
    } else {
        c = client_get(app, client_id);
        if (c != NULL) {
            memset(c, 0, sizeof(*c));
        }
    }
}

/* ---- dispatch ----------------------------------------------------------- */

static void handle_hello(sl_app *app, sl_app_client *c, const cJSON *req_id,
                         const cJSON *payload)
{
    const cJSON *proto = cJSON_GetObjectItemCaseSensitive(payload, "protocol");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(payload, "client");

    if (!cJSON_IsNumber(proto)) {
        send_error(app, c->id, req_id, "bad_message",
                   "hello needs a numeric 'protocol'");
        return;
    }
    if (proto->valueint > SL_PROTOCOL_VERSION) {
        send_error(app, c->id, req_id, "protocol_unsupported",
                   "Client protocol is newer than the plugin; "
                   "please update the smartLoad plugin");
        return;
    }
    c->greeted = 1;
    c->protocol = proto->valueint;
    SL_INFO("protocol: client %d is '%s', protocol %d", c->id,
            cJSON_IsString(name) ? name->valuestring : "?", c->protocol);
    send_msg(app, c->id, "welcome", welcome_payload(app), req_id);
    send_msg(app, c->id, "aircraft", aircraft_payload(app), NULL);
    send_msg(app, c->id, "state", state_payload(app), NULL);
}

/* Message types of later milestones; answered with not_implemented. */
static const char *const k_planned_types[] = {
    "set_loadsheet", "start", "pause", "resume", "abort", "deboard",
    "instant", "set_time_factor", "set_options", "ground",
    "ready_for_departure", "probe", "export_profile", NULL
};

static int is_planned_type(const char *type)
{
    int i;

    for (i = 0; k_planned_types[i] != NULL; i++) {
        if (strcmp(type, k_planned_types[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static void on_line(void *user, int client_id, const char *line, size_t len)
{
    sl_app *app = user;
    sl_app_client *c = client_get(app, client_id);
    cJSON *msg;
    const cJSON *type;
    const cJSON *req_id;
    const cJSON *payload;

    if (c == NULL) {
        return;
    }
    msg = cJSON_ParseWithLength(line, len);
    if (!cJSON_IsObject(msg)) {
        send_error(app, client_id, NULL, "bad_json",
                   "Message is not a JSON object");
        cJSON_Delete(msg);
        return;
    }
    type = cJSON_GetObjectItemCaseSensitive(msg, "type");
    req_id = cJSON_GetObjectItemCaseSensitive(msg, "id");
    payload = cJSON_GetObjectItemCaseSensitive(msg, "payload");
    if (req_id != NULL && !cJSON_IsNumber(req_id) && !cJSON_IsString(req_id)) {
        req_id = NULL;
    }

    if (!cJSON_IsString(type)) {
        send_error(app, client_id, req_id, "bad_message",
                   "Message needs a string 'type'");
    } else if (strcmp(type->valuestring, "hello") == 0) {
        handle_hello(app, c, req_id, payload);
    } else if (!c->greeted) {
        send_error(app, client_id, req_id, "hello_required",
                   "Send 'hello' first");
    } else if (strcmp(type->valuestring, "get_state") == 0) {
        send_msg(app, client_id, "state", state_payload(app), req_id);
    } else if (strcmp(type->valuestring, "get_aircraft") == 0) {
        send_msg(app, client_id, "aircraft", aircraft_payload(app), req_id);
    } else if (is_planned_type(type->valuestring)) {
        send_error(app, client_id, req_id, "not_implemented",
                   "Not implemented in this plugin version");
    } else {
        send_error(app, client_id, req_id, "unknown_type",
                   "Unknown message type");
    }
    cJSON_Delete(msg);
}

/* ---- lifecycle ---------------------------------------------------------- */

static void try_start_server(sl_app *app)
{
    const char *addr = app->cfg.allow_lan ? "0.0.0.0" : "127.0.0.1";

    app->net = sl_net_create(addr, app->cfg.port, on_line, on_conn, app);
    if (app->net == NULL) {
        SL_ERROR("server not running, retrying in %.0f s", SL_NET_RETRY_S);
        app->net_retry_in = SL_NET_RETRY_S;
    }
}

static void read_aircraft(sl_app *app)
{
    memset(&app->aircraft, 0, sizeof(app->aircraft));
    if (app->sim.aircraft_info != NULL) {
        app->sim.aircraft_info(app->sim.ctx, &app->aircraft);
    }
    SL_INFO("aircraft: '%s' (%s) by '%s', file %s", app->aircraft.description,
            app->aircraft.icao, app->aircraft.author, app->aircraft.acf_file);
}

sl_app *sl_app_create(const sl_config *cfg, const sl_sim_io *sim)
{
    sl_app *app = calloc(1, sizeof(*app));

    if (app == NULL) {
        return NULL;
    }
    app->cfg = *cfg;
    app->sim = *sim;
    read_aircraft(app);
    try_start_server(app);
    return app;
}

void sl_app_destroy(sl_app *app)
{
    if (app == NULL) {
        return;
    }
    sl_net_destroy(app->net);
    free(app);
}

void sl_app_tick(sl_app *app, double dt)
{
    if (app->net == NULL) {
        app->net_retry_in -= dt;
        if (app->net_retry_in <= 0.0) {
            try_start_server(app);
        }
        if (app->net == NULL) {
            return;
        }
    }

    sl_net_poll(app->net);

    app->push_in -= dt;
    if (app->push_in <= 0.0) {
        app->push_in += 1.0 / app->cfg.state_push_hz;
        if (app->push_in < 0.0) {
            app->push_in = 1.0 / app->cfg.state_push_hz;
        }
        broadcast_msg(app, "state", state_payload(app));
    }

    /* Flush what was queued in this tick right away. */
    sl_net_poll(app->net);
}

void sl_app_aircraft_changed(sl_app *app)
{
    read_aircraft(app);
    broadcast_msg(app, "aircraft", aircraft_payload(app));
}

uint16_t sl_app_port(const sl_app *app)
{
    return app->net != NULL ? sl_net_port(app->net) : 0;
}
