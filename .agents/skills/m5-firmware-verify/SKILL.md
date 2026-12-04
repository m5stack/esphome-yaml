---
name: m5-firmware-verify
description: Verify an M5Stack ESPHome configuration before it reaches a device and after it is flashed - esphome config and compile, handling warnings, reading the generated ESP-IDF project for boot order of power, buses and devices, sdkconfig and partition checks, RAM and flash size analysis, flashing with consent, boot log review and crash decoding with addr2line. Use after writing or changing any YAML, before telling the user a config is ready, and whenever a device fails to boot or reboots.
---

# Verifying a configuration

`$SKILL` is this directory. Examples use the repo venv (`.venv/bin/esphome`); use the user's ESPHome if it is
elsewhere. Pass configs by path; the build lands in `<config dir>/.esphome/build/<name>/`. macOS has no
`timeout`; bound long commands with `perl -e 'alarm shift; exec @ARGV' <seconds> <command>`.

## 1. Validate

```bash
.venv/bin/esphome config examples/kit/stackchan-bsp.factory.yaml > /tmp/cfg.log 2>&1; echo rc=$?
grep -nE "WARNING|ERROR|deprecated" /tmp/cfg.log
```

Fix every warning that is cheap to fix: deprecated keys, a missing `min_version`, unused substitutions, a
pin used twice without `allow_other_uses`, a strapping pin. When a warning comes from an external component
and cannot be fixed from YAML, leave the code alone and draft an issue for that component's repository (the
warning text, the ESPHome version, the branch, the smallest config that shows it). Show the draft to the
user; do not file it without their agreement.

## 2. Compile

```bash
PYTHONUNBUFFERED=1 .venv/bin/esphome compile examples/kit/stackchan-bsp.factory.yaml > /tmp/build.log 2>&1; echo rc=$?
grep -nE "warning:|error:" /tmp/build.log | sort -u | head -50
tail -20 /tmp/build.log
```

Compiler warnings in YAML lambdas are yours: fix them. Warnings in external components are handled as
in step 1. Note the RAM and flash lines at the end of the log.

Only one ESP-IDF build at a time on one machine; parallel builds race over the shared tool caches.

## 3. Inspect the generated project

The build directory is a normal ESP-IDF project:

- `src/main.cpp`: every component in registration order, with its options and the YAML it came from as a
  comment.
- `src/esphome/components/`: the exact component sources that were built, including external ones.
- `sdkconfig.<name>`, `partitions.csv`, `dependencies.lock` (IDF component versions).
- `build/<name>.map`, `build/<name>.elf`, `build/firmware.factory.bin`, `build/firmware.ota.bin`.

`esphome compile --only-generate` produces `src/` without building, which is enough for steps 3a and 3b.

### 3a. Boot order (the most important check)

Wrong power-up order gives I2C NACKs, "component marked failed", brownouts and boot loops. Print the order
`Application::setup()` will use:

```bash
.venv/bin/python -I $SKILL/scripts/setup_order.py common/.esphome/build/<name>
```

It sorts components by setup priority (highest first, registration order for ties), labels `on_boot`
triggers, and marks priorities it cannot resolve with `?` (check those headers by hand). Then go through the
hardware notes from `m5-yaml-authoring` and confirm for each device:

1. its bus (`BUS 1000`) comes before it;
2. the PMIC hub or IO expander that drives its supply or enable comes before it (`IO 900`);
3. the regulator, GPIO switch or `on_boot` step that turns the supply on runs before the device's `setup()`;
4. delays that the vendor code needs (inrush, reset pulse, oscillator start) are there;
5. nothing at `DATA` or earlier waits on Wi-Fi or the API.

Read the `setup()` of a device whose order matters in `src/esphome/components/<name>/` to see what it
touches on the bus and whether it retries or marks itself failed. Say in the report which supplies and
enables you checked.

### 3b. sdkconfig and partitions

Check that the PSRAM mode and speed, flash size and mode, and CPU frequency match the hardware, and that the
`sdkconfig_options` from the YAML landed in `sdkconfig.<name>` (a misspelled option is dropped silently):

