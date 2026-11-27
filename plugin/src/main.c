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
#include "ui_launch.h"

#include "XPLMDataAccess.h"
#include "XPLMDefs.h"
#include "XPLMMenus.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SL_PATH_MAX 1024
#define SL_TICK_S 0.1f

/* Message to DataRefEditor / DataRefTool to show our datarefs. */
#define MSG_ADD_DATAREF 0x01000000

static char g_plugin_dir[SL_PATH_MAX];
static XPLMFlightLoopID g_loop;
static sl_app *g_app;
static XPLMCommandRef g_commands[SL_CMD_COUNT];
static XPLMMenuID g_menu;
static int g_datarefs_announced;
static XPLMCommandRef g_start_ui;
static sl_ui_launcher g_ui;

/* Published datarefs (docs/SPEC.md, 5.5). */
typedef enum dataref_id {
    DR_STATE = 0,
    DR_PAX_ON_BOARD,
    DR_PAX_TARGET,
    DR_CARGO_KG,
    DR_FUEL_TARGET_KG,
    DR_PROGRESS,
    DR_CHOCKS,
    DR_GPU,
    DR_JETWAY,
    DR_COUNT
} dataref_id;

static const struct {
    const char *name;
    int is_float;
} k_datarefs[DR_COUNT] = {
    {"smartLoad/state", 0},
    {"smartLoad/pax_on_board", 0},
    {"smartLoad/pax_target", 0},
    {"smartLoad/cargo_kg", 1},
    {"smartLoad/fuel_target_kg", 1},
    {"smartLoad/progress", 1},
    {"smartLoad/chocks", 0},
    {"smartLoad/gpu", 0},
    {"smartLoad/jetway", 0},
};

static XPLMDataRef g_datarefs[DR_COUNT];

/* Menu items handled by the menu callback (others run commands). */
enum { MENU_RELOAD_AIRCRAFT = 1, MENU_PROBE, MENU_EXPORT };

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

/* ---- datarefs ----------------------------------------------------------- */

static int read_int(void *refcon)
{
    sl_status st;

    if (g_app == NULL) {
        return 0;
    }
    sl_app_status(g_app, &st);
    switch ((dataref_id)(intptr_t)refcon) {
    case DR_STATE:
        return st.state;
    case DR_PAX_ON_BOARD:
        return st.pax_on_board;
    case DR_PAX_TARGET:
        return st.pax_target;
    case DR_CHOCKS:
        return st.chocks;
    case DR_GPU:
        return st.gpu;
    case DR_JETWAY:
        return st.jetway;
    default:
        return 0;
    }
}

static float read_float(void *refcon)
{
    sl_status st;

    if (g_app == NULL) {
        return 0.0f;
    }
    sl_app_status(g_app, &st);
    switch ((dataref_id)(intptr_t)refcon) {
    case DR_CARGO_KG:
        return st.cargo_kg;
    case DR_FUEL_TARGET_KG:
        return st.fuel_target_kg;
    case DR_PROGRESS:
        return st.progress;
    default:
        return 0.0f;
    }
}

static void register_datarefs(void)
{
    int i;

    for (i = 0; i < DR_COUNT; i++) {
        void *refcon = (void *)(intptr_t)i;
        if (k_datarefs[i].is_float) {
            g_datarefs[i] = XPLMRegisterDataAccessor(
                k_datarefs[i].name, xplmType_Float, 0, NULL, NULL,
                read_float, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                NULL, refcon, NULL);
        } else {
            g_datarefs[i] = XPLMRegisterDataAccessor(
                k_datarefs[i].name, xplmType_Int, 0, read_int, NULL, NULL,
                NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, refcon,
                NULL);
        }
    }
}

static void unregister_datarefs(void)
{
    int i;

    for (i = 0; i < DR_COUNT; i++) {
        if (g_datarefs[i] != NULL) {
            XPLMUnregisterDataAccessor(g_datarefs[i]);
            g_datarefs[i] = NULL;
        }
    }
}

/* Lets DataRefEditor / DataRefTool list our datarefs. */
static void announce_datarefs(void)
{
    static const char *const editors[] = {
        "xplanesdk.examples.DataRefEditor", "com.leecbaker.datareftool"
    };
    size_t e;
    int i;

    for (e = 0; e < sizeof(editors) / sizeof(editors[0]); e++) {
        XPLMPluginID id = XPLMFindPluginBySignature(editors[e]);
        if (id == XPLM_NO_PLUGIN_ID) {
            continue;
        }
        for (i = 0; i < DR_COUNT; i++) {
            XPLMSendMessageToPlugin(id, MSG_ADD_DATAREF,
                                    (void *)k_datarefs[i].name);
        }
    }
}

/* ---- control window ----------------------------------------------------- */

static void start_ui(const char *why)
{
    char err[1200];

    if (sl_ui_start(&g_ui, err, sizeof(err)) == 0) {
        SL_INFO("ui: control window started (%s)", why);
    } else {
        SL_WARN("ui: %s (set \"ui\": {\"command\": ...} in smartLoad.json"
                " to start another program)", err);
    }
}

/* By hand it always starts: a window that is already open is raised by
 * the new one, which then exits. */
static int start_ui_handler(XPLMCommandRef cmd, XPLMCommandPhase phase,
                            void *refcon)
{
    (void)cmd;
    (void)refcon;
    if (phase == xplm_CommandBegin) {
        start_ui("by hand");
    }
    return 1;
}

