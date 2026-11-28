/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "app.h"

#include "adapter.h"
#include "cJSON.h"
#include "doors.h"
#include "ground.h"
#include "jetway.h"
#include "log.h"
#include "net.h"
#include "probe.h"
#include "profile.h"
#include "pushback.h"
#include "turn.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Seconds between attempts to open the server port after a failure. */
#define SL_NET_RETRY_S 10.0
#define SL_MAX_PAX 999
#define SL_MAX_BAGS 2000
#define SL_MAX_CARGO_KG 200000.0
#define SL_MAX_FUEL_KG 500000.0
#define SL_MAX_WEIGHT_KG 1000000.0
/* Size limit for flight and plan info echoed back to the clients. */
#define SL_MAX_INFO_JSON 4096
/* Delay before chocks written by smartLoad are read back from the sim. */
#define CHOCKS_SYNC_S 2.0
/* A door counts as open from this ratio on. */
#define DOOR_OPEN_RATIO 0.9
/* ... and as closed below this one. */
#define DOOR_CLOSED_RATIO 0.05
/* Pushback truck: the aircraft counts as stopped below 0.5 kt. */
#define PUSHBACK_STOPPED_MS 0.257

typedef struct sl_app_client {
    int id;        /* 0 = slot unused */
    int greeted;   /* hello received and accepted */
    int protocol;  /* protocol version announced by the client */
} sl_app_client;

struct sl_app {
    sl_config cfg;
    char cfg_path[1024];
    sl_sim_io sim;
    sl_net *net;
    double net_retry_in;
    double push_in;
    sl_aircraft_info aircraft;
    sl_adapter *adapter;
    int adapter_ok;
    sl_layout layout;
    sl_turn turn;
    sl_ground ground;
    sl_phase phase;
    sl_doors doors;
    sl_jetway jetway;  /* kept across aircraft setups of one flight */
    sl_pushback pushback;  /* same */
    sl_state pushback_state;  /* turnaround state seen by the pushback */
    int ext_pwr;  /* EXT PWR switch: -1 unknown */
    double setup_in;        /* > 0: setup pending (sl_app_aircraft_loaded) */
    double chocks_sync_in;  /* s until chocks are read back from the sim */
    char plugin_dir[1024];    /* folder of smartLoad.json, "" = none */
    char profiles_dir[1100];  /* "" = none */
    sl_profile profile;
    int has_profile;
    char adapter_override[16];  /* "" = profile / detection */
    int keep_load;              /* next setup keeps the payload */
    /* "flight" and "plan" objects of the loadsheet, echoed in the state */
    cJSON *sheet_flight;
    cJSON *sheet_plan;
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

static void send_ack(sl_app *app, int client_id, const cJSON *req_id,
                     const char *request)
{
    cJSON *payload = cJSON_CreateObject();

    cJSON_AddStringToObject(payload, "request", request);
    send_msg(app, client_id, "ack", payload, req_id);
}

/* Masses with 0.1 kg resolution keep the messages short. */
static void add_kg(cJSON *obj, const char *key, double kg)
{
    cJSON_AddNumberToObject(obj, key, round(kg * 10.0) / 10.0);
}

/* Adds kg, or null if 0 (unknown). */
static void add_kg_or_null(cJSON *obj, const char *key, double kg)
{
    if (kg > 0.0) {
        add_kg(obj, key, kg);
    } else {
        cJSON_AddNullToObject(obj, key);
    }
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

/* A rate or similar: the value, or null if 0 (unknown / default). */
static void add_number_or_null(cJSON *obj, const char *key, double value)
{
    if (value > 0.0) {
        cJSON_AddNumberToObject(obj, key, round(value * 10.0) / 10.0);
    } else {
        cJSON_AddNullToObject(obj, key);
    }
}

/* XP12 payload station (0-based) or null. */
static void add_station(cJSON *obj, int station_plus_1)
{
    if (station_plus_1 > 0) {
        cJSON_AddNumberToObject(obj, "station", station_plus_1 - 1);
    } else {
        cJSON_AddNullToObject(obj, "station");
    }
}

static cJSON *aircraft_payload(const sl_app *app)
{
    const sl_layout *l = &app->layout;
    cJSON *p = cJSON_CreateObject();
    cJSON *list;
    cJSON *limits;
    cJSON *caps;
    int i;

    cJSON_AddStringToObject(p, "icao", app->aircraft.icao);
    cJSON_AddStringToObject(p, "author", app->aircraft.author);
    cJSON_AddStringToObject(p, "description", app->aircraft.description);
    cJSON_AddStringToObject(p, "acf_file", app->aircraft.acf_file);
    cJSON_AddStringToObject(p, "acf_path", app->aircraft.acf_path);
    cJSON_AddStringToObject(p, "adapter",
                            app->adapter != NULL ? app->adapter->name
                                                 : "none");
    cJSON_AddBoolToObject(p, "supported", app->adapter_ok);
    if (app->adapter_override[0] != '\0') {
        cJSON_AddStringToObject(p, "adapter_override", app->adapter_override);
    } else {
        cJSON_AddNullToObject(p, "adapter_override");
    }
    if (app->has_profile) {
        cJSON *prof = cJSON_AddObjectToObject(p, "profile");
        cJSON_AddStringToObject(prof, "id", app->profile.id);
        cJSON_AddStringToObject(prof, "name", app->profile.name);
        cJSON_AddStringToObject(prof, "status", app->profile.status);
        cJSON_AddStringToObject(prof, "file", app->profile.path);
    } else {
        cJSON_AddNullToObject(p, "profile");
    }
    caps = cJSON_AddObjectToObject(p, "capabilities");
    cJSON_AddBoolToObject(caps, "chocks_visible",
                          app->adapter != NULL && app->adapter->has_chocks);
    cJSON_AddBoolToObject(caps, "gpu_visible",
                          app->adapter != NULL && app->adapter->has_gpu);
    cJSON_AddBoolToObject(caps, "jetway",
                          app->jetway.provider != SL_JETWAY_NO_CONTROL);
    cJSON_AddStringToObject(caps, "jetway_provider",
                            sl_jetway_provider_name(app->jetway.provider));

    list = cJSON_AddArrayToObject(p, "zones");
    for (i = 0; i < l->n_zones; i++) {
        cJSON *z = cJSON_CreateObject();
        cJSON_AddStringToObject(z, "name", l->zones[i].name);
        if (l->zones[i].seats > 0) {
            cJSON_AddNumberToObject(z, "seats", l->zones[i].seats);
        } else {
            cJSON_AddNullToObject(z, "seats");
        }
        add_station(z, l->zones[i].station);
        cJSON_AddItemToArray(list, z);
    }
    list = cJSON_AddArrayToObject(p, "holds");
    for (i = 0; i < l->n_holds; i++) {
        cJSON *h = cJSON_CreateObject();
        cJSON_AddStringToObject(h, "name", l->holds[i].name);
        add_kg_or_null(h, "max_kg", l->holds[i].max_kg);
        add_station(h, l->holds[i].station);
        add_number_or_null(h, "rate_kg_min", l->holds[i].rate_kg_min);
        if (l->holds[i].door > 0) {
            cJSON_AddStringToObject(h, "door",
                                    l->doors[l->holds[i].door - 1].name);
        } else {
            cJSON_AddNullToObject(h, "door");
        }
        cJSON_AddItemToArray(list, h);
    }
    list = cJSON_AddArrayToObject(p, "doors");
    for (i = 0; i < l->n_doors; i++) {
        cJSON *d = cJSON_CreateObject();
        cJSON_AddStringToObject(d, "name", l->doors[i].name);
        cJSON_AddStringToObject(d, "type", l->doors[i].type == SL_DOOR_PAX
                                               ? "pax"
                                               : "cargo");
        cJSON_AddBoolToObject(d, "default", l->doors[i].default_used);
        add_number_or_null(d, "boarding_rate", l->doors[i].board_rate);
        add_number_or_null(d, "deboarding_rate", l->doors[i].deboard_rate);
        cJSON_AddItemToArray(list, d);
    }
    cJSON_AddBoolToObject(caps, "doors_controlled",
                          app->adapter != NULL
                              && app->adapter->set_door != NULL
                              && l->n_doors > 0);
    list = cJSON_AddArrayToObject(p, "tanks");
    for (i = 0; i < l->n_tanks; i++) {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "name", l->tanks[i].name);
        add_kg(t, "capacity_kg", l->tanks[i].capacity_kg);
        cJSON_AddItemToArray(list, t);
    }
    limits = cJSON_AddObjectToObject(p, "limits");
    add_kg_or_null(limits, "oew_kg", l->oew_kg);
    add_kg_or_null(limits, "mzfw_kg", l->mzfw_kg);
    add_kg_or_null(limits, "mtow_kg", l->mtow_kg);
    add_kg_or_null(limits, "mlw_kg", l->mlw_kg);
    add_kg(limits, "fuel_capacity_kg", sl_layout_fuel_capacity(l));
    if (l->fuel_density_kg_l > 0.0) {
        cJSON_AddNumberToObject(p, "fuel_density_kg_l", l->fuel_density_kg_l);
    } else {
        cJSON_AddNullToObject(p, "fuel_density_kg_l");
    }
    if (sl_layout_seats(l) > 0) {
        cJSON_AddNumberToObject(limits, "seats", sl_layout_seats(l));
    } else {
        cJSON_AddNullToObject(limits, "seats");
    }
    return p;
}

static cJSON *load_json(const sl_load *load, const sl_layout *l)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *list;
    int i;

    cJSON_AddNumberToObject(o, "pax", sl_load_pax(load, l));
    list = cJSON_AddArrayToObject(o, "pax_zones");
    for (i = 0; i < l->n_zones; i++) {
        cJSON_AddItemToArray(list, cJSON_CreateNumber(load->pax[i]));
    }
    cJSON_AddNumberToObject(o, "bags", sl_load_bags(load, l));
    add_kg(o, "cargo_kg", sl_load_cargo(load, l));
    list = cJSON_AddArrayToObject(o, "holds");
    for (i = 0; i < l->n_holds; i++) {
        cJSON *h = cJSON_CreateObject();
        cJSON_AddNumberToObject(h, "bags", load->bags[i]);
        add_kg(h, "cargo_kg", load->cargo_kg[i]);
        cJSON_AddItemToArray(list, h);
    }
    add_kg(o, "fuel_kg", sl_load_fuel(load, l));
    list = cJSON_AddArrayToObject(o, "tanks");
    for (i = 0; i < l->n_tanks; i++) {
        cJSON_AddItemToArray(
            list, cJSON_CreateNumber(round(load->fuel_kg[i] * 10.0) / 10.0));
    }
    return o;
}

