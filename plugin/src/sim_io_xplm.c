/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sim_io_xplm.h"

#include "log.h"

#include "XPLMDataAccess.h"
#include "XPLMPlanes.h"
#include "XPLMUtilities.h"

#include <stdio.h>
#include <string.h>

typedef struct sl_sim_xplm {
    XPLMDataRef running_time;
    XPLMDataRef paused;
    XPLMDataRef acf_icao;
    XPLMDataRef acf_author;
    XPLMDataRef acf_descrip;
} sl_sim_xplm;

static sl_sim_xplm g_xp;

static XPLMDataRef find(const char *name)
{
    XPLMDataRef ref = XPLMFindDataRef(name);

    if (ref == NULL) {
        SL_WARN("sim: dataref %s not found", name);
    }
    return ref;
}

static double xp_sim_time(void *ctx)
{
    sl_sim_xplm *xp = ctx;

    return xp->running_time != NULL ? XPLMGetDataf(xp->running_time) : 0.0;
}

static int xp_is_paused(void *ctx)
{
    sl_sim_xplm *xp = ctx;

    return xp->paused != NULL ? XPLMGetDatai(xp->paused) != 0 : 0;
}

/* Reads a byte-array dataref as a NUL-terminated string. */
static void read_string(XPLMDataRef ref, char *out, size_t size)
{
    int n = 0;

    out[0] = '\0';
    if (ref != NULL) {
        n = XPLMGetDatab(ref, out, 0, (int)size - 1);
    }
    if (n < 0) {
        n = 0;
    }
    out[n] = '\0';
}

static void xp_aircraft_info(void *ctx, sl_aircraft_info *out)
{
    sl_sim_xplm *xp = ctx;

    memset(out, 0, sizeof(*out));
    read_string(xp->acf_icao, out->icao, sizeof(out->icao));
    read_string(xp->acf_author, out->author, sizeof(out->author));
    read_string(xp->acf_descrip, out->description, sizeof(out->description));
    /* XPLMGetNthAircraftModel needs buffers of at least 256 / 512 bytes. */
    XPLMGetNthAircraftModel(0, out->acf_file, out->acf_path);
}

static void xp_versions(void *ctx, sl_sim_versions *out)
{
    XPLMHostApplicationID host;

    (void)ctx;
    XPLMGetVersions(&out->xplane, &out->xplm, &host);
}

sl_sim_io sl_sim_xplm_init(void)
{
    sl_sim_io io;

    g_xp.running_time = find("sim/time/total_running_time_sec");
    g_xp.paused = find("sim/time/paused");
    g_xp.acf_icao = find("sim/aircraft/view/acf_ICAO");
    g_xp.acf_author = find("sim/aircraft/view/acf_author");
    g_xp.acf_descrip = find("sim/aircraft/view/acf_descrip");

    io.ctx = &g_xp;
    io.sim_time = xp_sim_time;
    io.is_paused = xp_is_paused;
    io.aircraft_info = xp_aircraft_info;
    io.versions = xp_versions;
    return io;
}
