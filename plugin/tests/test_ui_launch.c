/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Control window start with real processes (/bin/sh).
 */
#include "test.h"
#include "test_client.h"

#include "config.h"
#include "ui_launch.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Waits up to 5 s for the started processes to finish. */
static int wait_done(sl_ui_launcher *l)
{
    int i;

    for (i = 0; i < 500; i++) {
        if (!sl_ui_running(l)) {
            return 1;
        }
        sleep_ms(10);
    }
    return 0;
}

/* First line of a file ("" if missing), newline removed. */
static void read_line(const char *path, char *out, size_t size)
{
    FILE *f = fopen(path, "rb");

    out[0] = '\0';
    if (f != NULL) {
        if (fgets(out, (int)size, f) == NULL) {
            out[0] = '\0';
        }
        fclose(f);
    }
    out[strcspn(out, "\n")] = '\0';
}

static void mkdir_parents(const char *file)
{
    char path[1024];
    char *p;

    snprintf(path, sizeof(path), "%s", file);
    for (p = path + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(path, 0755);
            *p = '/';
        }
    }
}

static void test_helpers(void)
{
    char path[64];
    sl_ui_launcher l;
    int i;

    CHECK(sl_ui_bundled_path("/xp/smartLoad", path, sizeof(path)) == 0);
    CHECK(strncmp(path, "/xp/smartLoad/ui/smartLoad-UI", 29) == 0);
    CHECK(sl_ui_bundled_path("/xp/smartLoad", path, 10) == -1);

    CHECK(sl_ui_env_keep("PATH=/usr/bin") == 1);
    CHECK(sl_ui_env_keep("LD_PRELOAD=/steam/overlay.so") == 0);
    CHECK(sl_ui_env_keep("LD_LIBRARY_PATH=/steam/runtime") == 0);
    CHECK(sl_ui_env_keep("LD_LIBRARY_PATHX=1") == 1);
    CHECK(sl_ui_env_keep("PYTHONPATH") == 0);
    CHECK(sl_ui_env_keep("QT_PLUGIN_PATH=") == 0);

    /* Automatic start: 5 s after the flight, once, only when wanted. */
    sl_ui_init(&l, "", "", 1);
    CHECK(sl_ui_auto_due(&l, 10.0, 1, 0) == 0); /* no flight loaded */
    sl_ui_flight_loaded(&l);
    CHECK(sl_ui_auto_due(&l, 60.0, 1, 0) == 0); /* loading time ignored */
    for (i = 0; i < 9; i++) {
        CHECK(sl_ui_auto_due(&l, 0.5, 1, 0) == (i == 8));
    }
    CHECK(sl_ui_auto_due(&l, 0.5, 1, 0) == 0);
    sl_ui_flight_loaded(&l);
    for (i = 0; i < 20; i++) {
        CHECK(sl_ui_auto_due(&l, 0.5, 1, 1) == 0); /* client connected */
    }
    sl_ui_flight_loaded(&l);
    for (i = 0; i < 20; i++) {
        CHECK(sl_ui_auto_due(&l, 0.5, 0, 0) == 0); /* option off */
    }
}

static void test_command(const char *dir)
{
    char cmd[1024];
    char path[1100];
    char line[256];
    char err[256];
    sl_ui_launcher l;
    int fd;

    /* A descriptor without close-on-exec, like X-Plane's sockets. */
    fd = open("/dev/null", O_RDONLY);
    CHECK(fd > 2);
    setenv("PYTHONPATH", "/nowhere", 1);
    setenv("SL_TEST_VAR", "kept", 1);
    snprintf(cmd, sizeof(cmd),
             "echo \"$PYTHONPATH-$SL_TEST_VAR\" > '%s/env';"
             " if (: <&%d) 2>/dev/null; then echo open; else echo closed;"
             " fi > '%s/fd'; echo to-log; sleep 0.2",
             dir, fd, dir);
    sl_ui_init(&l, dir, cmd, 52525);
    CHECK(sl_ui_start(&l, err, sizeof(err)) == 0);
    CHECK(sl_ui_running(&l) == 1);
    CHECK(wait_done(&l));
    CHECK(sl_ui_running(&l) == 0);

    snprintf(path, sizeof(path), "%s/env", dir);
    read_line(path, line, sizeof(line));
    CHECK(strcmp(line, "-kept") == 0);
    remove(path);
    snprintf(path, sizeof(path), "%s/fd", dir);
    read_line(path, line, sizeof(line));
    CHECK(strcmp(line, "closed") == 0);
    remove(path);
    snprintf(path, sizeof(path), "%s/%s", dir, SL_UI_LOG_FILE);
    read_line(path, line, sizeof(line));
    CHECK(strcmp(line, "to-log") == 0);
    remove(path);
    unsetenv("PYTHONPATH");
    unsetenv("SL_TEST_VAR");
    close(fd);
    sl_ui_release(&l);
}

static void test_bundled(const char *dir)
{
    char exe[1024];
    char path[1100];
    char line[256];
    char err[1200];
    struct stat st;
    sl_ui_launcher l;
    FILE *f;

    sl_ui_init(&l, dir, NULL, 4321);
    CHECK(sl_ui_start(&l, err, sizeof(err)) == -1);
    CHECK(strstr(err, "not found") != NULL);

    /* Unpacked without its execute bit: the plugin sets it. */
    CHECK(sl_ui_bundled_path(dir, exe, sizeof(exe)) == 0);
    mkdir_parents(exe);
    f = fopen(exe, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    fprintf(f, "#!/bin/sh\necho \"$@\" > '%s/args'\n", dir);
    fclose(f);
    chmod(exe, 0644);
    CHECK(sl_ui_start(&l, err, sizeof(err)) == 0);
    CHECK(wait_done(&l));
    CHECK(stat(exe, &st) == 0 && (st.st_mode & S_IXUSR) != 0);
    snprintf(path, sizeof(path), "%s/args", dir);
    read_line(path, line, sizeof(line));
    CHECK(strcmp(line, "--host 127.0.0.1 --port 4321") == 0);
    remove(path);

    /* A program that cannot run (e.g. built for another CPU) is
     * reported. */
    f = fopen(exe, "wb");
    if (f != NULL) {
        fputs("not a program\n", f);
        fclose(f);
    }
    CHECK(sl_ui_start(&l, err, sizeof(err)) == -1);
    CHECK(strstr(err, "cannot start") != NULL);
    CHECK(sl_ui_running(&l) == 0);
    remove(exe);
    snprintf(path, sizeof(path), "%s/%s", dir, SL_UI_LOG_FILE);
    remove(path);
    sl_ui_release(&l);
}

void test_ui_launch(void)
{
    char dir[] = "/tmp/smartload_ui_XXXXXX";

    test_helpers();
    if (mkdtemp(dir) == NULL) {
        CHECK(!"mkdtemp failed");
        return;
    }
    test_command(dir);
    test_bundled(dir);
    /* Leaves the empty ui/ folders; /tmp is cleaned by the system. */
}