```bash
grep -E "CONFIG_SPIRAM_MODE|CONFIG_ESPTOOLPY_FLASHSIZE=|CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=" common/.esphome/build/<name>/sdkconfig.<name>
cat common/.esphome/build/<name>/partitions.csv
```

The app must fit its OTA slot with room for growth; flag it when less than about 10% is free.

### 3c. Memory

```bash
.venv/bin/esphome analyze-memory <config>.yaml            # RAM and flash per component
P=$(grep '^PYTHON:' common/.esphome/build/<name>/build/CMakeCache.txt | cut -d= -f2)
"$P" -m esp_idf_size common/.esphome/build/<name>/build/<name>.map            # totals
"$P" -m esp_idf_size --archives common/.esphome/build/<name>/build/<name>.map # per library
"$P" -m esp_idf_size --diff <old>.map <new>.map                              # against the last build
```

Keep internal SRAM (`D/IRAM`) low on boards with Wi-Fi, BLE and audio; they need contiguous internal blocks
at run time. Typical savings: lower `logger: level` in release builds, fonts with only the needed glyphs and
`bpp`, LVGL buffers and images in PSRAM, components that are not needed removed, `CONFIG_SPIRAM_*` options
that move rodata and Bluetooth or mbedTLS buffers to PSRAM (only where the board has PSRAM and the comment in
the YAML says why). Report the before and after numbers with the commit they were measured on.

## 4. Hand-off and flashing

When steps 1 to 3 pass, tell the user the config is ready for a hardware test and give the commands:

```bash
.venv/bin/esphome run <config>.yaml --device /dev/cu.usbmodemXXXX      # first flash over USB
.venv/bin/esphome upload <config>.yaml --device <name>.local           # OTA afterwards
```

or the image `build/firmware.factory.bin` for https://web.esphome.io.

Flash only after the user agrees in this session, and only to the port they named or confirmed. List ports
with `ls /dev/cu.usb*` (macOS) or `ls /dev/ttyACM* /dev/ttyUSB*` (Linux), and check the port is free first
(`lsof <port>`); a serial monitor or another session may hold it. Follow the port and capture rules of the
upstream `hardware-test` skill (one bounded capture per port, stop it before flashing).

## 5. Boot log

Capture a bounded boot log after flashing:

```bash
PYTHONUNBUFFERED=1 perl -e 'alarm shift; exec @ARGV' 60 .venv/bin/esphome logs <config>.yaml --device <port> > /tmp/boot.log 2>&1
grep -nE "\[E\]|\[W\]|failed|Guru Meditation|abort\(\)|Backtrace|rst:|Brownout|task_wdt" /tmp/boot.log
```

No error is "probably harmless". For each `[E]`/`[W]` and each component marked failed, find the cause:
wrong address or pin (schematic), device not powered yet (step 3a), bus speed, a missing delay. Fix it, then
build and flash again with the user's agreement. A log that ends in a reboot loop is a failure even if the
device comes up later.

## 6. Crashes and boot loops

`esphome logs` decodes backtraces when it has the build. To decode by hand, use the `addr2line` of the
toolchain that built the image; the build records its path:

```bash
B=common/.esphome/build/<name>/build
A2L=$(grep '^CMAKE_ADDR2LINE' $B/CMakeCache.txt | cut -d= -f2)
"$A2L" -pfiaC -e $B/<name>.elf 0x420a1b2c 0x4037f9e0 ...   # the addresses from "Backtrace:"
```

RISC-V chips (C3, C6, P4) print `MEPC`/`RA` and a stack dump instead of a backtrace; decode `MEPC` and `RA`.
Map each frame back to a component or YAML lambda (the lambda's file and line are in `src/main.cpp`), fix the
cause, and verify again from step 1. A reset reason of `rst:0xf (BROWNOUT_RST)` or a power-off by the PMIC
points to inrush on a rail switched on too early or too fast: go back to step 3a.

## Report

State what ran (commands, ESPHome version, commit), the result of each step, remaining warnings with their
owner, the RAM/flash numbers, and anything not checked (for example "not flashed: no device connected").
