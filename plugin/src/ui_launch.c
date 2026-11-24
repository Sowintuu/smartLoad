/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ui_launch.h"

#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

#if defined(_WIN32)
#define UI_EXE "ui/smartLoad-UI.exe"
#elif defined(__APPLE__)
#define UI_EXE "ui/smartLoad-UI.app/Contents/MacOS/smartLoad-UI"
#else
#define UI_EXE "ui/smartLoad-UI"
#endif

void sl_ui_init(sl_ui_launcher *l, const char *plugin_dir,
                const char *command, uint16_t port)
{
    memset(l, 0, sizeof(*l));
    snprintf(l->plugin_dir, sizeof(l->plugin_dir), "%s",
             plugin_dir != NULL ? plugin_dir : "");
    snprintf(l->command, sizeof(l->command), "%s",
             command != NULL ? command : "");
    l->port = port;
}

int sl_ui_bundled_path(const char *plugin_dir, char *out, size_t size)
{
    int n;

    if (plugin_dir == NULL || plugin_dir[0] == '\0') {
        n = snprintf(out, size, "%s", UI_EXE);
    } else {
        n = snprintf(out, size, "%s/%s", plugin_dir, UI_EXE);
    }
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

int sl_ui_env_keep(const char *entry)
{
    static const char *const dropped[] = {
        "LD_PRELOAD", "LD_LIBRARY_PATH", "DYLD_INSERT_LIBRARIES",
        "DYLD_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH", "PYTHONHOME",
        "PYTHONPATH", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH",
    };
    const char *eq = strchr(entry, '=');
    size_t len = eq != NULL ? (size_t)(eq - entry) : strlen(entry);
    size_t i;

    for (i = 0; i < sizeof(dropped) / sizeof(dropped[0]); i++) {
        if (strlen(dropped[i]) == len
            && strncmp(entry, dropped[i], len) == 0) {
            return 0;
        }
    }
    return 1;
}

void sl_ui_flight_loaded(sl_ui_launcher *l)
{
    l->auto_in = SL_UI_AUTO_DELAY_S;
}

int sl_ui_auto_due(sl_ui_launcher *l, double dt, int enabled, int clients)
{
    if (l->auto_in <= 0.0) {
        return 0;
    }
    /* The first loop after loading a flight includes the loading time. */
    l->auto_in -= dt < 0.5 ? dt : 0.5;
    if (l->auto_in > 0.0) {
        return 0;
    }
    l->auto_in = 0.0;
    return enabled && clients == 0 && !sl_ui_running(l);
}

static int free_slot(sl_ui_launcher *l)
{
    int i;

    sl_ui_running(l);
    for (i = 0; i < SL_UI_MAX_PROCS; i++) {
        if (!l->procs[i]) {
            return i;
        }
    }
    return -1;
}

/* ---- Windows ------------------------------------------------------------ */

#if defined(_WIN32)

static int widen(const char *in, wchar_t *out, int size)
{
    return MultiByteToWideChar(CP_UTF8, 0, in, -1, out, size) > 0 ? 0 : -1;
}

int sl_ui_start(sl_ui_launcher *l, char *err, size_t err_size)
{
    char exe[1024];
    char line[2048];
    wchar_t wline[2048];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    int slot;
    int n;

    if (l->command[0] != '\0') {
        n = snprintf(line, sizeof(line), "%s", l->command);
    } else {
        if (sl_ui_bundled_path(l->plugin_dir, exe, sizeof(exe)) != 0) {
            snprintf(err, err_size, "path too long");
            return -1;
        }
        if (GetFileAttributesA(exe) == INVALID_FILE_ATTRIBUTES) {
            snprintf(err, err_size, "%s not found", exe);
            return -1;
        }
        n = snprintf(line, sizeof(line), "\"%s\" --host 127.0.0.1 --port %u",
                     exe, (unsigned)l->port);
    }
    if (n < 0 || (size_t)n >= sizeof(line)
        || widen(line, wline, (int)(sizeof(wline) / sizeof(wline[0])))
               != 0) {
        snprintf(err, err_size, "command too long");
        return -1;
    }

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    /* No handle inheritance: the window must not keep X-Plane's or our
     * sockets open after X-Plane quits. */
    if (!CreateProcessW(NULL, wline, NULL, NULL, FALSE,
                        CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW, NULL,
                        NULL, &si, &pi)) {
        snprintf(err, err_size, "cannot start '%s' (error %lu)", line,
                 (unsigned long)GetLastError());
        return -1;
    }
    CloseHandle(pi.hThread);
    slot = free_slot(l);
    if (slot >= 0) {
        l->procs[slot] = pi.hProcess;
    } else {
        CloseHandle(pi.hProcess);
    }
    return 0;
}

int sl_ui_running(sl_ui_launcher *l)
{
    int running = 0;
    int i;

    for (i = 0; i < SL_UI_MAX_PROCS; i++) {
        if (l->procs[i] == NULL) {
            continue;
        }
        if (WaitForSingleObject((HANDLE)l->procs[i], 0) == WAIT_TIMEOUT) {
            running = 1;
        } else {
            CloseHandle((HANDLE)l->procs[i]);
            l->procs[i] = NULL;
        }
    }
    return running;
}

void sl_ui_release(sl_ui_launcher *l)
{
    int i;

    for (i = 0; i < SL_UI_MAX_PROCS; i++) {
        if (l->procs[i] != NULL) {
            CloseHandle((HANDLE)l->procs[i]);
            l->procs[i] = NULL;
        }
    }
    l->auto_in = 0.0;
}

/* ---- Linux, macOS ------------------------------------------------------- */

#else

/* A zip unpacked without file modes (e.g. by some archive tools) leaves
 * the app without its execute bit. */
static void make_executable(const char *path)
{
    struct stat st;

    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)
        && (st.st_mode & S_IXUSR) == 0) {
        mode_t mode = st.st_mode | S_IXUSR;
        if (st.st_mode & S_IRGRP) {
            mode |= S_IXGRP;
        }
        if (st.st_mode & S_IROTH) {
            mode |= S_IXOTH;
        }
        if (chmod(path, mode) == 0) {
            SL_INFO("ui: made %s executable", path);
        }
    }
}

