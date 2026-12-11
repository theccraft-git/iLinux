# iLinux

iLinux is iDroid's host running on Linux, without the Android app.

`ikernel` already needs nothing from Android except the kernel. The app in `iDroid-main/app` starts that binary, feeds it the battery, and shows the panel. iLinux does those three things with Linux APIs, and it asks `ikernel` for a shared picture instead of copying full frames through the panel socket at 30 Hz.

The guest command matches `Kernel.java`:

```text
ikernel --root $HOME/root --battery-socket $HOME/battery.sock
        --refresh HZ [--guest-env CA_DISABLE_ASYNCHRONOUS=1]
        $HOME/ikernel.args... /sbin/launchd
```

`CA_DISABLE_ASYNCHRONOUS=1` is set unless `ikernel.args` contains `--gpu`, which is the same choice the app makes when the phone has no Vulkan host. `ikernel.run`, when present, replaces `/sbin/launchd`. The log is `$HOME/ikernel.log`.

`ILINUX_SCANOUT` points at the shared picture (`scanout/ivm_scanout.h`). `ILINUX_FPS` is the cap, taken from `--refresh` (10–240). The panel socket stays on port 27042.

GitHub Actions runs `scripts/build.sh` (native build, scanout tests, and an arm64 binary when `aarch64-linux-gnu-gcc` is installed).

## Boot

Prepare the firmware the way iDroid does (`fwprep`, then a home directory whose `root/sbin/launchd` exists). On arm64 Linux:

```sh
make
./ilinux boot --home /var/ivm --ikernel /usr/bin/ikernel --fb /dev/fb0 --refresh 120
```

`--fb` copies dirty rows to a 32-bit framebuffer. `--input auto` reads the touchscreen and the volume and power keys from evdev and writes them into the scanout. The battery thread talks to `ikernel`'s socket: a reading from `/sys/class/power_supply`, or a line in `--battery-state`,

```text
percent status plugged temp_decidegrees millivolts milliamps
```

or, if neither exists, a full battery so the first guest processes still see a gauge. `ikernel` waits up to two seconds for that first reading.

`ilinux present --scanout PATH --fb PATH` is the display on its own.

## What changed in ikernel

`kernel/hostlink.cpp` publishes the picture when `ILINUX_SCANOUT` is set, and it reads touches from that file. The publish path is not capped at 30 Hz. Nothing in that path runs when the variable is unset, apart from one uncontended lock around the existing frame copy so the panel client and the scanout cannot scan at the same time.

The on-disk layout is `protocol/ivm_scanout.h`. `protocol/test_scanout.c` checks dirty rows and the input ring.
