# M5Stack ESPHome configurations: guide for AI agents

This file is for any coding agent (Claude Code reads it as `CLAUDE.md`, Codex and others read `AGENTS.md`).
The goal of work in this repository is an ESPHome firmware for an M5Stack device that is correct for the
hardware, uses what ESPHome already offers, and works with Home Assistant on the first flash.

Skills live in `.agents/skills/` (Claude Code sees the same folder through `.claude/skills`). Load the one
that matches the step you are on:

| Step | Skill |
|---|---|
| Set up ESPHome, read the upstream agent skills, find which fork branch has a component | `m5-firmware-context` |
| Read the hardware, choose components, write the YAML and lambdas | `m5-yaml-authoring` |
| `esphome config` / `compile`, warnings, boot order, memory, flashing, boot logs, crash decoding | `m5-firmware-verify` |
| Render an LVGL UI on the host, take snapshots and review them | `m5-ui-preview` |
| Bind UI widgets to device and Home Assistant entities, HA actions, what runs on the device vs in HA | `m5-ui-ha-binding` |
| Move configs to a new ESPHome release | `esphome-version-upgrade` |

## What is in this repository

Only the tracked configuration and component paths matter. Ignore everything matched by `.gitignore`
(`test/`, `third_party/`, `TODO`, `.esphome/`, `secrets.yaml`, ...): those are local scratch space and are
not part of the product.

- `common/`: device base packages (`*-base.yaml`, `*-satellite*.yaml`) and shared parts such as
  `common/displays/` and the split Tab5 HMI package in `common/tab5-hmi/` (`board/`, `services/`, `ui/`,
  `theme/`). Most work happens here.
- `examples/`: what users and the release build compile. `*.factory.yaml` files wrap a `common/` package
  with `esphome.project`, `dashboard_import`, Improv and the Wi-Fi/BLE provisioning hand-off. Keep that
  shape when adding a device.
- `configs/`: user-facing configs that pull a base package from GitHub.
- `components/`: **deprecated**. These local components are being removed in favour of
  [m5stack/esphome](https://github.com/m5stack/esphome). Do not add new code here, do not reference
  `components/` or `github://m5stack/esphome-yaml/components` from a new or changed config, and move a
  config you touch to the upstream or fork component (mapping in `m5-firmware-context`).
- `img/`, `micro_wake_word/`: assets referenced by released configs; keep their file names stable.

## Order of sources

1. **Hardware is the only source of truth.** The schematic, pin map and datasheets from the product page on
   https://docs.m5stack.com decide pins, I2C addresses, power rails, enable lines and interrupt lines. When a
   config, a comment, or a vendor demo disagrees with the schematic, the schematic wins; say so.
2. **Vendor software shows intent.** The M5Stack user demo for the device and libraries such as
   [M5Unified](https://github.com/m5stack/M5Unified) and [M5GFX](https://github.com/m5stack/M5GFX) show the
   power-up sequence, register settings and quirks the vendor relies on. Use them as a reference, not as code
   to port line by line.
3. **Upstream ESPHome first.** Use a component from the installed ESPHome release whenever one exists. Do not
   rewrite what ESPHome already has.
4. **Then the M5Stack fork.** Components that are not upstream yet live on per-feature branches of
   [m5stack/esphome](https://github.com/m5stack/esphome); pull them in with `external_components`, pinned to
   the branch and limited to the `components:` you need.
5. **Then other external sources** already used by this repository (for example
   `n-IA-hane/esphome-audio-stack`), pinned to a tag.
6. Only then write a new component, and propose it to the fork rather than adding it here.

Before using any component, read its documentation on https://esphome.io or, for fork components, its
`__init__.py` schema and README on the branch.

## Rules for YAML

- `esphome.min_version` is the oldest release the config was verified with. A factory config sets
  `esphome.project.version`; bump it when the config changes in a release.
- Every `external_components` entry names one branch or tag and lists only the components it supplies, with a
  short comment saying why it is needed (what is missing upstream).
- Power first: enable lines, PMIC rails and IO expanders come up before any device behind them. Check the
  generated boot order (`m5-firmware-verify`) instead of trusting priorities by eye.
- Prefer interrupt pins (`interrupt_pin`, `on_interrupt`, GPIO binary sensors) over polling when the hardware
  wires one; it frees the bus and the CPU.
- Lambdas: short, readable, C++20 (`gnu++20` is what ESPHome builds with). Use helpers from
  `esphome/core/helpers.h` (`remap`, `clamp`, `lerp`, `parse_number`, `str_sprintf`, ...) and existing actions
  before writing code. If a lambda grows beyond a few lines, it probably belongs in a component.
- Displays: on boards with enough flash and PSRAM, build the UI with LVGL. Ask the user whether to use the
  Material Design 3 widgets from the fork's `feat-md3-widget` branch.
- The device exposes entities and runs simple, local automations; multi-device logic, schedules and user
  policy belong in Home Assistant automations (`m5-ui-ha-binding`).
- Secrets only through `!secret`; never commit credentials, and never print them in logs or reports.

## Done means verified

A change is finished when, with the installed ESPHome release:

1. `esphome config` passes and every warning was either fixed or recorded (warnings inside an external
   component: report them to its repository instead of patching around them);
2. `esphome compile` passes;
3. the generated IDF project was checked: boot order of power, buses, expanders and devices; sdkconfig
   options; RAM and flash use against the previous build;
4. a UI change was rendered on the host and reviewed from a snapshot;
5. the user got the exact flash command. Flash a device only after the user agreed and the serial port is
   free; then read the boot log, and treat every error or reboot as a bug to fix (decode crashes with
   `addr2line`).

Report what was run and what the output said. If a step was skipped, say which one and why.

## ESPHome releases

ESPHome ships about once a month, often with breaking changes and deprecations. When a stable release is out,
follow `esphome-version-upgrade`: read `https://esphome.io/changelog/<version>/`, change the configs that use
the affected components, then run the verification above again.

## Writing

Comments in YAML explain why (a hardware fact, an order constraint), not what the next line does. Commit
messages and docs are in plain English.
