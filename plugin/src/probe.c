/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "probe.h"

#include "log.h"

#include <stdio.h>
#include <string.h>

/* Array values shown in the probe result. */
#define PROBE_VALUES 16

static const char *type_name(int types)
{
    if (types & SL_TYPE_FLOAT_ARRAY) {
        return "float[]";
    }
    if (types & SL_TYPE_INT_ARRAY) {
        return "int[]";
    }
    if (types & SL_TYPE_DOUBLE) {
        return "double";
    }
    if (types & SL_TYPE_FLOAT) {
        return "float";
    }
    if (types & SL_TYPE_INT) {
        return "int";
    }
    if (types & SL_TYPE_DATA) {
        return "data";
    }
    return "unknown";
}

/* Value as JSON plus a short text for the log. */
static cJSON *read_value(const sl_sim_io *sim, sl_dataref ref, int types,
                         char *text, size_t size)
{
    if (types & (SL_TYPE_FLOAT_ARRAY | SL_TYPE_INT_ARRAY)) {
        float values[PROBE_VALUES];
        cJSON *arr = cJSON_CreateArray();
        size_t used = 0;
        int n = sim->get_vf(sim->ctx, ref, values, 0, PROBE_VALUES);
        int i;

        if (n == 0 && (types & SL_TYPE_INT_ARRAY)) {
            int ints[PROBE_VALUES];
            n = sim->get_vi(sim->ctx, ref, ints, 0, PROBE_VALUES);
            for (i = 0; i < n; i++) {
                values[i] = (float)ints[i];
            }
        }
        text[0] = '\0';
        for (i = 0; i < n; i++) {
            cJSON_AddItemToArray(arr, cJSON_CreateNumber(values[i]));
            if (used < size) {
                used += (size_t)snprintf(text + used, size - used, "%s%g",
                                         i > 0 ? " " : "", values[i]);
            }
        }
        return arr;
    }
    if (types & SL_TYPE_DATA) {
        snprintf(text, size, "(data)");
        return cJSON_CreateNull();
    }
    if (types & (SL_TYPE_FLOAT | SL_TYPE_DOUBLE)) {
        double v = sim->get_f(sim->ctx, ref);
        snprintf(text, size, "%g", v);
        return cJSON_CreateNumber(v);
    }
    snprintf(text, size, "%d", sim->get_i(sim->ctx, ref));
    return cJSON_CreateNumber(sim->get_i(sim->ctx, ref));
}

static int probe_names(const sl_adapter *ad, const sl_sim_io *sim,
                       cJSON *items)
{
    const char *const *name;
    int missing = 0;

    for (name = ad->datarefs; name != NULL && *name != NULL; name++) {
        sl_dataref ref = sim->find(sim->ctx, *name);
        cJSON *item = cJSON_CreateObject();
        int writable = 0;
        int types;
        char text[160];

        cJSON_AddStringToObject(item, "name", *name);
        cJSON_AddStringToObject(item, "kind", "dataref");
        cJSON_AddBoolToObject(item, "found", ref != NULL);
        if (ref == NULL) {
            missing++;
            SL_WARN("probe: dataref %s: not found", *name);
            cJSON_AddItemToArray(items, item);
            continue;
        }
        types = sim->dataref_info(sim->ctx, ref, &writable);
        cJSON_AddStringToObject(item, "type", type_name(types));
        cJSON_AddBoolToObject(item, "writable", writable);
        cJSON_AddItemToObject(item, "value",
                              read_value(sim, ref, types, text,
                                         sizeof(text)));
        SL_INFO("probe: dataref %s: %s, %s, %s", *name, type_name(types),
                writable ? "writable" : "read only", text);
        cJSON_AddItemToArray(items, item);
    }
    for (name = ad->commands; name != NULL && *name != NULL; name++) {
        int found = sim->find_command(sim->ctx, *name) != NULL;
        cJSON *item = cJSON_CreateObject();

        cJSON_AddStringToObject(item, "name", *name);
        cJSON_AddStringToObject(item, "kind", "command");
        cJSON_AddBoolToObject(item, "found", found);
        if (!found) {
            missing++;
            SL_WARN("probe: command %s: not found", *name);
        } else {
            SL_INFO("probe: command %s: found", *name);
        }
        cJSON_AddItemToArray(items, item);
    }
    return missing;
}

cJSON *sl_probe_run(const sl_adapter *ad, const sl_sim_io *sim)
{
    cJSON *result = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    int missing = 0;

    SL_INFO("probe: adapter %s", ad->name);
    cJSON_AddStringToObject(result, "adapter", ad->name);
    if (ad->base != NULL) {
        missing += probe_names(ad->base, sim, items);
    }
    missing += probe_names(ad, sim, items);
    SL_INFO("probe: %d item(s), %d missing", cJSON_GetArraySize(items),
            missing);
    cJSON_AddItemToObject(result, "items", items);
    cJSON_AddNumberToObject(result, "missing", missing);
    return result;
}