/* ---- commands and menu -------------------------------------------------- */

static int command_handler(XPLMCommandRef cmd, XPLMCommandPhase phase,
                           void *refcon)
{
    (void)cmd;
    if (phase == xplm_CommandBegin && g_app != NULL) {
        sl_app_run_command(g_app, (sl_command)(intptr_t)refcon);
    }
    return 1;
}

static void menu_handler(void *menu_ref, void *item_ref)
{
    char path[1024];

    (void)menu_ref;
    if (g_app == NULL) {
        return;
    }
    switch ((intptr_t)item_ref) {
    case MENU_RELOAD_AIRCRAFT:
        sl_app_aircraft_changed(g_app);
        break;
    case MENU_PROBE:
        /* The result is in smartLoad.log. */
        cJSON_Delete(sl_app_probe(g_app));
        break;
    case MENU_EXPORT:
        sl_app_export_profile(g_app, path, sizeof(path));
        break;
    default:
        break;
    }
}

static void create_commands_and_menu(void)
{
    int item;
    int i;

    for (i = 0; i < SL_CMD_COUNT; i++) {
        g_commands[i] = XPLMCreateCommand(sl_command_name((sl_command)i),
                                          sl_command_description(
                                              (sl_command)i));
    }
    g_start_ui = XPLMCreateCommand("smartLoad/start_ui",
                                   "Start control window");
    item = XPLMAppendMenuItem(XPLMFindPluginsMenu(), "smartLoad", NULL, 0);
    g_menu = XPLMCreateMenu("smartLoad", XPLMFindPluginsMenu(), item,
                            menu_handler, NULL);
    if (g_menu == NULL) {
        SL_WARN("cannot create the menu");
        return;
    }
    XPLMAppendMenuItemWithCommand(g_menu, "Start control window",
                                  g_start_ui);
    XPLMAppendMenuSeparator(g_menu);
    for (i = 0; i < SL_CMD_COUNT; i++) {
        XPLMAppendMenuItemWithCommand(
            g_menu, sl_command_description((sl_command)i), g_commands[i]);
    }
    XPLMAppendMenuSeparator(g_menu);
    XPLMAppendMenuItem(g_menu,
                       "Reset smartLoad (read aircraft and profile again)",
                       (void *)(intptr_t)MENU_RELOAD_AIRCRAFT, 0);
    XPLMAppendMenuItem(g_menu, "Run dataref probe (smartLoad.log)",
                       (void *)(intptr_t)MENU_PROBE, 0);
    XPLMAppendMenuItem(g_menu, "Export aircraft profile",
                       (void *)(intptr_t)MENU_EXPORT, 0);
}

static float flight_loop(float elapsed_since_last_call,
                         float elapsed_since_last_loop, int counter,
                         void *refcon)
{
    (void)elapsed_since_last_loop;
    (void)counter;
    (void)refcon;
    if (!g_datarefs_announced) {
        /* Other plugins are loaded by now. */
        announce_datarefs();
        g_datarefs_announced = 1;
    }
    if (g_app != NULL) {
        sl_app_tick(g_app, (double)elapsed_since_last_call);
        if (sl_ui_auto_due(&g_ui, (double)elapsed_since_last_call,
                           sl_app_config(g_app)->ui_auto_start,
                           sl_app_client_count(g_app))) {
            start_ui("automatically");
        }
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
    create_commands_and_menu();
    return 1;
}

PLUGIN_API void XPluginStop(void)
{
    if (g_menu != NULL) {
        XPLMDestroyMenu(g_menu);
        g_menu = NULL;
    }
    SL_INFO("stopped");
    sl_log_shutdown();
}

PLUGIN_API int XPluginEnable(void)
{
    XPLMCreateFlightLoop_t params;
    char cfg_path[SL_PATH_MAX];
    sl_config cfg;
    sl_sim_io sim;
    int i;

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

    sl_ui_init(&g_ui, g_plugin_dir, cfg.ui_command, cfg.port);
    XPLMRegisterCommandHandler(g_start_ui, start_ui_handler, 1, NULL);

    for (i = 0; i < SL_CMD_COUNT; i++) {
        XPLMRegisterCommandHandler(g_commands[i], command_handler, 1,
                                   (void *)(intptr_t)i);
    }
    register_datarefs();
    g_datarefs_announced = 0;
    SL_INFO("enabled");
    return 1;
}

PLUGIN_API void XPluginDisable(void)
{
    int i;

    for (i = 0; i < SL_CMD_COUNT; i++) {
        XPLMUnregisterCommandHandler(g_commands[i], command_handler, 1,
                                     (void *)(intptr_t)i);
    }
    XPLMUnregisterCommandHandler(g_start_ui, start_ui_handler, 1, NULL);
    sl_ui_release(&g_ui);
    unregister_datarefs();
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
    if (g_app == NULL) {
        return;
    }
    /* PLANE_LOADED: param is the plane index, 0 is the user aircraft.
     * AIRPORT_LOADED comes with every new flight, also when the aircraft
     * stays the same (no PLANE_LOADED then). */
    if (msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) {
        sl_app_aircraft_loaded(g_app, 1);
        sl_ui_flight_loaded(&g_ui);
    } else if (msg == XPLM_MSG_AIRPORT_LOADED) {
        sl_app_aircraft_loaded(g_app, 0);
        sl_ui_flight_loaded(&g_ui);
    }
}
