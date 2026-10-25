/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Dataref probe (docs/SPEC.md, 9.4): checks every dataref and command the
 * active adapter uses and reports what the sim has.
 */
#ifndef SL_PROBE_H
#define SL_PROBE_H

#include "adapter.h"
#include "cJSON.h"

/*
 * Checks the names of the adapter (and its base adapter). Logs one line
 * per name and returns {adapter, items: [{name, kind, found, type,
 * writable, value}], missing} (caller frees).
 */
cJSON *sl_probe_run(const sl_adapter *ad, const sl_sim_io *sim);

#endif /* SL_PROBE_H */
