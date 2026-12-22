---
name: m5-ui-preview
description: Preview and review an ESPHome LVGL UI for an M5Stack display on the host, without hardware - build a host config with the sdl display (headless or windowed), stub the device entities, take screenshots with snapshot.take, convert them, and review them with the impeccable skill. Use when adding or changing an lvgl, display or UI component config, and before telling the user a UI is ready for the device.
---

# Host preview of an LVGL UI

The ESPHome `host` platform runs the firmware as a desktop program. The `sdl` display draws into a window, or
into memory with `headless: true`, and the `snapshot` component writes what is on the display to a file
(`snapshot.take`). Both are upstream since ESPHome 2026.11. SDL2 must be installed (`brew install sdl2` on
macOS, `libsdl2-dev` on Debian/Ubuntu).

## 1. Make a preview config

Put it outside the release configs (for example a scratch directory, or next to the package with a
`-preview.yaml` name that is not referenced by any factory file). It reuses the real UI files and replaces
the hardware:

```yaml
esphome:
  name: tab5-ui-preview
host:
logger:
  level: INFO

packages:
  # The real UI parts only; no board/ files, they need ESP32 hardware.
  theme: !include ../common/tab5-hmi/theme/colors-home-assistant.yaml
  fonts: !include ../common/tab5-hmi/theme/google-sans.yaml
  layout: !include ../common/tab5-hmi/ui/layout.yaml

display:
  - platform: sdl
    id: main_display          # same id the UI files use
    headless: true            # false to get a window you can click
    dimensions:
      width: 720              # the panel's real resolution and rotation
      height: 1280

lvgl:
  displays: [main_display]
```

- Use the panel's real resolution and the rotation the device ships with; a UI that fits 800x480 can still
  break at 720x1280.
- Replace hardware entities with templates of the same `id`: `sensor: template`, `text_sensor: template`,
  `switch: template` with `optimistic: true`, `globals`. Give them realistic values, including the long and
  awkward ones (long media titles, 100% and 0% battery, no network, error states).
- External UI components work on `host` only if they do not touch ESP32 APIs. Add the same
  `external_components` entries as the device config; if `esphome config` rejects one for `host`, preview
  the parts that do not depend on it and say so in the report.
- `touchscreen: platform: sdl` gives mouse input, only with a window (`headless: false`).

## 2. Drive the states and take snapshots

Put each UI state on screen, then take a picture of it. End the program when done so the run is bounded:

```yaml
script:
  - id: capture_all
    then:
      - delay: 1s
      - snapshot.take: { id: main_display, filename: idle }
      - lambda: id(phase) = 2;           # whatever switches the UI state
      - delay: 500ms
      - snapshot.take: { id: main_display, filename: listening }
      - lvgl.page.next:
      - delay: 500ms
      - snapshot.take: { id: main_display, filename: settings }
      - lambda: exit(0);

esphome:
  on_boot:
    priority: -100
    then:
      - script.execute: capture_all
```

`snapshot.take` with `frames:` and `frame_rate:` records a GIF of an animation instead of one BMP.

## 3. Build and run

```bash
.venv/bin/esphome compile <preview>.yaml > /tmp/preview-build.log 2>&1; echo rc=$?
P=<preview dir>/.esphome/build/<name>/.pioenvs/<name>/program
perl -e 'alarm shift; exec @ARGV' 60 "$P" > /tmp/preview-run.log 2>&1; echo rc=$?
grep -nE "\[E\]|\[W\]|snapshot" /tmp/preview-run.log
```

Pictures go to `<preview dir>/.esphome/snapshots/<name>/<filename>.bmp`; set `ESPHOME_SNAPSHOT_DIR` to write
them elsewhere. An existing file is not overwritten, so clear the directory between runs. Convert for viewing:

```bash
for f in <preview dir>/.esphome/snapshots/<name>/*.bmp; do sips -s format png "$f" --out "${f%.bmp}.png" >/dev/null; done   # macOS
# Linux: convert "$f" "${f%.bmp}.png"   (ImageMagick)
```

LVGL warnings in the run log (missing glyphs, objects off screen, memory) count as defects.

## 4. Review

Open each PNG (the Read tool shows images) and review it with the `impeccable` skill
(`.github/skills/impeccable`, mode Operate; this is an embedded device UI, so judge it against the device
and its viewing distance, not a web page). Check at least:

- nothing is clipped, overlapping or cut by the screen edge, in every state and with the long values;
- text is readable at the real size: contrast, font size, missing glyphs (shown as boxes or blanks);
- touch targets are at least about 48 px on touch panels;
- spacing, alignment and colours follow the config's theme (`theme/` files, MD3 tokens);
- the state shown matches the entity values you set.

Fix what one round shows, then run steps 3 and 4 again. Report which states were captured and what was
fixed. A host preview does not show the panel's colour, gamma, tearing or speed; say that, and point to the
upstream `display-test` skill for a check on the device.
