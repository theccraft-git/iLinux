/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ilinux.h"

#include "ivm_scanout.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#endif

#if defined(__linux__)
static int test_bit(const unsigned long* bits, int code) {
    return (bits[code / (8 * (int)sizeof(long))] >> (code % (8 * (int)sizeof(long)))) & 1;
}

static int has_axis(int fd, int code) {
    unsigned long bits[(ABS_MAX / (8 * (int)sizeof(long))) + 1];
    memset(bits, 0, sizeof bits);
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof bits), bits) < 0) return 0;
    return test_bit(bits, code);
}

static int open_auto(void) {
    int i;
    for (i = 0; i < 32; i++) {
        char path[64];
        int fd;
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        if (has_axis(fd, ABS_MT_POSITION_X) || has_axis(fd, ABS_X)) {
            fprintf(stderr, "ilinux: touch %s\n", path);
            return fd;
        }
        close(fd);
    }
    return -1;
}

static float norm(int value, const struct input_absinfo* axis) {
    int span = axis->maximum - axis->minimum;
    if (span <= 0) return 0;
    if (value < axis->minimum) value = axis->minimum;
    if (value > axis->maximum) value = axis->maximum;
    return (float)(value - axis->minimum) / (float)span;
}

static void push_touch(IvmScanout* scanout, uint32_t finger, uint32_t phase, float x, float y) {
    IvmInputEvent ev;
    struct timespec ts;
    memset(&ev, 0, sizeof ev);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ev.kind = IVM_INPUT_TOUCH;
    ev.a = finger;
    ev.b = phase;
    ev.x = x;
    ev.y = y;
    ev.time_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    ivm_scanout_push_input(scanout, &ev);
}

static void push_key(IvmScanout* scanout, uint32_t usage, int down) {
    IvmInputEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.kind = IVM_INPUT_KEY;
    ev.a = (0x0Cu << 16) | usage;
    ev.b = down ? 1u : 0u;
    ivm_scanout_push_input(scanout, &ev);
}

/* 0 empty, 1 down not yet sent, 2 held, 3 up not yet sent. */
enum { F_EMPTY, F_DOWN, F_HELD, F_UP };
#endif

int ilinux_evdev(const char* scanout_path, const char* device) {
#if !defined(__linux__)
    (void)scanout_path;
    (void)device;
    return -1;
#else
    IvmScanout* scanout = NULL;
    int fd = -1;
    struct input_absinfo axis_x, axis_y;
    int slot = 0;
    int state[10];
    int pos_x[10], pos_y[10];
    int sent_x[10], sent_y[10];
    int multitouch = 0;
    int i;

    if (!scanout_path) return -1;
    memset(state, 0, sizeof state);
    memset(pos_x, 0, sizeof pos_x);
    memset(pos_y, 0, sizeof pos_y);
    memset(sent_x, 0, sizeof sent_x);
    memset(sent_y, 0, sizeof sent_y);
    for (;;) {
        if (ivm_scanout_open(&scanout, scanout_path) == 0) break;
        sleep(1);
    }
    for (;;) {
        if (device && device[0] && strcmp(device, "auto") != 0)
            fd = open(device, O_RDONLY | O_CLOEXEC);
        else
            fd = open_auto();
        if (fd >= 0) break;
        sleep(1);
    }
    multitouch = has_axis(fd, ABS_MT_POSITION_X);
    memset(&axis_x, 0, sizeof axis_x);
    memset(&axis_y, 0, sizeof axis_y);
    ioctl(fd, EVIOCGABS(multitouch ? ABS_MT_POSITION_X : ABS_X), &axis_x);
    ioctl(fd, EVIOCGABS(multitouch ? ABS_MT_POSITION_Y : ABS_Y), &axis_y);

    for (;;) {
        struct pollfd pfd;
        struct input_event ev;
        pfd.fd = fd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 1000) <= 0) continue;
        if (read(fd, &ev, sizeof ev) != (ssize_t)sizeof ev) break;
        if (ev.type == EV_ABS && ev.code == ABS_MT_SLOT && ev.value >= 0 && ev.value < 10) {
            slot = ev.value;
        } else if (ev.type == EV_ABS && ev.code == ABS_MT_TRACKING_ID && multitouch) {
            if (ev.value >= 0 && state[slot] == F_EMPTY) state[slot] = F_DOWN;
            if (ev.value < 0 && state[slot] != F_EMPTY) state[slot] = F_UP;
        } else if (ev.type == EV_ABS && (ev.code == ABS_MT_POSITION_X || (!multitouch && ev.code == ABS_X))) {
            pos_x[multitouch ? slot : 0] = ev.value;
        } else if (ev.type == EV_ABS && (ev.code == ABS_MT_POSITION_Y || (!multitouch && ev.code == ABS_Y))) {
            pos_y[multitouch ? slot : 0] = ev.value;
        } else if (!multitouch && ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            if (ev.value && state[0] == F_EMPTY) state[0] = F_DOWN;
            if (!ev.value && state[0] != F_EMPTY) state[0] = F_UP;
        } else if (ev.type == EV_KEY && (ev.code == KEY_VOLUMEUP || ev.code == KEY_VOLUMEDOWN || ev.code == KEY_POWER)) {
            uint32_t usage = ev.code == KEY_VOLUMEUP ? 0xE9u : ev.code == KEY_VOLUMEDOWN ? 0xEAu : 0x30u;
            push_key(scanout, usage, ev.value != 0);
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            for (i = 0; i < 10; i++) {
                float x = norm(pos_x[i], &axis_x);
                float y = norm(pos_y[i], &axis_y);
                if (state[i] == F_DOWN) {
                    push_touch(scanout, (uint32_t)i, 0, x, y);
                    sent_x[i] = pos_x[i];
                    sent_y[i] = pos_y[i];
                    state[i] = F_HELD;
                } else if (state[i] == F_HELD && (pos_x[i] != sent_x[i] || pos_y[i] != sent_y[i])) {
                    push_touch(scanout, (uint32_t)i, 1, x, y);
                    sent_x[i] = pos_x[i];
                    sent_y[i] = pos_y[i];
                } else if (state[i] == F_UP) {
                    push_touch(scanout, (uint32_t)i, 2, x, y);
                    state[i] = F_EMPTY;
                }
            }
        }
    }
    close(fd);
    ivm_scanout_destroy(scanout);
    return 0;
#endif
}