static const char *const k_distribution_names[] = {
    "even", "front", "rear", "random", "manual"
};

static cJSON *loadsheet_json(const sl_app *app, const sl_loadsheet *s)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *bags;
    cJSON *fuel;
    cJSON *limits;

    cJSON_AddStringToObject(o, "source", s->source);
    cJSON_AddNumberToObject(o, "pax", s->pax);
    add_kg(o, "pax_weight_kg", s->pax_weight_kg);
    bags = cJSON_AddObjectToObject(o, "bags");
    cJSON_AddNumberToObject(bags, "count", s->bags);
    add_kg(bags, "weight_kg", s->bag_weight_kg);
    add_kg(o, "cargo_kg", s->cargo_kg);
    add_kg(o, "block_fuel_kg", s->block_fuel_kg);
    cJSON_AddStringToObject(o, "distribution",
                            k_distribution_names[s->distribution]);
    if (s->has_seed) {
        cJSON_AddNumberToObject(o, "seed", (double)s->seed);
    }
    if (s->distribution == SL_DIST_MANUAL) {
        cJSON *arr = cJSON_AddArrayToObject(o, "pax_zones");
        int i;
        for (i = 0; i < app->layout.n_zones; i++) {
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(s->zone_pax[i]));
        }
    }
    if (s->manual_holds) {
        cJSON *arr = cJSON_AddArrayToObject(o, "hold_cargo_kg");
        int i;
        for (i = 0; i < app->layout.n_holds; i++) {
            cJSON_AddItemToArray(
                arr, cJSON_CreateNumber(round(s->hold_cargo_kg[i] * 10.0)
                                        / 10.0));
        }
    }
    {
        cJSON *rates = NULL;
        int i;
        for (i = 0; i < app->layout.n_doors; i++) {
            if (s->door_rate[i] > 0.0) {
                if (rates == NULL) {
                    rates = cJSON_AddObjectToObject(o, "door_rates");
                }
                cJSON_AddNumberToObject(rates, app->layout.doors[i].name,
                                        s->door_rate[i]);
            }
        }
    }
    if (s->door_mask != 0) {
        cJSON *arr = cJSON_AddArrayToObject(o, "doors");
        int i;
        for (i = 0; i < app->layout.n_doors; i++) {
            if (s->door_mask & (1u << i)) {
                cJSON_AddItemToArray(
                    arr, cJSON_CreateString(app->layout.doors[i].name));
            }
        }
    }
    fuel = cJSON_AddObjectToObject(o, "fuel");
    add_kg_or_null(fuel, "taxi_kg", s->taxi_fuel_kg);
    add_kg_or_null(fuel, "trip_kg", s->trip_fuel_kg);
    limits = cJSON_AddObjectToObject(o, "limits");
    add_kg_or_null(limits, "mzfw_kg", s->mzfw_kg);
    add_kg_or_null(limits, "mtow_kg", s->mtow_kg);
    add_kg_or_null(limits, "mlw_kg", s->mlw_kg);
    if (s->max_pax > 0) {
        cJSON_AddNumberToObject(limits, "max_pax", s->max_pax);
    } else {
        cJSON_AddNullToObject(limits, "max_pax");
    }
    cJSON_AddItemToObject(o, "flight",
                          app->sheet_flight != NULL
                              ? cJSON_Duplicate(app->sheet_flight, 1)
                              : cJSON_CreateObject());
    cJSON_AddItemToObject(o, "plan",
                          app->sheet_plan != NULL
                              ? cJSON_Duplicate(app->sheet_plan, 1)
                              : cJSON_CreateObject());
    return o;
}

static cJSON *weights_json(const sl_weights *w, const sl_loadsheet *sheet)
{
    cJSON *o = cJSON_CreateObject();

    add_kg_or_null(o, "oew_kg", w->oew);
    add_kg(o, "payload_kg", w->payload);
    add_kg(o, "zfw_kg", w->zfw);
    add_kg(o, "fuel_kg", w->fuel);
    add_kg(o, "total_kg", w->ramp);
    if (sheet != NULL && sheet->taxi_fuel_kg > 0.0) {
        add_kg(o, "tow_kg", w->tow);
    } else {
        cJSON_AddNullToObject(o, "tow_kg");
    }
    if (w->law > 0.0) {
        add_kg(o, "law_kg", w->law);
    } else {
        cJSON_AddNullToObject(o, "law_kg");
    }
    return o;
}

static cJSON *limits_json(const sl_limits *lim, int exceeded)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *list;

    add_kg_or_null(o, "mzfw_kg", lim->mzfw_kg);
    add_kg_or_null(o, "mtow_kg", lim->mtow_kg);
    add_kg_or_null(o, "mlw_kg", lim->mlw_kg);
    add_kg(o, "fuel_capacity_kg", lim->fuel_capacity_kg);
    if (lim->seats > 0) {
        cJSON_AddNumberToObject(o, "seats", lim->seats);
    } else {
        cJSON_AddNullToObject(o, "seats");
    }
    list = cJSON_AddArrayToObject(o, "exceeded");
    if (exceeded & SL_LIMIT_MZFW) {
        cJSON_AddItemToArray(list, cJSON_CreateString("MZFW"));
    }
    if (exceeded & SL_LIMIT_MTOW) {
        cJSON_AddItemToArray(list, cJSON_CreateString("MTOW"));
    }
    if (exceeded & SL_LIMIT_MLW) {
        cJSON_AddItemToArray(list, cJSON_CreateString("MLW"));
    }
    if (exceeded & SL_LIMIT_SEATS) {
        cJSON_AddItemToArray(list, cJSON_CreateString("SEATS"));
    }
    return o;
}

/* Converts simulated seconds into real seconds at the current factor. */
static double real_seconds(const sl_turn *t, double sim_s)
{
    return t->time_factor > 0 ? sim_s / t->time_factor : 0.0;
}

static cJSON *ops_json(const sl_app *app, double *eta_total)
{
    const sl_engine *e = &app->turn.engine;
    cJSON *ops = cJSON_CreateObject();
    int k;

    *eta_total = -1.0;
    for (k = 0; k < SL_OP_COUNT; k++) {
        const sl_op *op = &e->ops[k];
        cJSON *o = cJSON_AddObjectToObject(ops, sl_op_kind_name(k));
        double eta = sl_engine_eta(e, (sl_op_kind)k);

        cJSON_AddStringToObject(o, "status", sl_op_status_name(op->status));
        cJSON_AddStringToObject(o, "direction",
                                op->direction > 0
                                    ? "load"
                                    : (op->direction < 0 ? "unload"
                                                         : "none"));
        cJSON_AddNumberToObject(
            o, "progress",
            round(sl_engine_progress(e, (sl_op_kind)k) * 1000.0) / 1000.0);
        if (eta >= 0.0) {
            double real = real_seconds(&app->turn, eta);
            cJSON_AddNumberToObject(o, "eta_s", round(real));
            if (real > *eta_total) {
                *eta_total = real;
            }
        } else {
            cJSON_AddNullToObject(o, "eta_s");
        }
        if (op->blocked != NULL && op->status != SL_OP_IDLE
            && op->status != SL_OP_DONE) {
            cJSON_AddStringToObject(o, "blocked", op->blocked);
        } else {
            cJSON_AddNullToObject(o, "blocked");
        }
        if (sl_turn_op_warning(&app->turn, (sl_op_kind)k) != NULL) {
            cJSON_AddStringToObject(
                o, "warning", sl_turn_op_warning(&app->turn, (sl_op_kind)k));
        } else {
            cJSON_AddNullToObject(o, "warning");
        }
    }
    return ops;
}

static const char *pending_text(const sl_ground_item *item)
{
    return item->pending < 0 ? NULL : (item->pending ? "on" : "off");
}

static cJSON *ground_json(const sl_app *app)
{
    const sl_ground *g = &app->ground;
    cJSON *o = cJSON_CreateObject();
    int k;

    for (k = 0; k < SL_GROUND_COUNT; k++) {
        const sl_ground_item *item = &g->items[k];
        const char *name = sl_ground_kind_name((sl_ground_kind)k);
        char key[32];
        cJSON_AddBoolToObject(o, name, item->on);
        snprintf(key, sizeof(key), "%s_pending", name);
        if (pending_text(item) != NULL) {
            cJSON_AddStringToObject(o, key, pending_text(item));
        } else {
            cJSON_AddNullToObject(o, key);
        }
    }
    if (app->ext_pwr >= 0) {
        cJSON_AddBoolToObject(o, "ext_pwr", app->ext_pwr);
    } else {
        cJSON_AddNullToObject(o, "ext_pwr");
    }
    cJSON_AddStringToObject(
        o, "jetway_status",
        sl_jetway_status_name(sl_jetway_status_get(&app->jetway)));
    cJSON_AddBoolToObject(o, "deboard_wait_jetway", g->deboard_wait_jetway);
    cJSON_AddBoolToObject(o, "chocks_wait_brake", g->chocks_wait_brake);
    cJSON_AddBoolToObject(o, "departure_armed",
                          sl_ground_departure_armed(g, app->turn.state));
    cJSON_AddBoolToObject(o, "ready_for_departure", g->ready);
    if (g->deboard_timer >= 0.0) {
        cJSON_AddNumberToObject(o, "deboard_in_s",
                                round(real_seconds(&app->turn,
                                                   g->deboard_timer)));
    } else {
        cJSON_AddNullToObject(o, "deboard_in_s");
    }
    return o;
}

