#!/bin/sh
# Build iLinux from the root of the iLinux repository.
set -eu
cd "$(dirname "$0")/.."

# While this tree still sits next to the shared protocol, the vendored copy must match it.
if [ -f ../protocol/ivm_scanout.c ]; then
    cmp -s scanout/ivm_scanout.c ../protocol/ivm_scanout.c
    cmp -s scanout/ivm_scanout.h ../protocol/ivm_scanout.h
    cmp -s scanout/test_scanout.c ../protocol/test_scanout.c
fi

make test
make
cp -f ilinux ilinux-native

if command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
    make clean
    make CC=aarch64-linux-gnu-gcc
    mv -f ilinux ilinux-aarch64
    mv -f ilinux-native ilinux
elif [ "${REQUIRE_ARM64:-}" = 1 ]; then
    echo "aarch64-linux-gnu-gcc is required" >&2
    exit 1
fi
