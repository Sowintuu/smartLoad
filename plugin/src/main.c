/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * X-Plane plugin entry points.
 */
#include "app.h"
#include "config.h"
#include "log.h"
#include "sim_io_xplm.h"

#include "XPLMDefs.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SL_PATH_MAX 1024
#define SL_TICK_S 0.1f

static char g_plugin_dir[SL_PATH_MAX];
static XPLMFlightLoopID g_loop;
static sl_app *g_app;

static void log_to_xplane(const char *line)
{
    XPLMDebugString(line);
}

/* Strips the last path component (in place). Returns 0 if nothing left. */
static int strip_component(char *path)
{
    char *slash = strrchr(path, '/');
#if defined(_WIN32)
    char *backslash = strrchr(path, '\\');
    if (backslash != NULL && (slash == NULL || backslash > slash)) {
        slash = backslash;
    }
#endif
    if (slash == NULL) {
        return 0;
    }
    *slash = '\0';
    return 1;
}

/* .../plugins/smartLoad/lin_x64/smartLoad.xpl -> .../plugins/smartLoad */
static void find_plugin_dir(void)
{
    char path[SL_PATH_MAX];

    memset(path, 0, sizeof(path));
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, path, NULL, NULL);
    if (strip_component(path) && strip_component(path)) {
        snprintf(g_plugin_dir, sizeof(g_plugin_dir), "%s", path);
    } else {
        g_plugin_dir[0] = '\0';
    }
}

static void plugin_file(char *out, size_t size, const char *name)
{
    int n;

    if (g_plugin_dir[0] != '\0') {
        n = snprintf(out, size, "%s/%s", g_plugin_dir, name);
    } else {
        n = snprintf(out, size, "%s", name);
    }
    if (n < 0 || (size_t)n >= size) {
        SL_WARN("path too long for '%s', using the X-Plane folder", name);
        snprintf(out, size, "%s", name);
    }
}

static float flight_loop(float elapsed_since_last_call,
                         float elapsed_since_last_loop, int counter,
                         void *refcon)
{
    (void)elapsed_since_last_loop;
    (void)counter;
    (void)refcon;
    if (g_app != NULL) {
        sl_app_tick(g_app, (double)elapsed_since_last_call);
    }
    return SL_TICK_S;
}

PLUGIN_API int XPluginStart(char *out_name, char *out_sig, char *out_desc)
{
    char log_path[SL_PATH_MAX];

    snprintf(out_name, 256, "smartLoad %s", SL_VERSION);
    snprintf(out_sig, 256, "sowintuu.smartload");
    snprintf(out_desc, 256,
             "Realistic real-time loading of passengers, cargo and fuel.");

    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    find_plugin_dir();
    plugin_file(log_path, sizeof(log_path), "smartLoad.log");
    sl_log_init(log_to_xplane, log_path, SL_LOG_INFO);
    SL_INFO("version %s starting, plugin folder '%s'", SL_VERSION,
            g_plugin_dir);
    return 1;
}

PLUGIN_API void XPluginStop(void)
{
    SL_INFO("stopped");
    sl_log_shutdown();
}

PLUGIN_API int XPluginEnable(void)
{
    XPLMCreateFlightLoop_t params;
    char cfg_path[SL_PATH_MAX];
    sl_config cfg;
    sl_sim_io sim;

    plugin_file(cfg_path, sizeof(cfg_path), "smartLoad.json");
    sl_config_load(&cfg, cfg_path);
    sl_log_set_level(cfg.log_level);

    sim = sl_sim_xplm_init();
    g_app = sl_app_create(&cfg, &sim, cfg_path);
    if (g_app == NULL) {
        SL_ERROR("out of memory, plugin not enabled");
        return 0;
    }

    memset(&params, 0, sizeof(params));
    params.structSize = sizeof(params);
    params.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    params.callbackFunc = flight_loop;
    params.refcon = NULL;
    g_loop = XPLMCreateFlightLoop(&params);
    XPLMScheduleFlightLoop(g_loop, SL_TICK_S, 1);

    SL_INFO("enabled");
    return 1;
}

PLUGIN_API void XPluginDisable(void)
{
    if (g_loop != NULL) {
        XPLMDestroyFlightLoop(g_loop);
        g_loop = NULL;
    }
    sl_app_destroy(g_app);
    g_app = NULL;
    SL_INFO("disabled");
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int msg,
                                      void *param)
{
    (void)from;
    /* param is the plane index; 0 is the user aircraft. */
    if (msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0
        && g_app != NULL) {
        sl_app_aircraft_changed(g_app);
    }
}
