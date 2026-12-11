/* SPDX-License-Identifier: GPL-3.0-or-later */

/* -std=c11 hides pread and ftruncate unless this is set before any header. */
#define _POSIX_C_SOURCE 200809L

#include "ivm_scanout.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

_Static_assert(sizeof(IvmScanoutHeader) == IVM_HEADER_BYTES, "scanout header");
_Static_assert(sizeof(IvmInputEvent) == IVM_EVENT_BYTES, "input event");
_Static_assert(offsetof(IvmScanoutHeader, pixels_offset) == 64, "pixels_offset alignment");
_Static_assert(IVM_PIXELS_OFFSET == 3200, "pixel offset");

struct IvmScanout {
    IvmScanoutHeader* hdr;
    IvmInputEvent* inputs;
    uint8_t* pixels;
    uint8_t* base;
    size_t map_bytes;
    uint32_t max_w;
    uint32_t max_h;
    int fd;
    int owns_memory;
    uint8_t* prev;
    size_t prev_bytes;
    uint32_t prev_w;
    uint32_t prev_h;
    uint32_t prev_flags;
    uint32_t prev_hz;
    int have_prev;
};

static uint32_t load_acq(uint32_t* p) {
    return atomic_load_explicit((atomic_uint*)p, memory_order_acquire);
}

static void store_rel(uint32_t* p, uint32_t v) {
    atomic_store_explicit((atomic_uint*)p, v, memory_order_release);
}

static uint32_t load_rlx(uint32_t* p) {
    return atomic_load_explicit((atomic_uint*)p, memory_order_relaxed);
}

static size_t map_size(uint32_t max_w, uint32_t max_h) {
    return (size_t)IVM_PIXELS_OFFSET + (size_t)max_w * max_h * 4u;
}

static void bind_pointers(IvmScanout* s) {
    s->hdr = (IvmScanoutHeader*)s->base;
    s->inputs = (IvmInputEvent*)(s->base + IVM_INPUT_OFFSET);
    s->pixels = s->base + IVM_PIXELS_OFFSET;
}

static void init_header(IvmScanout* s) {
    memset(s->base, 0, s->map_bytes);
    s->hdr->magic = IVM_SCANOUT_MAGIC;
    s->hdr->version = IVM_SCANOUT_VERSION;
    s->hdr->format = IVM_FORMAT_RGBA8888;
    s->hdr->pixels_offset = IVM_PIXELS_OFFSET;
    s->hdr->pixels_capacity = (uint64_t)s->max_w * s->max_h * 4u;
}

static IvmScanout* alloc_scanout(uint8_t* base, size_t bytes, uint32_t max_w, uint32_t max_h, int fd,
                                 int owns_memory) {
    IvmScanout* s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->base = base;
    s->map_bytes = bytes;
    s->max_w = max_w;
    s->max_h = max_h;
    s->fd = fd;
    s->owns_memory = owns_memory;
    bind_pointers(s);
    return s;
}

int ivm_scanout_create_memory(IvmScanout** out, uint32_t max_w, uint32_t max_h) {
    size_t bytes;
    uint8_t* base;
    IvmScanout* s;
    if (!out || max_w == 0 || max_h == 0 || max_w > 8192 || max_h > 8192) return -1;
    bytes = map_size(max_w, max_h);
    base = calloc(1, bytes);
    if (!base) return -1;
    s = alloc_scanout(base, bytes, max_w, max_h, -1, 1);
    if (!s) {
        free(base);
        return -1;
    }
    init_header(s);
    *out = s;
    return 0;
}

#if !defined(_WIN32)
static int map_fd(IvmScanout** out, int fd, size_t bytes, uint32_t max_w, uint32_t max_h, int init) {
    uint8_t* base = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    IvmScanout* s;
    if (base == MAP_FAILED) {
        close(fd);
        return -1;
    }
    s = alloc_scanout(base, bytes, max_w, max_h, fd, 0);
    if (!s) {
        munmap(base, bytes);
        close(fd);
        return -1;
    }
    if (init) init_header(s);
    *out = s;
    return 0;
}

int ivm_scanout_create(IvmScanout** out, const char* path, uint32_t max_w, uint32_t max_h) {
    size_t bytes;
    int fd;
    if (!out || !path || max_w == 0 || max_h == 0 || max_w > 8192 || max_h > 8192) return -1;
    bytes = map_size(max_w, max_h);
    fd = open(path, O_RDWR | O_CREAT, 0600);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)bytes) != 0) {
        close(fd);
        return -1;
    }
    return map_fd(out, fd, bytes, max_w, max_h, 1);
}

int ivm_scanout_open(IvmScanout** out, const char* path) {
    struct stat st;
    int fd;
    IvmScanoutHeader hdr;
    ssize_t n;
    uint32_t max_w;
    uint32_t max_h;
    if (!out || !path) return -1;
    fd = open(path, O_RDWR);
    if (fd < 0) return -1;
    n = pread(fd, &hdr, sizeof hdr, 0);
    if (n != (ssize_t)sizeof hdr || hdr.magic != IVM_SCANOUT_MAGIC || hdr.version != IVM_SCANOUT_VERSION ||
        hdr.pixels_offset != IVM_PIXELS_OFFSET || hdr.pixels_capacity < 4) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)(hdr.pixels_offset + hdr.pixels_capacity)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    max_w = 1;
    max_h = (uint32_t)(hdr.pixels_capacity / 4u);
    if (max_h == 0 || max_h > 8192 * 8192) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    return map_fd(out, fd, (size_t)st.st_size, max_w, max_h, 0);
}
#else
int ivm_scanout_create(IvmScanout** out, const char* path, uint32_t max_w, uint32_t max_h) {
    (void)out;
    (void)path;
    (void)max_w;
    (void)max_h;
    return -1;
}

