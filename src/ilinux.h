/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ILINUX_H
#define ILINUX_H

/* Blocks, showing the scanout on a framebuffer device. 0 if the device closes. */
int ilinux_present(const char* scanout_path, const char* fb_path);

/*
 * Writes ikernel's battery records to the Unix socket it listens on.
 * state_path may be NULL. supply may be NULL (sysfs BAT0 / BAT1 / battery).
 */
int ilinux_battery(const char* socket_path, const char* supply, const char* state_path);

/* Reads evdev and pushes touches and keys into the scanout. device NULL or "auto" picks one. */
int ilinux_evdev(const char* scanout_path, const char* device);

#endif
