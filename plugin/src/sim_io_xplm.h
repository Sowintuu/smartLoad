/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * sim_io implementation on top of the X-Plane SDK.
 */
#ifndef SL_SIM_IO_XPLM_H
#define SL_SIM_IO_XPLM_H

#include "sim_io.h"

/* Looks up datarefs. Call from XPluginEnable (or later). */
sl_sim_io sl_sim_xplm_init(void);

#endif /* SL_SIM_IO_XPLM_H */