/* environ without the entries sl_ui_env_keep() drops (caller frees). */
static char **clean_environment(void)
{
    size_t count = 0;
    size_t i;
    size_t n = 0;
    char **env;

    while (environ != NULL && environ[count] != NULL) {
        count++;
    }
    env = calloc(count + 1, sizeof(*env));
    if (env == NULL) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        if (sl_ui_env_keep(environ[i])) {
            env[n++] = environ[i];
        }
    }
    env[n] = NULL;
    return env;
}

/*
 * The window must not inherit X-Plane's file descriptors: an inherited
 * listening socket (our port or X-Plane's Web API) would stay open after
 * X-Plane quits. macOS closes all of them with POSIX_SPAWN_CLOEXEC_DEFAULT;
 * on Linux every open descriptor gets a close action (glibc ignores the
 * ones another thread closed in the meantime).
 */
static int close_inherited(posix_spawn_file_actions_t *fa,
                           posix_spawnattr_t *attr, short *flags)
{
#if defined(__APPLE__)
    (void)fa;
    (void)attr;
    *flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
    return 0;
#else
    DIR *dir = opendir("/proc/self/fd");
    struct dirent *ent;
    int own;

    (void)attr;
    (void)flags;
    if (dir == NULL) {
        return -1;
    }
    own = dirfd(dir);
    while ((ent = readdir(dir)) != NULL) {
        char *end;
        long fd = strtol(ent->d_name, &end, 10);
        if (*end != '\0' || end == ent->d_name || fd <= 2 || fd == own) {
            continue;
        }
        if (posix_spawn_file_actions_addclose(fa, (int)fd) != 0) {
            closedir(dir);
            return -1;
        }
    }
    closedir(dir);
    return 0;
#endif
}

