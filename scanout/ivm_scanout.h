/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Shared framebuffer between ikernel (iOS's picture) and the display.
 *
 * One file, mapped by the process that draws and the process that shows it:
 *
 *   [IvmScanoutHeader 128 bytes]
 *   [IvmInputEvent × IVM_INPUT_SLOTS]
 *   [RGBA8888 pixels, row-major]
 *
 * frame_seq is 0 until the first picture. The writer fills the pixels and the
 * damage fields, then release-stores frame_seq. The reader acquire-loads
 * frame_seq and only then reads the rest.
 *
 * Input goes the other way. input_write and input_read are monotonic counters.
 * The slot is inputs[n % IVM_INPUT_SLOTS]. A push release-stores input_write
 * after the slot is filled. A pop acquire-loads input_write, copies the slot,
 * then release-stores input_read.
 */
#ifndef IVM_SCANOUT_H
#define IVM_SCANOUT_H

#include <stddef.h>
#include <stdint.h>

#define IVM_SCANOUT_MAGIC 0x43535649u /* 'IVSC' little-endian */
#define IVM_SCANOUT_VERSION 1u
#define IVM_FORMAT_RGBA8888 1u
#define IVM_FLAG_PANEL_ON 1u

#define IVM_INPUT_TOUCH 1u
#define IVM_INPUT_KEY 2u
#define IVM_INPUT_SENSOR 3u
#define IVM_INPUT_SLOTS 64u

#define IVM_HEADER_BYTES 128u
#define IVM_EVENT_BYTES 48u
#define IVM_INPUT_OFFSET IVM_HEADER_BYTES
#define IVM_PIXELS_OFFSET (IVM_INPUT_OFFSET + IVM_INPUT_SLOTS * IVM_EVENT_BYTES)

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IvmScanoutHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    uint32_t frame_seq;
    uint32_t flags;
    uint32_t refresh_hz;
    uint32_t damage_x;
    uint32_t damage_y;
    uint32_t damage_w;
    uint32_t damage_h;
    uint32_t input_write;
    uint32_t input_read;
    uint32_t reserved0;
    uint64_t pixels_offset;
    uint64_t pixels_capacity;
    uint8_t pad[48];
} IvmScanoutHeader;

typedef struct IvmInputEvent {
    uint32_t seq;
    uint32_t kind;
    uint32_t a;
    uint32_t b;
    float x;
    float y;
    float z;
    float w;
    uint64_t time_ns;
    uint32_t reserved0;
    uint32_t reserved1;
} IvmInputEvent;

typedef struct IvmFrameInfo {
    uint32_t seq;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t flags;
    uint32_t refresh_hz;
    uint32_t damage_x;
    uint32_t damage_y;
    uint32_t damage_w;
    uint32_t damage_h;
    const uint8_t* pixels;
} IvmFrameInfo;

typedef struct IvmScanout IvmScanout;

/* Heap mapping, for tests and for a host that already holds the bytes. */
int ivm_scanout_create_memory(IvmScanout** out, uint32_t max_w, uint32_t max_h);

/* Create or replace a file mapping. POSIX only; -1 elsewhere. */
int ivm_scanout_create(IvmScanout** out, const char* path, uint32_t max_w, uint32_t max_h);

/* Map a file a publisher already created. POSIX only; -1 if it is not ready. */
int ivm_scanout_open(IvmScanout** out, const char* path);

void ivm_scanout_destroy(IvmScanout* scanout);

/*
 * Copy rgba (width * height * 4, tightly packed) into the mapping.
 * Returns 1 if a new seq was published, 0 if the picture and flags match
 * what was published last, -1 on a bad size.
 */
int ivm_scanout_publish(IvmScanout* scanout, const uint8_t* rgba, uint32_t width, uint32_t height,
                        uint32_t flags, uint32_t refresh_hz);

/* 1 when *seen changes, 0 when it does not. pixels points into the mapping. */
int ivm_scanout_poll_frame(const IvmScanout* scanout, uint32_t* seen, IvmFrameInfo* info);

/* 0 queued, -1 if the ring is full. */
int ivm_scanout_push_input(IvmScanout* scanout, const IvmInputEvent* event);

/* 1 copied, 0 empty. */
int ivm_scanout_pop_input(IvmScanout* scanout, IvmInputEvent* event);

#ifdef __cplusplus
}
#endif

#endif