/* Better Pushback (docs/SPEC.md, 8.8.7). */
static cJSON *pushback_json(const sl_app *app)
{
    const sl_pushback *pb = &app->pushback;
    cJSON *o = cJSON_CreateObject();
    cJSON *wait = cJSON_CreateArray();
    int i;

    cJSON_AddBoolToObject(o, "available", pb->available);
    cJSON_AddBoolToObject(o, "enabled", app->cfg.ground.pushback);
    cJSON_AddStringToObject(o, "status", sl_pb_status_name(pb->status));
    cJSON_AddBoolToObject(o, "requested", pb->requested);
    cJSON_AddBoolToObject(o, "planned", pb->planned);
    for (i = 0; i < SL_PB_WAIT_COUNT; i++) {
        if (pb->status == SL_PB_WAITING && (pb->missing & (1u << i))) {
            cJSON_AddItemToArray(wait,
                                 cJSON_CreateString(sl_pb_wait_name(i)));
        }
    }
    cJSON_AddItemToObject(o, "waiting_for", wait);
    cJSON_AddBoolToObject(o, "own", pb->own);
    if (pb->clear_side != 0 && pb->status == SL_PB_RELEASED) {
        cJSON_AddStringToObject(o, "clear_side",
                                pb->clear_side > 0 ? "right" : "left");
    } else {
        cJSON_AddNullToObject(o, "clear_side");
    }
    return o;
}

/* [{name, open (0..1 or null), wanted}] */
static cJSON *doors_json(const sl_app *app)
{
    cJSON *list = cJSON_CreateArray();
    int i;

    for (i = 0; i < app->layout.n_doors; i++) {
        const sl_door *d = &app->layout.doors[i];
        cJSON *o = cJSON_CreateObject();
        double ratio = app->adapter != NULL && app->adapter->door_open != NULL
                           ? app->adapter->door_open(app->adapter, d)
                           : -1.0;
        cJSON_AddStringToObject(o, "name", d->name);
        if (ratio >= 0.0) {
            cJSON_AddNumberToObject(o, "open", round(ratio * 100.0) / 100.0);
        } else {
            cJSON_AddNullToObject(o, "open");
        }
        cJSON_AddBoolToObject(o, "wanted", app->doors.want[i]);
        cJSON_AddItemToArray(list, o);
    }
    return list;
}

static cJSON *state_payload(const sl_app *app)
{
    const sl_turn *t = &app->turn;
    const sl_engine *e = &t->engine;
    const sl_layout *l = &e->layout;
    cJSON *p = cJSON_CreateObject();
    cJSON *ph;
    double eta;
    sl_weights w;
    sl_limits lim;
    const sl_loadsheet *sheet =
        t->has_sheet && !t->sheet_pending ? &t->sheet : NULL;
    int paused = app->sim.is_paused != NULL
                     ? app->sim.is_paused(app->sim.ctx)
                     : 0;
    double sim_time = app->sim.sim_time != NULL
                          ? app->sim.sim_time(app->sim.ctx)
                          : 0.0;

    cJSON_AddStringToObject(p, "state", sl_state_name(t->state));
    cJSON_AddBoolToObject(p, "paused", sl_turn_paused(t));
    cJSON_AddNumberToObject(p, "time_factor", t->time_factor);
    cJSON_AddBoolToObject(p, "sim_paused", paused);
    cJSON_AddNumberToObject(p, "sim_time", round(sim_time * 10.0) / 10.0);
    cJSON_AddNumberToObject(p, "clients", sl_net_client_count(app->net));

    if (t->has_sheet) {
        cJSON_AddItemToObject(p, "loadsheet",
                              loadsheet_json(app, &t->sheet));
    } else {
        cJSON_AddNullToObject(p, "loadsheet");
    }
    cJSON_AddBoolToObject(p, "loadsheet_pending", t->sheet_pending);

    cJSON_AddItemToObject(p, "ops", ops_json(app, &eta));
    if (eta >= 0.0) {
        cJSON_AddNumberToObject(p, "eta_s", round(eta));
    } else {
        cJSON_AddNullToObject(p, "eta_s");
    }
    cJSON_AddItemToObject(p, "current", load_json(&e->current, l));
    cJSON_AddItemToObject(p, "target", load_json(&e->target, l));

    sl_turn_limits(t, &lim);
    sl_turn_weights(t, 0, &w);
    cJSON_AddItemToObject(p, "weights", weights_json(&w, sheet));
    sl_turn_weights(t, 1, &w);
    cJSON_AddItemToObject(p, "target_weights", weights_json(&w, sheet));
    cJSON_AddItemToObject(p, "limits",
                          limits_json(&lim, sl_turn_target_exceeded(t)));

    cJSON_AddItemToObject(p, "ground", ground_json(app));
    cJSON_AddItemToObject(p, "pushback", pushback_json(app));
    cJSON_AddItemToObject(p, "doors", doors_json(app));
    {
        double cg = app->adapter != NULL && app->adapter->cg_mac != NULL
                        ? app->adapter->cg_mac(app->adapter)
                        : -1.0;
        if (cg >= 0.0) {
            cJSON_AddNumberToObject(p, "cg_mac_pct", round(cg * 10.0) / 10.0);
        } else {
            cJSON_AddNullToObject(p, "cg_mac_pct");
        }
    }
    ph = cJSON_AddObjectToObject(p, "phase");
    cJSON_AddBoolToObject(ph, "on_ground", app->phase.on_ground);
    cJSON_AddNumberToObject(
        ph, "groundspeed_kt",
        round(app->phase.groundspeed_ms / SL_KT_TO_MS * 10.0) / 10.0);
    cJSON_AddBoolToObject(ph, "engines_running", app->phase.engines_running);
    cJSON_AddBoolToObject(ph, "parking_brake", app->phase.parking_brake);
    cJSON_AddBoolToObject(ph, "brake_holds", app->phase.brake_holds);
    cJSON_AddBoolToObject(ph, "beacon", app->phase.beacon);
    return p;
}

static void broadcast_state(sl_app *app)
{
    broadcast_msg(app, "state", state_payload(app));
}

/* ---- events ------------------------------------------------------------- */

static void on_event(void *user, sl_log_level level, const char *code,
                     const char *message)
{
    sl_app *app = user;
    cJSON *p = cJSON_CreateObject();
    const char *lvl = level >= SL_LOG_ERROR
                          ? "error"
                          : (level == SL_LOG_WARN ? "warning" : "info");

    cJSON_AddStringToObject(p, "level", lvl);
    cJSON_AddStringToObject(p, "code", code);
    cJSON_AddStringToObject(p, "message", message);
    cJSON_AddNumberToObject(p, "time", (double)time(NULL));
    broadcast_msg(app, "event", p);
}

/* ---- aircraft ----------------------------------------------------------- */

static void write_load(sl_app *app)
{
    sl_engine *e = &app->turn.engine;

    if (!app->adapter_ok) {
        return;
    }
    app->adapter->write_load(app->adapter, &app->layout, &e->current,
                             e->pax_weight_kg, e->bag_weight_kg,
                             !sl_engine_busy(e));
    e->load_changed = 0;
}

/* Profile values win over the options for this aircraft. */
static double default_pax_weight(const sl_app *app)
{
    return app->has_profile && app->profile.pax_weight_kg > 0.0
               ? app->profile.pax_weight_kg
               : app->cfg.default_pax_weight_kg;
}

static double default_bag_weight(const sl_app *app)
{
    return app->has_profile && app->profile.bag_weight_kg > 0.0
               ? app->profile.bag_weight_kg
               : app->cfg.default_bag_weight_kg;
}

static void turn_options(const sl_app *app, sl_turn_options *out)
{
    *out = app->cfg.turn;
    if (app->has_profile && app->profile.fuel_rate_kg_min > 0.0) {
        out->engine.fuel_rate_kg_min = app->profile.fuel_rate_kg_min;
    }
}

static sl_adapter *choose_adapter(sl_app *app)
{
    const char *name = app->adapter_override[0] != '\0'
                           ? app->adapter_override
                           : (app->has_profile ? app->profile.adapter : "");

    if (name[0] == '\0') {
        name = sl_adapter_is_toliss(&app->aircraft) ? "toliss" : "generic";
    }
    if (strcmp(name, "toliss") == 0) {
        return sl_adapter_toliss(&app->sim,
                                 app->has_profile ? &app->profile : NULL);
    }
    return sl_adapter_generic(&app->sim);
}

/* Shows changed chocks / GPU in the aircraft. */
static void write_ground(sl_app *app)
{
    sl_ground *g = &app->ground;

    if (!g->changed) {
        return;
    }
    g->changed = 0;
    if (!app->adapter_ok) {
        return;
    }
    app->adapter->set_chocks(app->adapter, g->items[SL_GROUND_CHOCKS].on);
    app->adapter->set_gpu(app->adapter, g->items[SL_GROUND_GPU].on);
    sl_jetway_set(&app->jetway, g->items[SL_GROUND_JETWAY].on);
    /* Give the sim time to show them before reading them back. */
    app->chocks_sync_in = CHOCKS_SYNC_S;
}

/* Takes over chocks placed or removed outside smartLoad (X-Plane menu). */
static void sync_chocks(sl_app *app, double dt)
{
    const sl_ground_item *item = &app->ground.items[SL_GROUND_CHOCKS];
    int on;

    if (app->chocks_sync_in > 0.0) {
        app->chocks_sync_in -= dt;
        return;
    }
    on = app->adapter->chocks_state(app->adapter);
    if (on >= 0 && on != item->on && item->pending < 0) {
        sl_ground_set(&app->ground, SL_GROUND_CHOCKS, on);
    }
}

/* Jetway: requests that ended without a docked jetway, and jetways
 * docked or retracted from openSAM's own menu (docs/SPEC.md, 8.7). */
static void sync_jetway(sl_app *app, double dt)
{
    const sl_ground_item *item = &app->ground.items[SL_GROUND_JETWAY];
    int result = sl_jetway_update(&app->jetway, dt);
    int on;

    if (result & SL_JETWAY_NO_JETWAY) {
        sl_ground_force(&app->ground, SL_GROUND_JETWAY, 0);
        on_event(app, SL_LOG_INFO, "JETWAY_NONE", "No jetway at this stand");
    } else if (result & SL_JETWAY_FAILED) {
        sl_ground_force(&app->ground, SL_GROUND_JETWAY, 0);
        on_event(app, SL_LOG_WARN, "JETWAY_FAILED",
                 "The jetway did not dock (start deboarding by hand)");
    }
    on = sl_jetway_external(&app->jetway);
    if (on >= 0 && on != item->on && item->pending < 0) {
        sl_ground_set(&app->ground, SL_GROUND_JETWAY, on);
    }
}

