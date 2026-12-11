/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Linux host for ikernel. The guest is the same one the Android app boots:
 * --root, --battery-socket, --refresh, launchd. ILINUX_SCANOUT is set so the
 * picture is published for the display instead of only the 30 Hz panel socket.
 */

#include "ilinux.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__linux__)
#include <pthread.h>
#include <sys/wait.h>
#endif

static volatile pid_t g_child = 0;

static void on_signal(int sig) {
    pid_t pid = g_child;
    if (pid > 0) kill(pid, sig);
}

static int read_lines(const char* path, char lines[][512], int cap) {
    FILE* f = fopen(path, "r");
    int n = 0;
    if (!f) return 0;
    while (n < cap && fgets(lines[n], 512, f)) {
        size_t len = strlen(lines[n]);
        while (len && (lines[n][len - 1] == '\n' || lines[n][len - 1] == '\r')) lines[n][--len] = 0;
        if (lines[n][0]) n++;
    }
    fclose(f);
    return n;
}

static void usage(void) {
    fprintf(stderr,
            "usage: ilinux boot --home DIR [--ikernel PATH] [--scanout PATH] [--fb PATH]\n"
            "              [--refresh HZ] [--input PATH|auto|none] [--supply NAME] [--battery-state PATH]\n"
            "       ilinux present --scanout PATH --fb PATH\n");
}

#if defined(__linux__)
struct PresentArg {
    const char* scanout;
    const char* fb;
};
struct BatteryArg {
    const char* socket_path;
    const char* supply;
    const char* state;
};
struct EvdevArg {
    const char* scanout;
    const char* device;
};

static void* present_thread(void* arg) {
    struct PresentArg* a = arg;
    ilinux_present(a->scanout, a->fb);
    return NULL;
}
static void* battery_thread(void* arg) {
    struct BatteryArg* a = arg;
    ilinux_battery(a->socket_path, a->supply, a->state);
    return NULL;
}
static void* evdev_thread(void* arg) {
    struct EvdevArg* a = arg;
    ilinux_evdev(a->scanout, a->device);
    return NULL;
}

