---
name: m5-yaml-authoring
description: Write or change an ESPHome YAML configuration for an M5Stack device - read the schematic and vendor code, pick upstream or fork components, lay out the package under common/ and the factory file under examples/, order the power-up, use interrupts, write short lambdas with ESPHome helpers, and plan an LVGL UI. Use when adding a device, adding hardware to a config, or editing YAML under common/, examples/ or configs/.
---

# Writing M5Stack device configurations

Load `m5-firmware-context` first if the ESPHome version or the component sources are not known yet.

## 1. Read the hardware

From the product page and schematic, write down before any YAML:

- the SoC variant, flash size and PSRAM type (quad or octal; it sets `psram: mode`);
- every bus with its pins, and every device on it with its address;
- every power path: PMIC rails, load switches, expander pins that gate a supply, the 5 V bus/boost;
- every enable, reset and interrupt line, and which chip drives it (SoC GPIO, expander, PMIC);
- audio clocking (I2S/TDM, MCLK source, who is master).

Then read how the vendor firmware brings the board up (M5Unified `Power_Class::begin()`, the device's
UserDemo). Note the order and any delays it uses, and why when the code says.

If the schematic and an existing config disagree, trust the schematic and point it out.

## 2. Pick components

For each device, in this order: the installed ESPHome release, then a fork branch (`m5-firmware-context`),
then another pinned external source the repo already uses. Check that the component supports the SoC and
the framework (`esp-idf` is the default for ESP32 in this repo).

Prefer configuration of an existing component over a lambda, and a lambda over a new component. A new
component belongs in the fork, not in `components/` here.

## 3. Layout

- Device package: `common/<device>-base.yaml`, or a directory such as `common/tab5-hmi/` with
  `board/` (one file per chip or subsystem), `services/`, `ui/` and `theme/` when the config is large.
  Put tunables in `substitutions:` at the top with a comment each.
- Factory/user file: `examples/<category>/<device>.factory.yaml` includes the package and adds
  `esphome.project` (`name: m5stack.<device>`, `version: <ESPHome release>`), `dashboard_import`
  (`github://m5stack/esphome-yaml/common/<file>.yaml@main`), `improv_serial`, `improv_ble` and the Wi-Fi /
  BLE hand-off. Copy an existing factory file of the same kind.
- `esphome: min_version` is the release you verified with. `name_add_mac_suffix: true` for anything a user
  may own two of.

## 4. Power-up order

Most M5Stack boot loops and "device not found at 0x.." errors are order problems. ESPHome runs `setup()` by
priority, highest first (`esphome/core/component.h`):

`BUS 1000` > `IO 900` (PMIC hub, IO expanders) > `HARDWARE 800` (regulators, GPIO switches, expander pins) >
`DATA 600` (sensors, codecs, displays, the default) > `PROCESSOR 400` > `WIFI 250` > `AFTER_WIFI 200` >
`AFTER_CONNECTION 100` > `LATE -100`. Equal priorities keep the YAML order.

- A rail or enable that a device needs must be on before that device's `setup()`. Use the PMIC
  `regulator:` platform or a `switch: gpio` with `restore_mode: ALWAYS_ON`, both at HARDWARE.
- Something that must run between two levels goes in an `on_boot` with an explicit `priority:` and a comment
  naming what runs before and after it (see `common/stackchan-voice-assistant-base.yaml`).
- Inrush and settle times from the vendor code become a `delay:` or a component option, with the reason.
- Only set `setup_priority:` on a component when the order cannot be had otherwise, and say why.

Check the real order after `esphome compile --only-generate` with `m5-firmware-verify`.

## 5. Interrupts instead of polling

If the schematic wires an interrupt line (touch controllers, IMUs, expanders, PMIC IRQ, NFC), configure it
(`interrupt_pin:`, expander interrupt support, `binary_sensor: gpio`) and lengthen or drop
`update_interval`. On a shared expander, one interrupt pin on the hub serves all its inputs. Polling at short
intervals on a shared I2C bus slows every other device on it.

## 6. Lambdas

- Use actions, conditions and templates first; use a lambda for logic that YAML cannot express.
- Keep them short. Use `esphome/core/helpers.h`: `clamp`, `remap`, `lerp`, `parse_number<T>`,
  `str_sprintf`, `str_equals_case_insensitive`, `fnv1_hash`, `random_float`. Use `id(x)` for components and
  globals.
- C++20 (`gnu++20`): `if (auto *p = ...; p != nullptr)`, `constexpr`, structured bindings, `std::clamp`,
  `std::string_view` are all fine.
- No heap allocation in lambdas that run repeatedly (`interval`, `on_value`, display lambdas): no growing
  `std::string` or `std::vector` per call. Format into a fixed `char buf[N]` with `snprintf`. The upstream
  `embedded-memory` skill explains why.
- Do not block: no `delay()` or busy loops. Use `delay:` actions, `script` with `mode:`, or `wait_until`.
- Log with a tag: `ESP_LOGI("tag", "...")`.

## 7. Displays and UI

- With enough flash and PSRAM, build the UI with `lvgl:`. Put fonts and images in PSRAM-backed buffers as
  the component allows, and use `bpp: 4` fonts with only the glyphs you need (`glyphs:` or `glyphsets:`).
- Ask the user whether to use the Material Design 3 widgets from `feat-md3-widget`
  (`material_design3`). They give a modern look but add flash; mention the cost.
- Keep the UI driven by Home Assistant entities and local state, not by polling in display lambdas.
- Bind widgets to entities with the patterns in `m5-ui-ha-binding` (one-way updates, `lvgl` entity
  platforms, loop-free two-way bindings).
- Make a host preview of every UI and review its snapshots with `m5-ui-preview` before flashing.

## 8. Home Assistant

- Entities a user should see get a `name:`; tuning and diagnostics get `entity_category: config` or
  `diagnostic`; internal helpers get `internal: true`.
- Use `device_class`, `state_class` and units so Home Assistant shows them correctly.
- Expose actions under `api: actions:` with typed variables, named `<device>_<verb>`.

When the YAML is written, run `m5-firmware-verify`.