static int doors_controlled(const sl_app *app);
static void write_doors(sl_app *app, unsigned changed);

static void setup_aircraft(sl_app *app)
{
    double fuel[SL_MAX_TANKS] = {0};
    double payload = 0.0;
    sl_load current;
    sl_turn_options topt;
    int parked;
    int empty;
    int i;

    memset(&app->aircraft, 0, sizeof(app->aircraft));
    if (app->sim.aircraft_info != NULL) {
        app->sim.aircraft_info(app->sim.ctx, &app->aircraft);
    }
    SL_INFO("aircraft: '%s' (%s) by '%s', file %s", app->aircraft.description,
            app->aircraft.icao, app->aircraft.author, app->aircraft.acf_file);

    app->has_profile = sl_profile_find(&app->profile, &app->aircraft,
                                       app->profiles_dir);
    if (app->has_profile) {
        SL_INFO("profile: '%s' (%s, %s)", app->profile.name,
                app->profile.status, app->profile.path);
    } else {
        SL_INFO("profile: none, using sim values and defaults");
    }
    app->adapter = choose_adapter(app);
    app->adapter_ok = app->adapter->init(app->adapter, &app->layout) == 0;
    if (app->adapter_ok && app->has_profile) {
        sl_profile_apply(&app->profile, &app->layout);
    }
    SL_INFO("adapter: %s", app->adapter->name);
    turn_options(app, &topt);
    sl_turn_init(&app->turn, &app->layout, &topt,
                 (unsigned long long)time(NULL), on_event, app);
    sl_turn_set_time_factor(&app->turn, 1);
    sl_ground_init(&app->ground, &app->cfg.ground,
                   (unsigned long long)time(NULL) + 1, on_event, app);
    sl_jetway_detect(&app->jetway);
    sl_pushback_detect(&app->pushback);
    app->ground.has_jetway = app->jetway.provider != SL_JETWAY_NO_CONTROL;
    app->ext_pwr = -1;
    memset(&app->phase, 0, sizeof(app->phase));
    memset(&current, 0, sizeof(current));
    if (!app->adapter_ok) {
        SL_ERROR("aircraft not supported, loading disabled");
        return;
    }

    app->adapter->read_phase(app->adapter, &app->phase);
    app->adapter->read_load(app->adapter, &app->layout, fuel, &payload);
    for (i = 0; i < app->layout.n_tanks; i++) {
        current.fuel_kg[i] = fuel[i];
    }
    parked = app->phase.on_ground && !app->phase.engines_running;
    empty = parked && app->cfg.empty_payload_on_load && !app->keep_load;
    app->keep_load = 0;
    if (empty) {
        if (payload > 0.0) {
            SL_INFO("removing %.0f kg payload, aircraft starts empty",
                    payload);
        }
    } else if (app->adapter->read_payload == NULL
               || !app->adapter->read_payload(app->adapter, &app->layout,
                                              &current)) {
        if (payload > 0.0) {
            /* Unknown mix of pax and cargo: count it as freight. */
            current.cargo_kg[0] = payload;
        }
    }
    app->turn.engine.pax_weight_kg = default_pax_weight(app);
    app->turn.engine.bag_weight_kg = default_bag_weight(app);
    sl_turn_reset(&app->turn, &current, &app->phase);
    if (empty) {
        /* Otherwise the aircraft keeps what it has (and in flight a ToLiss
         * must not get its weights set again). */
        write_load(app);
    }
    sl_ground_reset(&app->ground, app->turn.state, &app->phase);
    if (app->jetway.want) {
        /* Set up again in the same flight: the jetway stays docked. */
        sl_ground_force(&app->ground, SL_GROUND_JETWAY, 1);
    }
    write_ground(app);
    sl_doors_init(&app->doors, (unsigned long long)time(NULL) + 2);
    if (parked && doors_controlled(app)) {
        /* smartLoad takes over all doors (ToLiss: no AUTO mode). */
        write_doors(app, (1u << app->layout.n_doors) - 1u);
    }
    app->ext_pwr = app->adapter->ext_pwr_switch(app->adapter);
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

/* ---- request parsing ---------------------------------------------------- */

/*
 * Reads an optional number in [lo, hi]. Returns 0 if ok (out unchanged when
 * missing), -1 if invalid (err filled).
 */
static int opt_number(const cJSON *obj, const char *key, double lo,
                      double hi, double *out, char *err, size_t err_size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (item == NULL || cJSON_IsNull(item)) {
        return 0;
    }
    if (!cJSON_IsNumber(item) || item->valuedouble < lo
        || item->valuedouble > hi) {
        snprintf(err, err_size, "'%s' must be a number from %g to %g", key,
                 lo, hi);
        return -1;
    }
    *out = item->valuedouble;
    return 0;
}

static void opt_string(const cJSON *obj, const char *key, char *out,
                       size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);

    if (cJSON_IsString(item)) {
        snprintf(out, size, "%s", item->valuestring);
    }
}

/* Array of n numbers in [lo, hi] (whole numbers if whole). */
static int number_array(const cJSON *arr, const char *key, int n, double lo,
                        double hi, int whole, double *out, char *err,
                        size_t err_size)
{
    const cJSON *it;
    int i = 0;

    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) != n) {
        snprintf(err, err_size, "'%s' must be an array of %d numbers", key,
                 n);
        return -1;
    }
    cJSON_ArrayForEach(it, arr) {
        if (!cJSON_IsNumber(it) || it->valuedouble < lo
            || it->valuedouble > hi
            || (whole && it->valuedouble != floor(it->valuedouble))) {
            snprintf(err, err_size, "'%s' has an invalid value", key);
            return -1;
        }
        out[i++] = it->valuedouble;
    }
    return 0;
}

/* "door_rates": {"L1": 15, ...} boarding pax/min per pax door. */
static int parse_door_rates(const sl_layout *l, const cJSON *rates,
                            sl_loadsheet *s, char *err, size_t err_size)
{
    const cJSON *it;
    int i;

    if (rates == NULL || cJSON_IsNull(rates)) {
        return 0;
    }
    if (!cJSON_IsObject(rates)) {
        snprintf(err, err_size, "'door_rates' must be an object");
        return -1;
    }
    cJSON_ArrayForEach(it, rates) {
        int found = 0;
        if (!cJSON_IsNumber(it) || it->valuedouble < 1.0
            || it->valuedouble > 60.0) {
            snprintf(err, err_size, "'door_rates': 1 to 60 pax/min");
            return -1;
        }
        for (i = 0; i < l->n_doors; i++) {
            if (l->doors[i].type == SL_DOOR_PAX
                && strcmp(l->doors[i].name, it->string) == 0) {
                s->door_rate[i] = it->valuedouble;
                found = 1;
            }
        }
        if (!found) {
            snprintf(err, err_size, "'door_rates': unknown passenger door");
            return -1;
        }
    }
    return 0;
}

/* distribution, pax_zones, hold_cargo_kg and doors (docs/SPEC.md, 11.5). */
static int parse_distribution(const sl_app *app, const cJSON *p,
                              sl_loadsheet *s, char *err, size_t err_size)
{
    const sl_layout *l = &app->layout;
    const cJSON *dist = cJSON_GetObjectItemCaseSensitive(p, "distribution");
    const cJSON *zones = cJSON_GetObjectItemCaseSensitive(p, "pax_zones");
    const cJSON *holds = cJSON_GetObjectItemCaseSensitive(p, "hold_cargo_kg");
    const cJSON *doors = cJSON_GetObjectItemCaseSensitive(p, "doors");
    double values[SL_MAX_PARTS];
    double sum = 0.0;
    int i;

    s->distribution = SL_DIST_EVEN;
    if (cJSON_IsString(dist)) {
        int found = 0;
        for (i = 0; i <= SL_DIST_MANUAL; i++) {
            if (strcmp(dist->valuestring, k_distribution_names[i]) == 0) {
                s->distribution = (sl_distribution)i;
                found = 1;
            }
        }
        if (!found) {
            snprintf(err, err_size, "'distribution' must be even, front, "
                                    "rear, random or manual");
            return -1;
        }
    } else if (dist != NULL && !cJSON_IsNull(dist)) {
        snprintf(err, err_size, "'distribution' must be a string");
        return -1;
    }
    if (zones != NULL && !cJSON_IsNull(zones)) {
        if (number_array(zones, "pax_zones", l->n_zones, 0, SL_MAX_PAX, 1,
                         values, err, err_size) != 0) {
            return -1;
        }
        for (i = 0; i < l->n_zones; i++) {
            s->zone_pax[i] = (int)values[i];
            sum += values[i];
        }
        if ((int)sum != s->pax) {
            snprintf(err, err_size, "'pax_zones' must add up to 'pax'");
            return -1;
        }
        s->distribution = SL_DIST_MANUAL;
    } else if (s->distribution == SL_DIST_MANUAL) {
        snprintf(err, err_size, "'manual' distribution needs 'pax_zones'");
        return -1;
    }
    if (holds != NULL && !cJSON_IsNull(holds)) {
        if (number_array(holds, "hold_cargo_kg", l->n_holds, 0,
                         SL_MAX_CARGO_KG, 0, values, err, err_size) != 0) {
            return -1;
        }
        sum = 0.0;
        for (i = 0; i < l->n_holds; i++) {
            s->hold_cargo_kg[i] = values[i];
            sum += values[i];
        }
        if (cJSON_GetObjectItemCaseSensitive(p, "cargo_kg") == NULL) {
            s->cargo_kg = sum;
        } else if (fabs(sum - s->cargo_kg) > 0.5) {
            snprintf(err, err_size,
                     "'hold_cargo_kg' must add up to 'cargo_kg'");
            return -1;
        }
        s->manual_holds = 1;
    }
    if (parse_door_rates(l, cJSON_GetObjectItemCaseSensitive(p, "door_rates"),
                         s, err, err_size)
        != 0) {
        return -1;
    }
    if (doors != NULL && !cJSON_IsNull(doors)) {
        const cJSON *it;
        if (!cJSON_IsArray(doors)) {
            snprintf(err, err_size, "'doors' must be an array of door names");
            return -1;
        }
        cJSON_ArrayForEach(it, doors) {
            int found = 0;
            for (i = 0; i < l->n_doors && cJSON_IsString(it); i++) {
                if (l->doors[i].type == SL_DOOR_PAX
                    && strcmp(l->doors[i].name, it->valuestring) == 0) {
                    s->door_mask |= 1u << i;
                    found = 1;
                }
            }
            if (!found) {
                snprintf(err, err_size, "'doors': unknown passenger door");
                return -1;
            }
        }
    }
    return 0;
}

