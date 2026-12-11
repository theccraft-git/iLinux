# SPDX-License-Identifier: GPL-3.0-or-later
# scanout/ is the framebuffer protocol, kept in this repository so it builds alone.
CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -O2 -Iscanout -D_POSIX_C_SOURCE=200809L
LDFLAGS ?= -pthread

SRCS = src/ilinux.c src/present.c src/battery.c src/evdev.c scanout/ivm_scanout.c

.PHONY: all test clean

all: ilinux

ilinux: $(SRCS)
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(LDFLAGS)

test: scanout/test_scanout
	./scanout/test_scanout

scanout/test_scanout: scanout/test_scanout.c scanout/ivm_scanout.c scanout/ivm_scanout.h
	$(CC) $(CFLAGS) -o $@ scanout/test_scanout.c scanout/ivm_scanout.c

clean:
	rm -f ilinux scanout/test_scanout
