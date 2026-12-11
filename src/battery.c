/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ilinux.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/socket.h>
#include <sys/un.h>
#endif

/* hostlink.h: 'IDBT' then nine int32s. status is Android's BatteryManager (1..5). */
#define IDBT_MAGIC 0x54424449u

struct BatteryRecord {
    uint32_t magic;
    int32_t percent;
    int32_t status;
    int32_t plugged;
    int32_t present;
    int32_t temperature;
    int32_t voltage;
    int32_t current;
    int32_t charge;
    int32_t cycles;
};

_Static_assert(sizeof(struct BatteryRecord) == 40, "battery record");

static int read_int_file(const char* path, int* out) {
    FILE* f = fopen(path, "r");
    int n;
    if (!f) return -1;
    n = fscanf(f, "%d", out);
    fclose(f);
    return n == 1 ? 0 : -1;
}

static int status_from_text(const char* text) {
    if (strcmp(text, "Charging") == 0) return 2;
    if (strcmp(text, "Discharging") == 0) return 3;
    if (strcmp(text, "Not charging") == 0) return 4;
    if (strcmp(text, "Full") == 0) return 5;
    return 1;
}

static void synthetic(struct BatteryRecord* r) {
    memset(r, 0, sizeof *r);
    r->magic = IDBT_MAGIC;
    r->percent = 100;
    r->status = 5;
    r->plugged = 1;
    r->present = 1;
    r->temperature = 250;
    r->voltage = 4200;
    r->current = 0;
    r->charge = -1;
    r->cycles = -1;
}

static int from_state_file(const char* path, struct BatteryRecord* r) {
    FILE* f;
    int percent, status, plugged, temp, mv, ma;
    if (!path) return -1;
    f = fopen(path, "r");
    if (!f) return -1;
    if (fscanf(f, "%d %d %d %d %d %d", &percent, &status, &plugged, &temp, &mv, &ma) != 6) {
        fclose(f);
        return -1;
    }
    fclose(f);
    synthetic(r);
    r->percent = percent;
    r->status = status;
    r->plugged = plugged;
    r->temperature = temp;
    r->voltage = mv;
    r->current = ma;
    r->present = 1;
    return 0;
}

static int from_sysfs(const char* supply, struct BatteryRecord* r) {
    char path[256];
    char text[64];
    int value;
    FILE* f;
    const char* name = supply && supply[0] ? supply : "BAT0";
    synthetic(r);
    snprintf(path, sizeof path, "/sys/class/power_supply/%s/capacity", name);
    if (read_int_file(path, &value) != 0) {
        if (supply && supply[0]) return -1;
        if (from_sysfs("BAT1", r) == 0) return 0;
        return from_sysfs("battery", r);
    }
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    r->percent = value;
    snprintf(path, sizeof path, "/sys/class/power_supply/%s/status", name);
    f = fopen(path, "r");
    if (f) {
        if (fgets(text, sizeof text, f)) {
            text[strcspn(text, "\r\n")] = 0;
            r->status = status_from_text(text);
        }
        fclose(f);
    }
    r->plugged = (r->status == 2 || r->status == 5) ? 1 : 0;
    snprintf(path, sizeof path, "/sys/class/power_supply/%s/temp", name);
    if (read_int_file(path, &value) == 0) {
        if (value > 1500 || value < -500) value /= 100;
        r->temperature = value;
    }
    snprintf(path, sizeof path, "/sys/class/power_supply/%s/voltage_now", name);
    if (read_int_file(path, &value) == 0) r->voltage = value / 1000;
    snprintf(path, sizeof path, "/sys/class/power_supply/%s/current_now", name);
    if (read_int_file(path, &value) == 0) r->current = value / 1000;
    return 0;
}

static int same_record(const struct BatteryRecord* a, const struct BatteryRecord* b) {
    return a->percent == b->percent && a->status == b->status && a->plugged == b->plugged &&
           a->present == b->present && a->temperature == b->temperature && a->voltage == b->voltage &&
           a->current == b->current;
}

int ilinux_battery(const char* socket_path, const char* supply, const char* state_path) {
#if !defined(__linux__)
    (void)socket_path;
    (void)supply;
    (void)state_path;
    return -1;
#else
    struct sockaddr_un addr;
    struct BatteryRecord sent;
    int fd = -1;
    memset(&sent, 0, sizeof sent);
    if (!socket_path) return -1;
    if (strlen(socket_path) >= sizeof addr.sun_path) return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, socket_path, strlen(socket_path) + 1);
    for (;;) {
        struct BatteryRecord now;
        if (from_state_file(state_path, &now) != 0 && from_sysfs(supply, &now) != 0) synthetic(&now);
        if (fd < 0) {
            fd = socket(AF_UNIX, SOCK_STREAM, 0);
            if (fd >= 0 && connect(fd, (struct sockaddr*)&addr, sizeof addr) != 0) {
                close(fd);
                fd = -1;
            }
        }
        if (fd >= 0 && !same_record(&sent, &now)) {
            ssize_t n = write(fd, &now, sizeof now);
            if (n != (ssize_t)sizeof now) {
                close(fd);
                fd = -1;
            } else {
                sent = now;
            }
        }
        /* ikernel waits two seconds for the first record, so hunt the socket until one lands. */
        if (sent.magic != IDBT_MAGIC) ilinux_pause_us(50000);
        else sleep(1);
    }
#endif
}