static int parse_loadsheet(const sl_app *app, const cJSON *p,
                           sl_loadsheet *s, char *err, size_t err_size)
{
    const cJSON *bags = cJSON_GetObjectItemCaseSensitive(p, "bags");
    const cJSON *flight = cJSON_GetObjectItemCaseSensitive(p, "flight");
    const cJSON *fuel_obj = cJSON_GetObjectItemCaseSensitive(p, "fuel");
    const cJSON *limits = cJSON_GetObjectItemCaseSensitive(p, "limits");
    double max_pax = 0.0;
    double pax = -1.0;
    double fuel = -1.0;
    double bag_count = -1.0;

    memset(s, 0, sizeof(*s));
    s->pax_weight_kg = default_pax_weight(app);
    s->bag_weight_kg = default_bag_weight(app);
    snprintf(s->source, sizeof(s->source), "manual");

    if (opt_number(p, "pax", 0, SL_MAX_PAX, &pax, err, err_size) != 0
        || opt_number(p, "pax_weight_kg", 30, 200, &s->pax_weight_kg, err,
                      err_size) != 0
        || opt_number(p, "cargo_kg", 0, SL_MAX_CARGO_KG, &s->cargo_kg, err,
                      err_size) != 0
        || opt_number(p, "block_fuel_kg", 0, SL_MAX_FUEL_KG, &fuel, err,
                      err_size) != 0) {
        return -1;
    }
    if (pax < 0.0 || fuel < 0.0) {
        snprintf(err, err_size, "'pax' and 'block_fuel_kg' are required");
        return -1;
    }
    if (pax != floor(pax)) {
        snprintf(err, err_size, "'pax' must be a whole number");
        return -1;
    }
    if (bags != NULL && !cJSON_IsNull(bags)) {
        if (!cJSON_IsObject(bags)
            || opt_number(bags, "count", 0, SL_MAX_BAGS, &bag_count, err,
                          err_size) != 0
            || opt_number(bags, "weight_kg", 0, 100, &s->bag_weight_kg, err,
                          err_size) != 0) {
            if (err[0] == '\0') {
                snprintf(err, err_size, "'bags' must be an object");
            }
            return -1;
        }
        if (bag_count >= 0.0 && bag_count != floor(bag_count)) {
            snprintf(err, err_size, "'bags.count' must be a whole number");
            return -1;
        }
    }
    if ((fuel_obj != NULL && !cJSON_IsNull(fuel_obj)
         && (!cJSON_IsObject(fuel_obj)
             || opt_number(fuel_obj, "taxi_kg", 0, 20000, &s->taxi_fuel_kg,
                           err, err_size) != 0
             || opt_number(fuel_obj, "trip_kg", 0, SL_MAX_FUEL_KG,
                           &s->trip_fuel_kg, err, err_size) != 0))
        || (limits != NULL && !cJSON_IsNull(limits)
            && (!cJSON_IsObject(limits)
                || opt_number(limits, "mzfw_kg", 0, SL_MAX_WEIGHT_KG,
                              &s->mzfw_kg, err, err_size) != 0
                || opt_number(limits, "mtow_kg", 0, SL_MAX_WEIGHT_KG,
                              &s->mtow_kg, err, err_size) != 0
                || opt_number(limits, "mlw_kg", 0, SL_MAX_WEIGHT_KG,
                              &s->mlw_kg, err, err_size) != 0
                || opt_number(limits, "max_pax", 0, SL_MAX_PAX, &max_pax,
                              err, err_size) != 0))) {
        if (err[0] == '\0') {
            snprintf(err, err_size, "'fuel' and 'limits' must be objects");
        }
        return -1;
    }
    if (s->taxi_fuel_kg + s->trip_fuel_kg > fuel) {
        snprintf(err, err_size, "taxi + trip fuel is more than block fuel");
        return -1;
    }
    s->max_pax = (int)max_pax;
    s->pax = (int)pax;
    s->seed = (unsigned long long)time(NULL);
    {
        double seed = -1.0;
        if (opt_number(p, "seed", 0, 999999, &seed, err, err_size) != 0) {
            return -1;
        }
        if (seed != floor(seed)) {
            snprintf(err, err_size, "'seed' must be a whole number");
            return -1;
        }
        if (seed >= 0.0) {
            s->seed = (unsigned long long)seed;
            s->has_seed = 1;
        }
    }
    if (parse_distribution(app, p, s, err, err_size) != 0) {
        return -1;
    }
    s->bags = bag_count >= 0.0
                  ? (int)bag_count
                  : (int)floor(pax * app->cfg.bags_per_pax + 0.5);
    s->block_fuel_kg = fuel;
    opt_string(p, "source", s->source, sizeof(s->source));
    if (cJSON_IsObject(flight)) {
        opt_string(flight, "callsign", s->callsign, sizeof(s->callsign));
        opt_string(flight, "origin", s->origin, sizeof(s->origin));
        opt_string(flight, "destination", s->destination,
                   sizeof(s->destination));
    }
    return 0;
}

/* Copies an optional object if it is small enough. */
static int copy_info(const cJSON *p, const char *key, cJSON **out, char *err,
                     size_t err_size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(p, key);
    char *text;
    size_t len;

    *out = NULL;
    if (item == NULL || cJSON_IsNull(item)) {
        return 0;
    }
    if (!cJSON_IsObject(item)) {
        snprintf(err, err_size, "'%s' must be an object", key);
        return -1;
    }
    text = cJSON_PrintUnformatted(item);
    len = text != NULL ? strlen(text) : 0;
    cJSON_free(text);
    if (len > SL_MAX_INFO_JSON) {
        snprintf(err, err_size, "'%s' is too large", key);
        return -1;
    }
    *out = cJSON_Duplicate(item, 1);
    return 0;
}

/* Keeps the flight and plan info of a valid loadsheet. */
static int store_sheet_info(sl_app *app, const cJSON *p, char *err,
                            size_t err_size)
{
    cJSON *flight;
    cJSON *plan;

    if (copy_info(p, "flight", &flight, err, err_size) != 0) {
        return -1;
    }
    if (copy_info(p, "plan", &plan, err, err_size) != 0) {
        cJSON_Delete(flight);
        return -1;
    }
    cJSON_Delete(app->sheet_flight);
    cJSON_Delete(app->sheet_plan);
    app->sheet_flight = flight;
    app->sheet_plan = plan;
    return 0;
}

/* Returns the op mask, or -1 if invalid. */
static int parse_ops(const cJSON *p)
{
    const cJSON *ops = cJSON_GetObjectItemCaseSensitive(p, "ops");
    const cJSON *item;
    int mask = 0;

    if (ops == NULL || cJSON_IsNull(ops)
        || (cJSON_IsString(ops) && strcmp(ops->valuestring, "all") == 0)) {
        return SL_OPS_ALL;
    }
    if (!cJSON_IsArray(ops)) {
        return -1;
    }
    cJSON_ArrayForEach(item, ops)
    {
        int k;
        int found = 0;
        if (!cJSON_IsString(item)) {
            return -1;
        }
        for (k = 0; k < SL_OP_COUNT; k++) {
            if (strcmp(item->valuestring, sl_op_kind_name(k)) == 0) {
                mask |= SL_OP_BIT(k);
                found = 1;
            }
        }
        if (!found) {
            return -1;
        }
    }
    return mask != 0 ? mask : -1;
}

static const char *turn_error_text(const char *code)
{
    static const struct {
        const char *code;
        const char *text;
    } texts[] = {
        {"no_loadsheet", "No loadsheet set"},
        {"not_on_ground", "The aircraft is not on the ground"},
        {"aircraft_departed",
         "The aircraft has departed; this is possible after arrival"},
        {"busy_unloading", "Deboarding is in progress"},
        {"nothing_to_unload", "There is nothing to unload"},
        {"invalid_state", "Not possible in the current state"},
        {"limit_exceeded",
         "The planned load is above a weight limit (see warnings)"},
        {"aircraft_not_supported", "This aircraft cannot be loaded"},
        {"no_jetway",
         "No jetway control (X-Plane 12 or openSAM needed)"},
        {"pushback_unavailable",
         "Better Pushback is not available or its control is off"},
        {"pushback_active", "Not while the pushback truck is called"},
    };
    size_t i;

    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        if (strcmp(texts[i].code, code) == 0) {
            return texts[i].text;
        }
    }
    return code;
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
    send_msg(app, c->id, "options", sl_config_options_json(&app->cfg), NULL);
    send_msg(app, c->id, "aircraft", aircraft_payload(app), NULL);
    send_msg(app, c->id, "state", state_payload(app), NULL);
}

/* Adapter override for the current aircraft (Expert): auto, generic,
 * toliss. Sets the aircraft up again, so not while loading. */
static void handle_set_adapter(sl_app *app, int client_id,
                               const cJSON *req_id, const cJSON *payload)
{
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(payload, "adapter");
    sl_state st = app->turn.state;

    if (!cJSON_IsString(name)
        || (strcmp(name->valuestring, "auto") != 0
            && strcmp(name->valuestring, "generic") != 0
            && strcmp(name->valuestring, "toliss") != 0)) {
        send_error(app, client_id, req_id, "bad_value",
                   "'adapter' must be auto, generic or toliss");
        return;
    }
    if (st != SL_STATE_IDLE) {
        /* setting the aircraft up again resets the turnaround */
        send_error(app, client_id, req_id, "invalid_state",
                   "Only without a loadsheet (state IDLE)");
        return;
    }
    snprintf(app->adapter_override, sizeof(app->adapter_override), "%s",
             strcmp(name->valuestring, "auto") == 0 ? ""
                                                     : name->valuestring);
    SL_INFO("adapter override: %s", name->valuestring);
    send_ack(app, client_id, req_id, "set_adapter");
    app->keep_load = 1; /* another adapter, same load */
    sl_app_aircraft_changed(app);
}