int sl_ui_start(sl_ui_launcher *l, char *err, size_t err_size)
{
    char exe[1024];
    char port[8];
    char log_path[1100];
    const char *out_path = "/dev/null";
    char *argv[7];
    char **env;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t attr;
    sigset_t sigs;
    short flags = POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK
                  | POSIX_SPAWN_SETPGROUP;
    pid_t pid;
    FILE *probe;
    int slot;
    int rc;

    if (l->command[0] != '\0') {
        argv[0] = "/bin/sh";
        argv[1] = "-c";
        argv[2] = l->command;
        argv[3] = NULL;
    } else {
        if (sl_ui_bundled_path(l->plugin_dir, exe, sizeof(exe)) != 0) {
            snprintf(err, err_size, "path too long");
            return -1;
        }
        if (access(exe, F_OK) != 0) {
            snprintf(err, err_size, "%s not found", exe);
            return -1;
        }
        make_executable(exe);
        snprintf(port, sizeof(port), "%u", (unsigned)l->port);
        argv[0] = exe;
        argv[1] = "--host";
        argv[2] = "127.0.0.1";
        argv[3] = "--port";
        argv[4] = port;
        argv[5] = NULL;
    }

    /* The window's output goes to its own log, if the folder is
     * writable. It is emptied only when no started window writes to it;
     * all of them append, so a second start (which only raises the
     * first window) adds its lines. */
    if (snprintf(log_path, sizeof(log_path), "%s%s%s", l->plugin_dir,
                 l->plugin_dir[0] != '\0' ? "/" : "", SL_UI_LOG_FILE)
        < (int)sizeof(log_path)) {
        probe = fopen(log_path, sl_ui_running(l) ? "a" : "w");
        if (probe != NULL) {
            fclose(probe);
            out_path = log_path;
        }
    }

    env = clean_environment();
    if (env == NULL) {
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_init(&attr);
    rc = posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    if (rc == 0) {
        rc = posix_spawn_file_actions_addopen(
            &fa, 1, out_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
    if (rc == 0) {
        rc = posix_spawn_file_actions_adddup2(&fa, 1, 2);
    }
    if (rc == 0 && close_inherited(&fa, &attr, &flags) != 0) {
        rc = EMFILE;
    }
    if (rc == 0) {
        /* X-Plane may ignore or block signals; the window starts with the
         * defaults, in its own process group (no Ctrl+C from X-Plane's
         * terminal). */
        sigemptyset(&sigs);
        posix_spawnattr_setsigmask(&attr, &sigs);
        sigaddset(&sigs, SIGPIPE);
        sigaddset(&sigs, SIGCHLD);
        sigaddset(&sigs, SIGINT);
        sigaddset(&sigs, SIGTERM);
        sigaddset(&sigs, SIGHUP);
        sigaddset(&sigs, SIGQUIT);
        posix_spawnattr_setsigdefault(&attr, &sigs);
        posix_spawnattr_setpgroup(&attr, 0);
        posix_spawnattr_setflags(&attr, flags);
        rc = posix_spawn(&pid, argv[0], &fa, &attr, argv, env);
    }
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    free(env);
    if (rc != 0) {
        snprintf(err, err_size, "cannot start %s: %s",
                 l->command[0] != '\0' ? l->command : exe, strerror(rc));
        return -1;
    }
    slot = free_slot(l);
    if (slot >= 0) {
        l->procs[slot] = (long)pid;
    }
    return 0;
}

int sl_ui_running(sl_ui_launcher *l)
{
    int running = 0;
    int i;

    for (i = 0; i < SL_UI_MAX_PROCS; i++) {
        pid_t pid = (pid_t)l->procs[i];
        pid_t done;
        int status;
        if (pid == 0) {
            continue;
        }
        done = waitpid(pid, &status, WNOHANG);
        if (done == 0) {
            running = 1;
        } else if (done < 0 && errno == ECHILD && kill(pid, 0) == 0) {
            /* X-Plane reaps children itself (SIGCHLD ignored): only
             * existence can be checked. */
            running = 1;
        } else {
            l->procs[i] = 0;
        }
    }
    return running;
}

void sl_ui_release(sl_ui_launcher *l)
{
    /* Running windows are not stopped; finished ones are reaped. */
    sl_ui_running(l);
    memset(l->procs, 0, sizeof(l->procs));
    l->auto_in = 0.0;
}

#endif