int ivm_scanout_open(IvmScanout** out, const char* path) {
    (void)out;
    (void)path;
    return -1;
}
#endif

void ivm_scanout_destroy(IvmScanout* scanout) {
    if (!scanout) return;
    free(scanout->prev);
#if !defined(_WIN32)
    if (scanout->fd >= 0) {
        munmap(scanout->base, scanout->map_bytes);
        close(scanout->fd);
    } else
#endif
        if (scanout->owns_memory) free(scanout->base);
    free(scanout);
}

static int bump(IvmScanout* s, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t flags,
                uint32_t refresh_hz, uint32_t y0, uint32_t y1) {
    uint32_t stride = width * 4u;
    uint32_t seq;
    if (y1 > y0) {
        size_t off = (size_t)y0 * stride;
        size_t n = (size_t)(y1 - y0) * stride;
        memcpy(s->pixels + off, rgba + off, n);
        memcpy(s->prev + off, rgba + off, n);
    }
    s->prev_w = width;
    s->prev_h = height;
    s->prev_flags = flags;
    s->prev_hz = refresh_hz;
    s->have_prev = 1;
    s->hdr->width = width;
    s->hdr->height = height;
    s->hdr->stride = stride;
    s->hdr->format = IVM_FORMAT_RGBA8888;
    s->hdr->flags = flags;
    s->hdr->refresh_hz = refresh_hz;
    s->hdr->damage_x = 0;
    s->hdr->damage_y = y0;
    s->hdr->damage_w = width;
    s->hdr->damage_h = y1 - y0;
    seq = load_rlx(&s->hdr->frame_seq) + 1u;
    if (seq == 0) seq = 1;
    store_rel(&s->hdr->frame_seq, seq);
    return 1;
}

int ivm_scanout_publish(IvmScanout* s, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t flags,
                        uint32_t refresh_hz) {
    size_t bytes;
    uint32_t stride;
    uint32_t y0;
    uint32_t y1;
    uint32_t y;
    if (!s || !rgba || width == 0 || height == 0) return -1;
    if ((uint64_t)width * height * 4u > s->hdr->pixels_capacity) return -1;
    stride = width * 4u;
    bytes = (size_t)stride * height;
    if (!s->prev || s->prev_bytes < bytes) {
        uint8_t* grown = realloc(s->prev, bytes);
        if (!grown) return -1;
        s->prev = grown;
        s->prev_bytes = bytes;
        s->have_prev = 0;
    }
    if (!s->have_prev || s->prev_w != width || s->prev_h != height) {
        memcpy(s->prev, rgba, bytes);
        return bump(s, rgba, width, height, flags, refresh_hz, 0, height);
    }
    y0 = height;
    y1 = 0;
    for (y = 0; y < height; y++) {
        if (memcmp(s->prev + (size_t)y * stride, rgba + (size_t)y * stride, stride) != 0) {
            if (y < y0) y0 = y;
            y1 = y + 1;
        }
    }
    if (y0 >= y1) {
        if (s->prev_flags == flags && s->prev_hz == refresh_hz) return 0;
        return bump(s, rgba, width, height, flags, refresh_hz, 0, 0);
    }
    return bump(s, rgba, width, height, flags, refresh_hz, y0, y1);
}

int ivm_scanout_poll_frame(const IvmScanout* s, uint32_t* seen, IvmFrameInfo* info) {
    uint32_t seq;
    if (!s || !seen || !info) return 0;
    seq = load_acq(&s->hdr->frame_seq);
    if (seq == 0 || seq == *seen) return 0;
    info->seq = seq;
    info->width = s->hdr->width;
    info->height = s->hdr->height;
    info->stride = s->hdr->stride;
    info->flags = s->hdr->flags;
    info->refresh_hz = s->hdr->refresh_hz;
    info->damage_x = s->hdr->damage_x;
    info->damage_y = s->hdr->damage_y;
    info->damage_w = s->hdr->damage_w;
    info->damage_h = s->hdr->damage_h;
    info->pixels = s->pixels;
    *seen = seq;
    return 1;
}

int ivm_scanout_push_input(IvmScanout* s, const IvmInputEvent* event) {
    uint32_t wr;
    uint32_t rd;
    IvmInputEvent* slot;
    if (!s || !event) return -1;
    wr = load_rlx(&s->hdr->input_write);
    rd = load_acq(&s->hdr->input_read);
    if (wr - rd >= IVM_INPUT_SLOTS) return -1;
    slot = &s->inputs[wr % IVM_INPUT_SLOTS];
    *slot = *event;
    slot->seq = wr + 1u;
    store_rel(&s->hdr->input_write, wr + 1u);
    return 0;
}

int ivm_scanout_pop_input(IvmScanout* s, IvmInputEvent* event) {
    uint32_t rd;
    uint32_t wr;
    if (!s || !event) return 0;
    rd = load_rlx(&s->hdr->input_read);
    wr = load_acq(&s->hdr->input_write);
    if (rd == wr) return 0;
    *event = s->inputs[rd % IVM_INPUT_SLOTS];
    store_rel(&s->hdr->input_read, rd + 1u);
    return 1;
}
