/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ilinux.h"

#include "ivm_scanout.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

int ilinux_present(const char* scanout_path, const char* fb_path) {
#if !defined(__linux__)
    fprintf(stderr, "ilinux: present needs Linux (%s, %s)\n", scanout_path ? scanout_path : "", fb_path ? fb_path : "");
    return -1;
#else
    IvmScanout* scanout = NULL;
    int fb = -1;
    uint8_t* map = NULL;
    size_t map_len = 0;
    uint32_t seen = 0;
    uint32_t last_flags = IVM_FLAG_PANEL_ON;
    int logged = 0;
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;

    if (!scanout_path || !fb_path) return -1;
    for (;;) {
        if (ivm_scanout_open(&scanout, scanout_path) == 0) break;
        if (!logged) {
            fprintf(stderr, "ilinux: waiting for %s\n", scanout_path);
            logged = 1;
        }
        sleep(1);
    }

    fb = open(fb_path, O_RDWR);
    if (fb < 0) {
        perror(fb_path);
        ivm_scanout_destroy(scanout);
        return -1;
    }
    if (ioctl(fb, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fb, FBIOGET_FSCREENINFO, &fix) != 0) {
        perror("FBIOGET_VSCREENINFO");
        close(fb);
        ivm_scanout_destroy(scanout);
        return -1;
    }
    if (var.bits_per_pixel != 32) {
        fprintf(stderr, "ilinux: %s is %u-bit; the panel is RGBA8888\n", fb_path, var.bits_per_pixel);
        close(fb);
        ivm_scanout_destroy(scanout);
        return -1;
    }
    map_len = fix.smem_len;
    map = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (map == MAP_FAILED) {
        perror("mmap fb");
        close(fb);
        ivm_scanout_destroy(scanout);
        return -1;
    }
    fprintf(stderr, "ilinux: %s %ux%u showing %s\n", fb_path, var.xres, var.yres, scanout_path);

    for (;;) {
        IvmFrameInfo info;
        uint32_t y, y1, width_bytes, row;
        if (!ivm_scanout_poll_frame(scanout, &seen, &info)) {
            ilinux_pause_us(1000);
            continue;
        }
        if (info.width == 0 || info.height == 0 || info.stride < info.width * 4u) continue;
        width_bytes = info.width * 4u;
        if (width_bytes > fix.line_length) width_bytes = fix.line_length;
        if ((info.flags & IVM_FLAG_PANEL_ON) == 0) {
            if (last_flags & IVM_FLAG_PANEL_ON) {
                uint32_t rows = info.height < var.yres ? info.height : var.yres;
                for (y = 0; y < rows; y++) memset(map + (size_t)y * fix.line_length, 0, width_bytes);
            }
            last_flags = info.flags;
            continue;
        }
        last_flags = info.flags;
        if (info.damage_h == 0 || info.damage_w == 0) continue;
        y = info.damage_y;
        y1 = info.damage_y + info.damage_h;
        if (y >= info.height) continue;
        if (y1 > info.height) y1 = info.height;
        if (y1 > var.yres) y1 = var.yres;
        for (row = y; row < y1; row++) {
            size_t off = (size_t)row * fix.line_length;
            if (off + width_bytes > map_len) break;
            memcpy(map + off, info.pixels + (size_t)row * info.stride, width_bytes);
        }
    }
    return 0;
#endif
}
