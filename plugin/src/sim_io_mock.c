/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sim_io_mock.h"

#include <stdio.h>
#include <string.h>

static double mock_sim_time(void *ctx)
{
    return ((sl_sim_mock *)ctx)->time;
}

static int mock_is_paused(void *ctx)
{
    return ((sl_sim_mock *)ctx)->paused;
}

static void mock_aircraft_info(void *ctx, sl_aircraft_info *out)
{
    *out = ((sl_sim_mock *)ctx)->aircraft;
}

static void mock_versions(void *ctx, sl_sim_versions *out)
{
    *out = ((sl_sim_mock *)ctx)->versions;
}

sl_sim_io sl_sim_mock_init(sl_sim_mock *mock)
{
    sl_sim_io io;

    memset(mock, 0, sizeof(*mock));
    snprintf(mock->aircraft.icao, sizeof(mock->aircraft.icao), "A319");
    snprintf(mock->aircraft.author, sizeof(mock->aircraft.author),
             "smartLoad mock");
    snprintf(mock->aircraft.description, sizeof(mock->aircraft.description),
             "Mock aircraft");
    snprintf(mock->aircraft.acf_file, sizeof(mock->aircraft.acf_file),
             "mock.acf");
    snprintf(mock->aircraft.acf_path, sizeof(mock->aircraft.acf_path),
             "/mock/mock.acf");
    mock->versions.xplane = 12000;
    mock->versions.xplm = 411;

    io.ctx = mock;
    io.sim_time = mock_sim_time;
    io.is_paused = mock_is_paused;
    io.aircraft_info = mock_aircraft_info;
    io.versions = mock_versions;
    return io;
}
