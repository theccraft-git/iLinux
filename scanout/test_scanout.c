/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ivm_scanout.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect(int cond, const char* what) {
    if (!cond) {
        fprintf(stderr, "fail: %s\n", what);
        failures++;
    }
}

static void fill(uint8_t* p, uint32_t n, uint8_t v) {
    uint32_t i;
    for (i = 0; i < n; i++) p[i] = v;
}

int main(void) {
    IvmScanout* s = NULL;
    IvmFrameInfo info;
    IvmInputEvent ev;
    IvmInputEvent got;
    uint32_t seen = 0;
    uint8_t frame[2 * 2 * 4];
    int i;

    expect(ivm_scanout_create_memory(&s, 8, 8) == 0, "create");
    fill(frame, sizeof frame, 1);
    frame[4] = 2;
    expect(ivm_scanout_publish(s, frame, 2, 2, IVM_FLAG_PANEL_ON, 120) == 1, "first publish");
    expect(ivm_scanout_poll_frame(s, &seen, &info) == 1, "poll first");
    expect(info.seq == 1 && info.width == 2 && info.height == 2, "geometry");
    expect(info.damage_y == 0 && info.damage_h == 2 && info.damage_w == 2, "full damage");
    expect(info.flags == IVM_FLAG_PANEL_ON && info.refresh_hz == 120, "power and rate");
    expect(memcmp(info.pixels, frame, sizeof frame) == 0, "pixels");

    expect(ivm_scanout_publish(s, frame, 2, 2, IVM_FLAG_PANEL_ON, 120) == 0, "unchanged");
    expect(ivm_scanout_poll_frame(s, &seen, &info) == 0, "no new seq");

    frame[8] = 9;
    frame[9] = 8;
    expect(ivm_scanout_publish(s, frame, 2, 2, IVM_FLAG_PANEL_ON, 120) == 1, "row damage");
    expect(ivm_scanout_poll_frame(s, &seen, &info) == 1, "poll damage");
    expect(info.seq == 2 && info.damage_y == 1 && info.damage_h == 1, "second row only");
    expect(info.pixels[0] == 1 && info.pixels[8] == 9, "dirty row landed");

    expect(ivm_scanout_publish(s, frame, 2, 2, 0, 120) == 1, "power change");
    expect(ivm_scanout_poll_frame(s, &seen, &info) == 1, "poll power");
    expect(info.seq == 3 && info.flags == 0 && info.damage_h == 0, "blank without a pixel copy");

    memset(&ev, 0, sizeof ev);
    ev.kind = IVM_INPUT_TOUCH;
    ev.a = 3;
    ev.b = 1;
    ev.x = 0.25f;
    ev.y = 0.5f;
    ev.time_ns = 99;
    expect(ivm_scanout_push_input(s, &ev) == 0, "push");
    expect(ivm_scanout_pop_input(s, &got) == 1, "pop");
    expect(got.kind == IVM_INPUT_TOUCH && got.a == 3 && got.b == 1, "touch fields");
    expect(got.x == 0.25f && got.y == 0.5f && got.time_ns == 99, "touch position");
    expect(ivm_scanout_pop_input(s, &got) == 0, "empty");

    for (i = 0; i < (int)IVM_INPUT_SLOTS; i++) {
        ev.a = (uint32_t)i;
        expect(ivm_scanout_push_input(s, &ev) == 0, "fill");
    }
    expect(ivm_scanout_push_input(s, &ev) == -1, "ring full");
    expect(ivm_scanout_pop_input(s, &got) == 1 && got.a == 0, "oldest");
    ev.a = 1000;
    expect(ivm_scanout_push_input(s, &ev) == 0, "push after pop");

    ivm_scanout_destroy(s);
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    puts("ok");
    return 0;
}
