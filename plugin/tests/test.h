/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Minimal test framework.
 */
#ifndef SL_TEST_H
#define SL_TEST_H

#include <stdio.h>

extern int sl_test_failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__,        \
                    __LINE__, #cond);                                     \
            sl_test_failures++;                                           \
        }                                                                 \
    } while (0)

typedef void (*sl_test_fn)(void);

void test_config(void);
void test_engine(void);
void test_ground(void);
void test_jetway(void);
void test_profile(void);
void test_pushback(void);
void test_protocol(void);
void test_turn(void);
void test_ui_launch(void);
void test_app(void);

#endif /* SL_TEST_H */
