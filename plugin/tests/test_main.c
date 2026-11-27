/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "test.h"

#include "log.h"

#include <stdio.h>

int sl_test_failures;

static void log_to_stderr(const char *line)
{
    fputs(line, stderr);
}

int main(void)
{
    static const struct {
        const char *name;
        sl_test_fn fn;
    } tests[] = {
        {"config", test_config},
        {"engine", test_engine},
        {"ground", test_ground},
        {"jetway", test_jetway},
        {"pushback", test_pushback},
        {"profile", test_profile},
        {"protocol", test_protocol},
        {"turn", test_turn},
        {"ui_launch", test_ui_launch},
        {"app", test_app},
    };
    size_t i;

    sl_log_init(log_to_stderr, NULL, SL_LOG_WARN);
    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        int before = sl_test_failures;
        tests[i].fn();
        printf("%-10s %s\n", tests[i].name,
               sl_test_failures == before ? "ok" : "FAILED");
    }
    sl_log_shutdown();
    if (sl_test_failures != 0) {
        printf("%d check(s) failed\n", sl_test_failures);
        return 1;
    }
    return 0;
}