static void handle_set_options(sl_app *app, int client_id,
                               const cJSON *req_id, const cJSON *payload)
{
    sl_config cfg = app->cfg;
    int bad = sl_config_apply(&cfg, payload);
    sl_turn_options topt;

    if (bad != 0) {
        send_error(app, client_id, req_id, "bad_value",
                   "Invalid option value (see smartLoad.log)");
        return;
    }
    /* Only loading options can be changed from the UI. */
    cfg.port = app->cfg.port;
    cfg.allow_lan = app->cfg.allow_lan;
    cfg.state_push_hz = app->cfg.state_push_hz;
    cfg.log_level = app->cfg.log_level;
    /* A client (possibly from the LAN) must never choose a program that
     * runs on this computer. */
    memcpy(cfg.ui_command, app->cfg.ui_command, sizeof(cfg.ui_command));
    app->cfg = cfg;
    turn_options(app, &topt);
    sl_turn_set_options(&app->turn, &topt);
    app->ground.opt = cfg.ground;
    if (app->cfg_path[0] != '\0') {
        sl_config_save(&app->cfg, app->cfg_path);
    }
    send_ack(app, client_id, req_id, "set_options");
    broadcast_msg(app, "options", sl_config_options_json(&app->cfg));
}

static const char *set_ground(sl_app *app, sl_ground_kind kind, int on)
{
    if (on && (!app->phase.on_ground
               || app->turn.state == SL_STATE_DEPARTED)) {
        return "not_on_ground";
    }
    if (kind == SL_GROUND_JETWAY && !app->ground.has_jetway) {
        return "no_jetway";
    }
    if (kind == SL_GROUND_CHOCKS && on
        && sl_pushback_running(&app->pushback)) {
        return "pushback_active";
    }
    sl_ground_set(&app->ground, kind, on);
    write_ground(app);
    return NULL;
}

static const char *ready_for_departure(sl_app *app)
{
    if (app->turn.state == SL_STATE_DEPARTED
        || app->turn.state == SL_STATE_UNLOADING) {
        return "invalid_state";
    }
    sl_ground_ready(&app->ground);
    return NULL;
}

/* Runs a command that needs a supported aircraft. */
static void handle_command(sl_app *app, int client_id, const cJSON *req_id,
                           const char *type, const cJSON *payload)
{
    const char *err = NULL;
    char text[160];

    text[0] = '\0';
    if (!app->adapter_ok) {
        send_error(app, client_id, req_id, "aircraft_not_supported",
                   "This aircraft cannot be loaded (see smartLoad.log)");
        return;
    }

    if (strcmp(type, "set_loadsheet") == 0) {
        sl_loadsheet sheet;
        if (parse_loadsheet(app, payload, &sheet, text, sizeof(text)) != 0
            || store_sheet_info(app, payload, text, sizeof(text)) != 0) {
            send_error(app, client_id, req_id, "bad_value", text);
            return;
        }
        err = sl_turn_set_loadsheet(&app->turn, &sheet);
    } else if (strcmp(type, "start") == 0) {
        int mask = parse_ops(payload);
        if (mask < 0) {
            send_error(app, client_id, req_id, "bad_value",
                       "'ops' must be \"all\" or a list of "
                       "\"pax\", \"cargo\", \"fuel\"");
            return;
        }
        err = sl_turn_start(&app->turn, mask, &app->phase);
    } else if (strcmp(type, "pause") == 0) {
        err = sl_turn_pause(&app->turn);
    } else if (strcmp(type, "resume") == 0) {
        err = sl_turn_resume(&app->turn);
    } else if (strcmp(type, "abort") == 0) {
        err = sl_turn_abort(&app->turn);
    } else if (strcmp(type, "deboard") == 0) {
        err = sl_turn_deboard(&app->turn, &app->phase);
    } else if (strcmp(type, "instant") == 0) {
        err = sl_turn_finish_now(&app->turn);
    } else if (strcmp(type, "ground") == 0) {
        const cJSON *chocks = cJSON_GetObjectItemCaseSensitive(payload,
                                                               "chocks");
        const cJSON *gpu = cJSON_GetObjectItemCaseSensitive(payload, "gpu");
        const cJSON *jetway = cJSON_GetObjectItemCaseSensitive(payload,
                                                               "jetway");
        if ((chocks == NULL && gpu == NULL && jetway == NULL)
            || (chocks != NULL && !cJSON_IsBool(chocks))
            || (gpu != NULL && !cJSON_IsBool(gpu))
            || (jetway != NULL && !cJSON_IsBool(jetway))) {
            send_error(app, client_id, req_id, "bad_value",
                       "'chocks', 'gpu' and/or 'jetway' must be true or "
                       "false");
            return;
        }
        if (chocks != NULL) {
            err = set_ground(app, SL_GROUND_CHOCKS, cJSON_IsTrue(chocks));
        }
        if (err == NULL && gpu != NULL) {
            err = set_ground(app, SL_GROUND_GPU, cJSON_IsTrue(gpu));
        }
        if (err == NULL && jetway != NULL) {
            err = set_ground(app, SL_GROUND_JETWAY, cJSON_IsTrue(jetway));
        }
    } else if (strcmp(type, "ready_for_departure") == 0) {
        err = ready_for_departure(app);
    } else if (strcmp(type, "pushback") == 0) {
        const cJSON *action = cJSON_GetObjectItemCaseSensitive(payload,
                                                               "action");
        const char *name = cJSON_IsString(action) ? action->valuestring
                                                  : "";
        int on = app->cfg.ground.pushback;

        if (strcmp(name, "request") == 0) {
            err = sl_pushback_request(&app->pushback, on);
        } else if (strcmp(name, "plan") == 0) {
            err = sl_pushback_plan(&app->pushback, on, app->phase.on_ground);
        } else if (strcmp(name, "cancel") == 0) {
            err = sl_pushback_cancel(&app->pushback, on);
        } else {
            send_error(app, client_id, req_id, "bad_value",
                       "'action' must be \"request\", \"plan\" or "
                       "\"cancel\"");
            return;
        }
    } else if (strcmp(type, "set_time_factor") == 0) {
        const cJSON *f = cJSON_GetObjectItemCaseSensitive(payload, "factor");
        int v = cJSON_IsNumber(f) ? f->valueint : -1;
        if (!cJSON_IsNumber(f) || f->valuedouble != v
            || (v != 0 && v != 1 && v != 2 && v != 5 && v != 10)) {
            send_error(app, client_id, req_id, "bad_value",
                       "'factor' must be 1, 2, 5, 10 or 0 (instant)");
            return;
        }
        sl_turn_set_time_factor(&app->turn, v);
    }

    if (err != NULL) {
        send_error(app, client_id, req_id, err, turn_error_text(err));
        return;
    }
    if (app->turn.engine.load_changed) {
        write_load(app);
    }
    send_ack(app, client_id, req_id, type);
    broadcast_state(app);
}

static const char *const k_command_types[] = {
    "set_loadsheet", "start", "pause", "resume", "abort", "deboard",
    "instant", "set_time_factor", "ground", "ready_for_departure",
    "pushback", NULL
};

