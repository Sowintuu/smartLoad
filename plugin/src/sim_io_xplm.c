/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sim_io_xplm.h"

#include "log.h"

#include "XPLMDataAccess.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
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

static sl_dataref xp_find(void *ctx, const char *name)
{
    XPLMDataRef ref = XPLMFindDataRef(name);

    (void)ctx;
    /* Datarefs of an aircraft flown earlier stay findable but orphaned. */
    return ref != NULL && XPLMIsDataRefGood(ref) ? ref : NULL;
}

static int xp_get_i(void *ctx, sl_dataref ref)
{
    (void)ctx;
    return ref != NULL ? XPLMGetDatai(ref) : 0;
}

static float xp_get_f(void *ctx, sl_dataref ref)
{
    (void)ctx;
    return ref != NULL ? XPLMGetDataf(ref) : 0.0f;
}

static void xp_set_i(void *ctx, sl_dataref ref, int value)
{
    (void)ctx;
    if (ref != NULL) {
        XPLMSetDatai(ref, value);
    }
}

static void xp_set_f(void *ctx, sl_dataref ref, float value)
{
    (void)ctx;
    if (ref != NULL) {
        XPLMSetDataf(ref, value);
    }
}

static int xp_get_vf(void *ctx, sl_dataref ref, float *out, int offset,
                     int count)
{
    (void)ctx;
    return ref != NULL ? XPLMGetDatavf(ref, out, offset, count) : 0;
}

static int xp_get_vi(void *ctx, sl_dataref ref, int *out, int offset,
                     int count)
{
    (void)ctx;
    return ref != NULL ? XPLMGetDatavi(ref, out, offset, count) : 0;
}

static void xp_set_vf(void *ctx, sl_dataref ref, const float *values,
                      int offset, int count)
{
    (void)ctx;
    if (ref != NULL) {
        /* The SDK takes a non-const pointer but does not modify it. */
        XPLMSetDatavf(ref, (float *)values, offset, count);
    }
}

static int xp_dataref_info(void *ctx, sl_dataref ref, int *writable)
{
    (void)ctx;
    *writable = ref != NULL && XPLMCanWriteDataRef(ref);
    return ref != NULL ? (int)XPLMGetDataRefTypes(ref) : 0;
}

static void xp_set_vi(void *ctx, sl_dataref ref, const int *values,
                      int offset, int count)
{
    (void)ctx;
    if (ref != NULL) {
        /* The SDK takes a non-const pointer but does not modify it. */
        XPLMSetDatavi(ref, (int *)values, offset, count);
    }
}

static sl_simcmd xp_find_command(void *ctx, const char *name)
{
    (void)ctx;
    return XPLMFindCommand(name);
}

static void xp_command_once(void *ctx, sl_simcmd cmd)
{
    (void)ctx;
    if (cmd != NULL) {
        XPLMCommandOnce(cmd);
    }
}

static int xp_plugin_enabled(void *ctx, const char *signature)
{
    XPLMPluginID id = XPLMFindPluginBySignature(signature);

    (void)ctx;
    return id != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(id);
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
    io.find = xp_find;
    io.get_i = xp_get_i;
    io.get_f = xp_get_f;
    io.set_i = xp_set_i;
    io.set_f = xp_set_f;
    io.get_vf = xp_get_vf;
    io.get_vi = xp_get_vi;
    io.set_vf = xp_set_vf;
    io.set_vi = xp_set_vi;
    io.dataref_info = xp_dataref_info;
    io.find_command = xp_find_command;
    io.command_once = xp_command_once;
    io.plugin_enabled = xp_plugin_enabled;
    return io;
}
