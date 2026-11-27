/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "jetway.h"

#include "log.h"

#include <string.h>

/* openSAM's opensam/jetway/status values. */
#define OSAM_MOVING (-1) /* in transit or cannot dock */
#define OSAM_NONE 0
#define OSAM_AVAILABLE 1
#define OSAM_DOCKED 2

void sl_jetway_init(sl_jetway *jw, const sl_sim_io *sim)
{
    memset(jw, 0, sizeof(*jw));
    jw->sim = sim;
    jw->busy_s = -1.0;
    sl_jetway_detect(jw);
}

void sl_jetway_detect(sl_jetway *jw)
{
    const sl_sim_io *sim = jw->sim;
    sl_jetway_provider before = jw->provider;

    jw->provider = SL_JETWAY_NO_CONTROL;
    if (sim == NULL || sim->find_command == NULL || sim->find == NULL) {
        return;
    }
    jw->cmd_dock = sim->find_command(sim->ctx, "openSAM/dock_jwy");
    jw->cmd_undock = sim->find_command(sim->ctx, "openSAM/undock_jwy");
    jw->status_ref = sim->find(sim->ctx, "opensam/jetway/status");
    jw->cmd_toggle = sim->find_command(sim->ctx, "sim/ground_ops/jetway");
    if (jw->cmd_dock != NULL && jw->cmd_undock != NULL
        && jw->status_ref != NULL) {
        /* openSAM operates SAM and X-Plane jetways and reports them. */
        jw->provider = SL_JETWAY_OPENSAM;
    } else if (jw->cmd_toggle != NULL) {
        jw->provider = SL_JETWAY_NATIVE;
    }
    if (jw->provider != before) {
        SL_INFO("jetway: %s", sl_jetway_provider_name(jw->provider));
        jw->busy_s = -1.0;
    }
}

void sl_jetway_reset(sl_jetway *jw)
{
    jw->want = 0;
    jw->busy_s = -1.0;
}

static int osam_status(const sl_jetway *jw)
{
    return jw->sim->get_i(jw->sim->ctx, jw->status_ref);
}

/* openSAM status reached for the request "on". */
static int osam_reached(int status, int on)
{
    return on ? status == OSAM_DOCKED
              : status == OSAM_AVAILABLE || status == OSAM_NONE;
}

void sl_jetway_set(sl_jetway *jw, int on)
{
    on = on != 0;
    switch (jw->provider) {
    case SL_JETWAY_NATIVE:
        /* A toggle: only send it when smartLoad's own state changes. */
        if (on != jw->want) {
            jw->sim->command_once(jw->sim->ctx, jw->cmd_toggle);
            jw->want = on;
            jw->busy_s = SL_JETWAY_NATIVE_MOVE_S;
        }
        break;
    case SL_JETWAY_OPENSAM:
        if (on == jw->want && (jw->busy_s >= 0.0
                               || osam_reached(osam_status(jw), on))) {
            break;
        }
        jw->want = on;
        if (osam_reached(osam_status(jw), on)) {
            /* already there (e.g. docked from openSAM's menu) */
            jw->busy_s = -1.0;
            break;
        }
        jw->sim->command_once(jw->sim->ctx,
                              on ? jw->cmd_dock : jw->cmd_undock);
        jw->busy_s = 0.0;
        break;
    default:
        break;
    }
}

int sl_jetway_update(sl_jetway *jw, double dt)
{
    int status;

    if (jw->busy_s < 0.0) {
        return 0;
    }
    if (jw->provider == SL_JETWAY_NATIVE) {
        jw->busy_s -= dt;
        if (jw->busy_s <= 0.0) {
            jw->busy_s = -1.0;
        }
        return 0;
    }
    if (jw->provider != SL_JETWAY_OPENSAM) {
        jw->busy_s = -1.0;
        return 0;
    }
    jw->busy_s += dt;
    status = osam_status(jw);
    if (osam_reached(status, jw->want)) {
        jw->busy_s = -1.0;
        return 0;
    }
    if (!jw->want) {
        if (jw->busy_s > SL_JETWAY_TIMEOUT_S) {
            jw->busy_s = -1.0;
            SL_WARN("jetway: openSAM did not report it retracted");
        }
        return 0;
    }
    if (status == OSAM_NONE && jw->busy_s > SL_JETWAY_NO_JETWAY_S) {
        jw->busy_s = -1.0;
        jw->want = 0;
        return SL_JETWAY_NO_JETWAY;
    }
    if (jw->busy_s > SL_JETWAY_TIMEOUT_S) {
        jw->busy_s = -1.0;
        jw->want = 0;
        jw->sim->command_once(jw->sim->ctx, jw->cmd_undock);
        return SL_JETWAY_FAILED;
    }
    return 0;
}

sl_jetway_status sl_jetway_status_get(const sl_jetway *jw)
{
    switch (jw->provider) {
    case SL_JETWAY_NATIVE:
        if (jw->busy_s >= 0.0) {
            return SL_JW_MOVING;
        }
        return jw->want ? SL_JW_DOCKED : SL_JW_RETRACTED;
    case SL_JETWAY_OPENSAM:
        switch (osam_status(jw)) {
        case OSAM_DOCKED:
            return SL_JW_DOCKED;
        case OSAM_AVAILABLE:
            return SL_JW_RETRACTED;
        case OSAM_MOVING:
            return SL_JW_MOVING;
        default:
            return SL_JW_NONE;
        }
    default:
        return SL_JW_UNKNOWN;
    }
}

int sl_jetway_external(const sl_jetway *jw)
{
    if (jw->provider != SL_JETWAY_OPENSAM || jw->busy_s >= 0.0) {
        return -1;
    }
    switch (osam_status(jw)) {
    case OSAM_DOCKED:
        return 1;
    case OSAM_AVAILABLE:
    case OSAM_NONE:
        return 0;
    default:
        return -1;
    }
}

const char *sl_jetway_provider_name(sl_jetway_provider provider)
{
    switch (provider) {
    case SL_JETWAY_NATIVE:
        return "native";
    case SL_JETWAY_OPENSAM:
        return "opensam";
    default:
        return "none";
    }
}

const char *sl_jetway_status_name(sl_jetway_status status)
{
    static const char *const names[] = {"unknown", "none", "retracted",
                                        "moving", "docked"};

    return status <= SL_JW_DOCKED ? names[status] : "unknown";
}