static int in_list(const char *const *list, const char *type)
{
    int i;

    for (i = 0; list[i] != NULL; i++) {
        if (strcmp(type, list[i]) == 0) {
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
    } else if (strcmp(type->valuestring, "get_options") == 0) {
        send_msg(app, client_id, "options",
                 sl_config_options_json(&app->cfg), req_id);
    } else if (strcmp(type->valuestring, "set_options") == 0) {
        handle_set_options(app, client_id, req_id, payload);
    } else if (in_list(k_command_types, type->valuestring)) {
        handle_command(app, client_id, req_id, type->valuestring, payload);
    } else if (strcmp(type->valuestring, "set_adapter") == 0) {
        handle_set_adapter(app, client_id, req_id, payload);
    } else if (strcmp(type->valuestring, "probe") == 0) {
        cJSON *result = sl_app_probe(app);
        if (result != NULL) {
            send_msg(app, client_id, "probe_result", result, req_id);
        } else {
            send_error(app, client_id, req_id, "no_aircraft",
                       "No aircraft adapter");
        }
    } else if (strcmp(type->valuestring, "export_profile") == 0) {
        char path[SL_PROFILE_PATH_LEN];
        if (sl_app_export_profile(app, path, sizeof(path)) == 0) {
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "file", path);
            send_msg(app, client_id, "export_result", p, req_id);
        } else {
            send_error(app, client_id, req_id, "export_failed",
                       "Profile could not be written (see smartLoad.log)");
        }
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

sl_app *sl_app_create(const sl_config *cfg, const sl_sim_io *sim,
                      const char *cfg_path)
{
    sl_app *app = calloc(1, sizeof(*app));

    if (app == NULL) {
        return NULL;
    }
    app->cfg = *cfg;
    app->sim = *sim;
    sl_jetway_init(&app->jetway, &app->sim);
    sl_pushback_init(&app->pushback, &app->sim, on_event, app);
    if (cfg_path != NULL) {
        const char *slash = strrchr(cfg_path, '/');
        snprintf(app->cfg_path, sizeof(app->cfg_path), "%s", cfg_path);
        if (slash == NULL) {
            slash = strrchr(cfg_path, '\\');
        }
        if (slash != NULL) {
            /* Shipped profiles live next to smartLoad.json. */
            snprintf(app->plugin_dir, sizeof(app->plugin_dir), "%.*s",
                     (int)(slash - cfg_path), cfg_path);
            snprintf(app->profiles_dir, sizeof(app->profiles_dir),
                     "%s/profiles", app->plugin_dir);
        }
    }
    setup_aircraft(app);
    try_start_server(app);
    return app;
}

void sl_app_destroy(sl_app *app)
{
    cJSON *bye;

    if (app == NULL) {
        return;
    }
    if (app->net != NULL) {
        /* Lets the control window close itself if the user wants that. */
        bye = cJSON_CreateObject();
        cJSON_AddStringToObject(bye, "reason", "stopping");
        broadcast_msg(app, "bye", bye);
        sl_net_flush(app->net);
    }
    sl_net_destroy(app->net);
    cJSON_Delete(app->sheet_flight);
    cJSON_Delete(app->sheet_plan);
    free(app);
}

/* Ground crew time: scaled like loading; < 0 = instant. */
static double ground_dt(const sl_app *app, double dt, int paused)
{
    if (paused && !app->cfg.turn.continue_when_paused) {
        return 0.0;
    }
    if (app->turn.time_factor == 0) {
        return -1.0;
    }
    return dt * app->turn.time_factor;
}

static int pax_boarded_closed(const sl_app *app);
static int jetway_moving(const sl_app *app);

static void update_ground(sl_app *app, double dt, int paused)
{
    const sl_engine *e = &app->turn.engine;
    sl_ground_inputs in;
    int result;

    sync_chocks(app, dt);
    sync_jetway(app, paused ? 0.0 : dt);
    app->ext_pwr = app->adapter->ext_pwr_switch(app->adapter);
    memset(&in, 0, sizeof(in));
    in.state = app->turn.state;
    in.phase = app->phase;
    in.ext_pwr = app->ext_pwr;
    in.has_payload =
        sl_load_payload(&e->current, &e->layout, 1.0, 1.0) > 0.0;
    in.jetway_moving = jetway_moving(app);
    in.pax_doors_closed = pax_boarded_closed(app);
    result = sl_ground_step(&app->ground, ground_dt(app, dt, paused), &in);
    if (result & SL_GROUND_DEBOARD_NOW) {
        const char *err = sl_turn_deboard(&app->turn, &app->phase);
        if (err != NULL) {
            SL_WARN("automatic deboarding not possible: %s", err);
        }
    }
    if ((result & SL_GROUND_RELEASE_BRAKE)
        && (app->adapter->release_parking_brake == NULL
            || app->adapter->release_parking_brake(app->adapter) != 0)) {
        SL_WARN("cannot release the parking brake in this aircraft");
    }
    write_ground(app);
}

/* Load changes by the ISCS, the W&B dialog etc. (docs/SPEC.md, 7.7). */
static void check_external(sl_app *app)
{
    sl_engine *e = &app->turn.engine;
    sl_op_status fuel = e->ops[SL_OP_FUEL].status;
    sl_load load;
    double before;
    double after;

    if (app->adapter->external_change == NULL
        || !app->adapter->external_change(
            app->adapter, &app->layout, &e->current, e->pax_weight_kg,
            e->bag_weight_kg, fuel == SL_OP_SETUP || fuel == SL_OP_RUNNING,
            &load)) {
        return;
    }
    before = sl_load_payload(&e->current, &app->layout, e->pax_weight_kg,
                             e->bag_weight_kg)
             + sl_load_fuel(&e->current, &app->layout);
    after = sl_load_payload(&load, &app->layout, e->pax_weight_kg,
                            e->bag_weight_kg)
            + sl_load_fuel(&load, &app->layout);
    if (fabs(after - before) < 1.0
        && sl_load_pax(&load, &app->layout)
               == sl_load_pax(&e->current, &app->layout)) {
        /* Same load, only shown differently (e.g. ISCS "apply" of values
         * already taken over): nothing to report. */
        e->current = load;
        return;
    }
    sl_turn_external_change(&app->turn, &load, after - before);
}

/* ---- doors (docs/SPEC.md, 7.9) ------------------------------------------ */

static int doors_controlled(const sl_app *app)
{
    return app->layout.n_doors > 0 && app->adapter->set_door != NULL;
}

/* Pax doors to use: the loadsheet's choice, else the default doors, else
 * the first pax door. */
static unsigned pax_doors_used(const sl_app *app)
{
    const sl_layout *l = &app->layout;
    unsigned mask = 0;
    int i;

    if (app->turn.has_sheet && app->turn.sheet.door_mask != 0) {
        return app->turn.sheet.door_mask;
    }
    for (i = 0; i < l->n_doors; i++) {
        if (l->doors[i].type == SL_DOOR_PAX && l->doors[i].default_used) {
            mask |= 1u << i;
        }
    }
    for (i = 0; i < l->n_doors && mask == 0; i++) {
        if (l->doors[i].type == SL_DOOR_PAX) {
            mask = 1u << i;
        }
    }
    return mask;
}

static int op_pending(const sl_op *op)
{
    return op->direction != 0
           && (op->status == SL_OP_WAITING || op->status == SL_OP_SETUP
               || op->status == SL_OP_RUNNING);
}

/* Boarding complete and all pax doors closed: the jetway may leave. */
static int pax_boarded_closed(const sl_app *app)
{
    const sl_layout *l = &app->layout;
    int i;

    if (op_pending(&app->turn.engine.ops[SL_OP_PAX])) {
        return 0;
    }
    if (!doors_controlled(app)) {
        return 1; /* door state unknown: boarding done is enough */
    }
    for (i = 0; i < l->n_doors; i++) {
        double ratio;
        if (l->doors[i].type != SL_DOOR_PAX) {
            continue;
        }
        ratio = app->adapter->door_open != NULL
                    ? app->adapter->door_open(app->adapter, &l->doors[i])
                    : -1.0;
        if (app->doors.want[i] || ratio > DOOR_CLOSED_RATIO) {
            return 0;
        }
    }
    return 1;
}

/* Passengers do not cross a moving jetway (instant: no waiting). */
static int jetway_moving(const sl_app *app)
{
    return app->turn.time_factor != 0
           && sl_jetway_status_get(&app->jetway) == SL_JW_MOVING;
}

/* Cargo doors of the holds whose load changes (all if one has none). */
static unsigned cargo_doors_needed(const sl_app *app)
{
    const sl_engine *e = &app->turn.engine;
    const sl_layout *l = &app->layout;
    unsigned mask = 0;
    int all = 0;
    int i;

    for (i = 0; i < l->n_holds; i++) {
        if (e->current.bags[i] == e->target.bags[i]
            && fabs(e->current.cargo_kg[i] - e->target.cargo_kg[i]) < 0.5) {
            continue;
        }
        if (l->holds[i].door > 0) {
            mask |= 1u << (l->holds[i].door - 1);
        } else {
            all = 1;
        }
    }
    for (i = 0; i < l->n_doors && all; i++) {
        if (l->doors[i].type == SL_DOOR_CARGO) {
            mask |= 1u << i;
        }
    }
    return mask;
}

static unsigned doors_needed(const sl_app *app)
{
    const sl_engine *e = &app->turn.engine;
    unsigned mask = 0;

    if (op_pending(&e->ops[SL_OP_PAX])) {
        mask |= pax_doors_used(app);
    }
    if (op_pending(&e->ops[SL_OP_CARGO])) {
        mask |= cargo_doors_needed(app);
    }
    return mask;
}

static void write_doors(sl_app *app, unsigned changed)
{
    int i;

    for (i = 0; i < app->layout.n_doors; i++) {
        if (changed & (1u << i)) {
            app->adapter->set_door(app->adapter, &app->layout.doors[i],
                                   app->doors.want[i]);
        }
    }
}

/* Open doors among mask: speed factor (pax doors) and "all closed". */
static double open_doors(sl_app *app, unsigned mask, int unloading,
                         int *all_closed)
{
    const sl_engine_options *o = &app->turn.engine.opt;
    double mean = unloading ? 0.5 * (o->deboard_rate_min + o->deboard_rate_max)
                            : 0.5 * (o->board_rate_min + o->board_rate_max);
    double factor = 0.0;
    int i;

    *all_closed = mask != 0;
    for (i = 0; i < app->layout.n_doors; i++) {
        const sl_door *d = &app->layout.doors[i];
        double rate = unloading ? d->deboard_rate : d->board_rate;
        double ratio;
        if (app->turn.has_sheet && app->turn.sheet.door_rate[i] > 0.0) {
            /* per-flight boarding rate; deboarding in the same ratio */
            rate = app->turn.sheet.door_rate[i];
            if (unloading) {
                rate *= (o->deboard_rate_min + o->deboard_rate_max)
                        / (o->board_rate_min + o->board_rate_max);
            }
        }
        if (!(mask & (1u << i))) {
            continue;
        }
        ratio = app->adapter->door_open != NULL
                    ? app->adapter->door_open(app->adapter, d)
                    : -1.0;
        /* Unknown counts as open: no gating without a door state. */
        if (ratio < 0.0 || ratio >= DOOR_OPEN_RATIO) {
            *all_closed = 0;
            factor += rate > 0.0 && mean > 0.0 ? rate / mean : 1.0;
        }
    }
    return factor;
}

/* Door state for the engine, before the loading step. */
static void read_doors(sl_app *app)
{
    const sl_engine *e = &app->turn.engine;
    sl_engine_inputs in;

    memset(&in, 0, sizeof(in));
    in.pax_wait_jetway = jetway_moving(app);
    if (app->layout.n_doors > 0) {
        in.pax_door_factor =
            open_doors(app, pax_doors_used(app),
                       e->ops[SL_OP_PAX].direction < 0,
                       &in.pax_doors_closed);
        open_doors(app, cargo_doors_needed(app), 0, &in.cargo_doors_closed);
        if (!doors_controlled(app)) {
            in.pax_doors_closed = 0;
            in.cargo_doors_closed = 0;
        }
    }
    sl_turn_set_doors(&app->turn, &in);
}

/* Doors to open or close after the loading step. */
static void update_doors(sl_app *app, double dt, int paused)
{
    unsigned changed;

    if (!doors_controlled(app)) {
        return;
    }
    if (app->turn.state == SL_STATE_DEPARTED) {
        changed = sl_doors_close_all(&app->doors, &app->layout);
    } else {
        unsigned needed = doors_needed(app);
        if (jetway_moving(app)) {
            /* The cabin crew opens a pax door once the jetway is docked
             * (a door already open stays open). */
            unsigned hold = pax_doors_used(app);
            int i;
            for (i = 0; i < app->layout.n_doors; i++) {
                if (app->doors.want[i]) {
                    hold &= ~(1u << i);
                }
            }
            needed &= ~hold;
        }
        changed = sl_doors_step(&app->doors, &app->layout, needed,
                                ground_dt(app, dt, paused));
    }
    write_doors(app, changed);
}

/* Conditions for calling the pushback truck (docs/SPEC.md, 8.8.4). */
static unsigned pushback_missing(const sl_app *app)
{
    const sl_ground *g = &app->ground;
    const sl_ground_item *chocks = &g->items[SL_GROUND_CHOCKS];
    const sl_ground_item *gpu = &g->items[SL_GROUND_GPU];
    const sl_ground_item *jw = &g->items[SL_GROUND_JETWAY];
    sl_jetway_status jws = sl_jetway_status_get(&app->jetway);
    unsigned missing = 0;

    if (app->turn.state != SL_STATE_LOADED) {
        missing |= SL_PB_WAIT_LOADING;
    }
    if (chocks->on || chocks->pending >= 0) {
        missing |= SL_PB_WAIT_CHOCKS;
    }
    if (gpu->on || gpu->pending >= 0) {
        missing |= SL_PB_WAIT_GPU;
    }
    /* Driving up and connecting are one step in Better Pushback, so the
     * truck waits until the jetway has started to retract; no jetway at
     * the stand or no jetway control: nothing to wait for. */
    if (g->has_jetway && jws != SL_JW_NONE && jws != SL_JW_UNKNOWN
        && (jw->on || jw->pending == 1 || jws == SL_JW_DOCKED)) {
        missing |= SL_PB_WAIT_JETWAY;
    }
    if (!app->phase.on_ground
        || app->phase.groundspeed_ms >= PUSHBACK_STOPPED_MS) {
        missing |= SL_PB_WAIT_STOPPED;
    }
    if (!app->phase.parking_brake) {
        missing |= SL_PB_WAIT_BRAKE;
    }
    return missing;
}

static void update_pushback(sl_app *app, double dt)
{
    sl_pb_inputs in;

    memset(&in, 0, sizeof(in));
    in.enabled = app->cfg.ground.pushback;
    in.open_planner = app->cfg.ground.pushback_planner;
    in.missing = pushback_missing(app);
    in.parking_brake = app->phase.parking_brake;
    in.on_ground = app->phase.on_ground;
    in.engines_running = app->phase.engines_running;
    in.arrived = app->turn.state == SL_STATE_ARRIVED
                 && app->pushback_state != SL_STATE_ARRIVED;
    app->pushback_state = app->turn.state;
    sl_pushback_update(&app->pushback, dt, &in);
}

static void update_sim(sl_app *app, double dt)
{
    double fuel[SL_MAX_TANKS] = {0};
    double payload;
    int paused;

    if (!app->adapter_ok) {
        return;
    }
    paused = app->sim.is_paused != NULL ? app->sim.is_paused(app->sim.ctx)
                                        : 0;
    app->adapter->read_phase(app->adapter, &app->phase);
    app->adapter->read_load(app->adapter, &app->layout, fuel, &payload);
    sl_turn_sync_fuel(&app->turn, fuel);
    check_external(app);
    read_doors(app);
    app->turn.hold_arrival = sl_pushback_holds_arrival(&app->pushback);
    app->ground.no_chocks = sl_pushback_running(&app->pushback);
    sl_turn_tick(&app->turn, dt, &app->phase, paused);
    update_ground(app, dt, paused);
    update_pushback(app, paused ? 0.0 : dt);
    update_doors(app, dt, paused);
    if (app->turn.engine.load_changed) {
        write_load(app);
    }
    if (app->adapter->update != NULL) {
        app->adapter->update(app->adapter, dt);
    }
}

void sl_app_tick(sl_app *app, double dt)
{
    if (app->setup_in > 0.0) {
        /* The first tick after loading can include the loading time. */
        app->setup_in -= dt < SL_APP_SETTLE_S / 10.0 ? dt
                                                    : SL_APP_SETTLE_S / 10.0;
        if (app->setup_in <= 0.0) {
            app->setup_in = 0.0;
            sl_app_aircraft_changed(app);
        }
    } else {
        update_sim(app, dt);
    }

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
        broadcast_state(app);
    }

    /* Flush what was queued in this tick right away. */
    sl_net_poll(app->net);
}

void sl_app_aircraft_changed(sl_app *app)
{
    app->setup_in = 0.0;
    setup_aircraft(app);
    broadcast_msg(app, "aircraft", aircraft_payload(app));
    broadcast_state(app);
}

cJSON *sl_app_probe(sl_app *app)
{
    return app->adapter != NULL ? sl_probe_run(app->adapter, &app->sim)
                                : NULL;
}

int sl_app_export_profile(sl_app *app, char *path_out, size_t size)
{
    char dir[1100];

    if (app->plugin_dir[0] == '\0' || app->adapter == NULL) {
        SL_ERROR("export: no plugin folder or aircraft");
        return -1;
    }
    /* Not in profiles/: an export is a draft, not used until moved. */
    snprintf(dir, sizeof(dir), "%s/exports", app->plugin_dir);
    return sl_profile_export(&app->aircraft, &app->layout,
                             app->adapter->name, dir, path_out, size);
}

void sl_app_aircraft_loaded(sl_app *app, int new_aircraft)
{
    if (new_aircraft) {
        app->adapter_override[0] = '\0'; /* for this aircraft only */
    }
    sl_jetway_reset(&app->jetway); /* new flight: jetways retracted */
    app->setup_in = SL_APP_SETTLE_S;
}

/* ---- X-Plane commands and datarefs ------------------------------------- */

static const struct {
    const char *name;
    const char *description;
} k_commands[SL_CMD_COUNT] = {
    {"smartLoad/start", "Start loading"},
    {"smartLoad/pause_toggle", "Pause / resume loading"},
    {"smartLoad/deboard", "Deboard"},
    {"smartLoad/instant", "Finish loading now"},
    {"smartLoad/chocks_toggle", "Place / remove chocks"},
    {"smartLoad/gpu_toggle", "Connect / disconnect GPU"},
    {"smartLoad/jetway_toggle", "Dock / undock jetway"},
    {"smartLoad/ready_for_departure", "Ready for departure"},
    {"smartLoad/pushback_request", "Request pushback (Better Pushback)"},
    {"smartLoad/pushback_plan", "Plan pushback route (Better Pushback)"},
    {"smartLoad/pushback_cancel", "Cancel pushback"},
};

const char *sl_command_name(sl_command cmd)
{
    return cmd < SL_CMD_COUNT ? k_commands[cmd].name : "";
}

const char *sl_command_description(sl_command cmd)
{
    return cmd < SL_CMD_COUNT ? k_commands[cmd].description : "";
}

void sl_app_run_command(sl_app *app, sl_command cmd)
{
    const sl_ground *g = &app->ground;
    const char *err = NULL;

    if (cmd >= SL_CMD_COUNT) {
        return;
    }
    if (!app->adapter_ok) {
        err = "aircraft_not_supported";
    } else {
        switch (cmd) {
        case SL_CMD_START:
            err = sl_turn_start(&app->turn, SL_OPS_ALL, &app->phase);
            break;
        case SL_CMD_PAUSE_TOGGLE:
            err = sl_turn_paused(&app->turn) ? sl_turn_resume(&app->turn)
                                             : sl_turn_pause(&app->turn);
            break;
        case SL_CMD_DEBOARD:
            err = sl_turn_deboard(&app->turn, &app->phase);
            break;
        case SL_CMD_INSTANT:
            err = sl_turn_finish_now(&app->turn);
            break;
        case SL_CMD_CHOCKS_TOGGLE:
            err = set_ground(app, SL_GROUND_CHOCKS,
                             !g->items[SL_GROUND_CHOCKS].on);
            break;
        case SL_CMD_GPU_TOGGLE:
            err = set_ground(app, SL_GROUND_GPU, !g->items[SL_GROUND_GPU].on);
            break;
        case SL_CMD_JETWAY_TOGGLE:
            err = set_ground(app, SL_GROUND_JETWAY,
                             !g->items[SL_GROUND_JETWAY].on);
            break;
        case SL_CMD_READY:
            err = ready_for_departure(app);
            break;
        case SL_CMD_PUSHBACK_REQUEST:
            err = sl_pushback_request(&app->pushback,
                                      app->cfg.ground.pushback);
            break;
        case SL_CMD_PUSHBACK_PLAN:
            err = sl_pushback_plan(&app->pushback, app->cfg.ground.pushback,
                                   app->phase.on_ground);
            break;
        case SL_CMD_PUSHBACK_CANCEL:
            err = sl_pushback_cancel(&app->pushback,
                                     app->cfg.ground.pushback);
            break;
        default:
            break;
        }
    }
    if (err != NULL) {
        char text[256];
        snprintf(text, sizeof(text), "%s: %s", k_commands[cmd].description,
                 turn_error_text(err));
        SL_WARN("command %s: %s", k_commands[cmd].name, err);
        on_event(app, SL_LOG_WARN, "COMMAND_FAILED", text);
        return;
    }
    if (app->turn.engine.load_changed) {
        write_load(app);
    }
    broadcast_state(app);
}

void sl_app_status(const sl_app *app, sl_status *out)
{
    const sl_engine *e = &app->turn.engine;
    const sl_layout *l = &e->layout;
    double sum = 0.0;
    int n = 0;
    int k;

    memset(out, 0, sizeof(*out));
    out->state = (int)app->turn.state;
    out->pax_on_board = sl_load_pax(&e->current, l);
    out->pax_target = sl_load_pax(&e->target, l);
    out->cargo_kg = (float)(sl_load_cargo(&e->current, l)
                            + sl_load_bags(&e->current, l)
                                  * e->bag_weight_kg);
    out->fuel_target_kg = (float)sl_load_fuel(&e->target, l);
    for (k = 0; k < SL_OP_COUNT; k++) {
        if (e->ops[k].status != SL_OP_IDLE) {
            sum += sl_engine_progress(e, (sl_op_kind)k);
            n++;
        }
    }
    if (n > 0) {
        out->progress = (float)(sum / n);
    } else {
        out->progress = app->turn.state == SL_STATE_LOADED ? 1.0f : 0.0f;
    }
    out->chocks = app->ground.items[SL_GROUND_CHOCKS].on;
    out->gpu = app->ground.items[SL_GROUND_GPU].on;
    out->jetway = app->ground.items[SL_GROUND_JETWAY].on;
}

uint16_t sl_app_port(const sl_app *app)
{
    return app->net != NULL ? sl_net_port(app->net) : 0;
}

int sl_app_client_count(const sl_app *app)
{
    return app != NULL ? sl_net_client_count(app->net) : 0;
}

const sl_config *sl_app_config(const sl_app *app)
{
    return &app->cfg;
}