static int boot(int argc, char** argv) {
    const char* home = NULL;
    const char* ikernel = NULL;
    const char* scanout = NULL;
    const char* fb = NULL;
    const char* input = NULL;
    const char* supply = NULL;
    const char* state = NULL;
    int refresh = 120;
    int i;
    char root[1024], battery[1024], log_path[1024], args_path[1024], run_path[1024];
    char scanout_buf[1024], refresh_buf[16], fps_buf[16];
    char extra[48][512];
    char run_lines[16][512];
    int nextra, nrun, with_gpu, argc_child;
    char* child_argv[80];
    pid_t pid;
    pthread_t thread;
    struct PresentArg present_arg;
    struct BatteryArg battery_arg;
    struct EvdevArg evdev_arg;

    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--home") && i + 1 < argc) home = argv[++i];
        else if (!strcmp(argv[i], "--ikernel") && i + 1 < argc) ikernel = argv[++i];
        else if (!strcmp(argv[i], "--scanout") && i + 1 < argc) scanout = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb = argv[++i];
        else if (!strcmp(argv[i], "--refresh") && i + 1 < argc) refresh = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
        else if (!strcmp(argv[i], "--supply") && i + 1 < argc) supply = argv[++i];
        else if (!strcmp(argv[i], "--battery-state") && i + 1 < argc) state = argv[++i];
        else {
            usage();
            return 2;
        }
    }
    if (!home) {
        usage();
        return 2;
    }
    if (refresh < 10 || refresh > 240) refresh = 120;
    if (!ikernel) ikernel = access("/usr/bin/ikernel", X_OK) == 0 ? "/usr/bin/ikernel" : "./ikernel";
    snprintf(root, sizeof root, "%s/root", home);
    snprintf(battery, sizeof battery, "%s/battery.sock", home);
    snprintf(log_path, sizeof log_path, "%s/ikernel.log", home);
    snprintf(args_path, sizeof args_path, "%s/ikernel.args", home);
    snprintf(run_path, sizeof run_path, "%s/ikernel.run", home);
    if (!scanout) {
        snprintf(scanout_buf, sizeof scanout_buf, "%s/scanout", home);
        scanout = scanout_buf;
    }
    {
        char launchd[1100];
        snprintf(launchd, sizeof launchd, "%s/sbin/launchd", root);
        if (access(launchd, F_OK) != 0) {
            fprintf(stderr, "ilinux: no iOS root at %s\n", launchd);
            return 1;
        }
    }
    if (access(ikernel, X_OK) != 0) {
        fprintf(stderr, "ilinux: cannot run %s\n", ikernel);
        return 1;
    }

    nextra = read_lines(args_path, extra, 48);
    nrun = read_lines(run_path, run_lines, 16);
    with_gpu = 0;
    for (i = 0; i < nextra; i++)
        if (!strcmp(extra[i], "--gpu")) with_gpu = 1;

    argc_child = 0;
    child_argv[argc_child++] = (char*)ikernel;
    child_argv[argc_child++] = (char*)"--root";
    child_argv[argc_child++] = root;
    child_argv[argc_child++] = (char*)"--battery-socket";
    child_argv[argc_child++] = battery;
    snprintf(refresh_buf, sizeof refresh_buf, "%d", refresh);
    child_argv[argc_child++] = (char*)"--refresh";
    child_argv[argc_child++] = refresh_buf;
    if (!with_gpu) {
        child_argv[argc_child++] = (char*)"--guest-env";
        child_argv[argc_child++] = (char*)"CA_DISABLE_ASYNCHRONOUS=1";
    }
    for (i = 0; i < nextra && argc_child < 70; i++) child_argv[argc_child++] = extra[i];
    if (nrun == 0) {
        child_argv[argc_child++] = (char*)"/sbin/launchd";
    } else {
        for (i = 0; i < nrun && argc_child < 78; i++) child_argv[argc_child++] = run_lines[i];
    }
    child_argv[argc_child] = NULL;

    snprintf(fps_buf, sizeof fps_buf, "%d", refresh);
    setenv("ILINUX_SCANOUT", scanout, 1);
    setenv("ILINUX_FPS", fps_buf, 1);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    pid = fork();
    if (pid < 0) {
        perror("fork");
        return 1;
    }
    if (pid == 0) {
        int logfd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (chdir(home) != 0) _exit(126);
        if (logfd >= 0) {
            dup2(logfd, 1);
            dup2(logfd, 2);
            if (logfd > 2) close(logfd);
        }
        execv(ikernel, child_argv);
        perror("exec");
        _exit(127);
    }
    g_child = pid;
    fprintf(stderr, "ilinux: ikernel %d, scanout %s, refresh %d\n", (int)pid, scanout, refresh);

    battery_arg.socket_path = battery;
    battery_arg.supply = supply;
    battery_arg.state = state;
    if (pthread_create(&thread, NULL, battery_thread, &battery_arg) != 0) return 1;
    pthread_detach(thread);
    if (fb && fb[0]) {
        present_arg.scanout = scanout;
        present_arg.fb = fb;
        if (pthread_create(&thread, NULL, present_thread, &present_arg) != 0) return 1;
        pthread_detach(thread);
    }
    if (!input) input = (fb && fb[0]) ? "auto" : "none";
    if (strcmp(input, "none") != 0) {
        evdev_arg.scanout = scanout;
        evdev_arg.device = input;
        if (pthread_create(&thread, NULL, evdev_thread, &evdev_arg) != 0) return 1;
        pthread_detach(thread);
    }

    {
        int status = 0;
        if (waitpid(pid, &status, 0) < 0) return 1;
        if (WIFEXITED(status)) return WEXITSTATUS(status);
        return 1;
    }
}
#endif

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 2;
    }
    if (!strcmp(argv[1], "present")) {
        const char* scanout = NULL;
        const char* fb = NULL;
        int i;
        for (i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--scanout") && i + 1 < argc) scanout = argv[++i];
            else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb = argv[++i];
            else {
                usage();
                return 2;
            }
        }
        if (!scanout || !fb) {
            usage();
            return 2;
        }
        return ilinux_present(scanout, fb) == 0 ? 0 : 1;
    }
    if (!strcmp(argv[1], "boot")) {
#if defined(__linux__)
        return boot(argc - 2, argv + 2);
#else
        fprintf(stderr, "ilinux: boot runs on Linux\n");
        return 1;
#endif
    }
    usage();
    return 2;
}
