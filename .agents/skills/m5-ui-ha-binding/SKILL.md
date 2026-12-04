---
name: m5-ui-ha-binding
description: Bind LVGL widgets on an M5Stack display to ESPHome and Home Assistant entities - how the native API and aioesphomeapi carry states, commands and Home Assistant actions; homeassistant import and control platforms; one-way updates with lvgl.*.update; two-way bindings with the lvgl sensor, binary_sensor, number, switch, select and text platforms; loop-free patterns for values controlled from both sides such as a backlight; internal template entities for UI-only actions; what belongs on the device and what belongs in a Home Assistant automation; the "Allow the device to perform Home Assistant actions" option. Use when a UI widget shows or changes an entity, when a device controls or reads another Home Assistant entity, or when adding api actions, homeassistant.action calls or on_* automations to a config with a display.
---

# Binding UI widgets to entities

Facts below are from ESPHome 2026.11.0 (`$E` = `.venv/lib/python3.12/site-packages/esphome`) and Home Assistant
core `homeassistant/components/esphome`. Check them again in the installed release when it is newer.

## 1. How the device and Home Assistant talk

The `api:` component is a TCP server on port 6053 that speaks protobuf messages, encrypted with Noise when
`api: encryption: key:` is set. Home Assistant's ESPHome integration is the client; it uses the Python library
[aioesphomeapi](https://github.com/esphome/aioesphomeapi) (`APIClient`), one connection per device. The messages
are declared in `$E/components/api/api.proto`.

| Direction | Messages | What it does |
|---|---|---|
| HA → device | `ListEntitiesRequest` → `ListEntities*Response`, `ListEntitiesDoneResponse` | HA learns the device's entities (all that are not `internal: true`) |
| device → HA | `SubscribeStatesRequest`, then `SensorStateResponse`, `LightStateResponse`, ... | the device pushes every state change |
| HA → device | `LightCommandRequest`, `SwitchCommandRequest`, `NumberCommandRequest`, ... | a user changes a device entity in HA |
| device → HA | `SubscribeHomeAssistantStateResponse`, then HA sends `HomeAssistantStateResponse` | the device asks for HA entity states it imports (`platform: homeassistant`) |
| device → HA | `HomeassistantActionRequest` (optional `HomeassistantActionResponse`) | the device calls a HA action or fires an event |
| HA → device | `ExecuteServiceRequest` | HA calls a user action declared under `api: actions:` |

So a device entity is controlled from HA without any extra YAML, and HA data reaches the device only through
`homeassistant` platforms or `api: actions:`.

### The "allow actions" option

Home Assistant stores the option `allow_service_calls` per device (`homeassistant/components/esphome/const.py`).
New devices start with it off. While it is off, HA rejects every `HomeassistantActionRequest` that calls an
action, logs `Service call ... rejected`, and raises a repair issue. That covers `homeassistant.action` and all
`homeassistant` control platforms (`switch`, `light`, `number`, `select`, `text`, `button`; their C++ calls
`send_homeassistant_action`). Importing states (`homeassistant` sensor, binary_sensor, text_sensor) does not
need it.

When a config controls another HA entity or calls a HA action, tell the user to turn it on:

> Settings → Devices & services → ESPHome → *the device* → the cog (⚙) at the top right → tick
> **Allow the device to perform Home Assistant actions**.

### Talking to a device or gateway from the agent

aioesphomeapi (installed with ESPHome: `aioesphomeapi-logs`, `aioesphomeapi-discover`, or a short Python
script with `APIClient(host, 6053, None, noise_psk=...)` → `connect(login=True)` →
`device_info_and_list_entities()`) can list a real device's entities and states, which helps to find object
ids and check a binding. It talks to devices on the user's network and needs the device's encryption key.
**Ask the user first**, every session, naming the host you will connect to and what you will do (read only,
or press or set something). Do not scan the network, do not send commands the user did not ask for, and never
print the key. Without consent, work from the YAML and ask the user for the entity ids.

## 2. Where automation runs

The device exposes entities and does the small things that must work without Home Assistant or must be
instant: updating its own UI, a button press that turns on its own light, a screen timeout, a safety cut-off.
Anything that involves several devices, schedules, presence, conditions on other entities or user policy
belongs in a Home Assistant automation, script or blueprint triggered by the device's entities or events. A
device-side lambda that grows into a state machine about other entities is a sign it should move to HA.

If the user asks for logic that belongs in HA, write the device side (entities, an `esphome.*` event or an
internal button) and give them the HA automation YAML to add.

## 3. Getting HA data onto the screen (one way)

Import the entity, then update the widget from the import's trigger:

```yaml
sensor:
  - platform: homeassistant
    id: room_temperature
    entity_id: sensor.room_temperature   # attribute: <name> for an attribute instead of the state
    on_value:
      - lvgl.label.update:
          id: stat_temperature_text
          text:
            format: "%.1f °C"
            args: [x]
```

(`common/tab5-hmi/ui/bindings.yaml` does exactly this.) Imports are `internal: true` by default, so they do not
show up in HA a second time. `text_sensor` imports give `x` as `std::string`; `binary_sensor` as `bool`.

- Use the widget's own update action (`lvgl.label.update`, `lvgl.slider.update`, `lvgl.arc.update`,
  `lvgl.bar.update`, `lvgl.indicator.update`, ...). `lvgl.widget.update` only sets generic properties.
- `text:` takes a string, `!lambda`, `{format: ..., args: [...]}` (printf), or `{time_format: ..., time: <id>}`.
  Prefer `format`/`args` to building `std::string` in a lambda.
- There is no direct widget-to-entity binding in the widget schema; it is always "entity trigger → update
  action".
- Device entities work the same way (`common/pm2_5-air-quality-kit-base.yaml`: SHT3x `on_value` →
  `lvgl.indicator.update` and `lvgl.label.update`).

## 4. Widgets that are entities (two way)

The `lvgl` entity platforms turn a widget into an ESPHome entity, which HA then shows and controls like any
other entity:

| Platform | Widget kinds | Direction | Keys besides the entity keys |
|---|---|---|---|
| `binary_sensor: lvgl` | any | widget → HA | `widget`, `state: PRESSED` or `CHECKED` |
| `sensor: lvgl` | slider, arc, spinbox, ... | widget → HA | `widget`, `trigger` |
| `text_sensor: lvgl` | label, textarea | widget → HA | `widget` |
| `number: lvgl` | slider, arc, spinbox | both | `widget`, `trigger`, `animated`, `restore_value` |
| `switch: lvgl` | switch, checkbox, button with `checkable` | both | `widget` |
| `select: lvgl` | dropdown, roller | both | `widget`, `animated`, `restore_value` |
| `text: lvgl` | textarea | both | `widget` |
| `light: lvgl` | `led` widget only | HA → widget | `widget` (an on-screen LED, not a backlight) |

```yaml
number:
  - platform: lvgl
    widget: volume_slider
    name: Volume
    trigger: on_release      # publish when the finger lifts, not on every step
```

`trigger` is `on_value` (default), `on_change`, `on_update` or `on_release`. `update_on_release` was removed in
2026.11; use `trigger: on_release`. Add `internal: true` when the entity is only there to give the widget an id
that other YAML can use.

To bind a widget to an entity that lives in HA (not on the device), pair a `homeassistant` control platform
with the widget: the import keeps the widget in sync, the widget's trigger calls the control entity.

```yaml
switch:
  - platform: homeassistant          # needs "allow actions"
    id: ha_fan
    entity_id: switch.fan
    on_turn_on:  [lvgl.widget.update: {id: fan_sw, state: {checked: true}}]
    on_turn_off: [lvgl.widget.update: {id: fan_sw, state: {checked: false}}]

lvgl:
  widgets:
    - switch:
        id: fan_sw
        on_change:
          - if:
              condition: {lambda: return x;}
              then: [switch.turn_on: ha_fan]
              else: [switch.turn_off: ha_fan]
```

`homeassistant` control platforms in 2026.11: `switch` (also fan, light, input_boolean, automation, ...),
`light`, `number` (number, input_number), `select`, `text`, `button`.

## 5. Values controlled from both sides

The backlight is the common case: HA shows a `light`, the screen has a slider, both must agree. The rule that
keeps it loop-free:

- **user → entity**: the widget's `on_change` (LVGL `VALUE_CHANGED`, only from touch) or `on_release`;
- **entity → widget**: the entity's `on_state`/`on_value` calls `lvgl.<widget>.update`.

`lvgl.<widget>.update` sends ESPHome's own update event, which fires `on_value` and `on_update` but **not**
`on_change` (`$E/components/lvgl/automation.py`, `update_to_code`; `schemas.py`, `TRIGGER_EVENT_MAP`). So if
the user → entity side uses `on_value`, every update from HA calls the light again and the two sides fight.

```yaml
light:
  - platform: monochromatic
    id: backlight
    name: Backlight
    output: backlight_pwm
    on_state:
      - lvgl.slider.update:
          id: backlight_slider
          value: !lambda |-
            float v = 0.0f;
            if (id(backlight).remote_values.is_on())
              id(backlight).remote_values.as_brightness(&v);
            return v * 100.0f;

lvgl:
  widgets:
    - slider:
        id: backlight_slider
        min_value: 0
        max_value: 100
        on_change:
          - if:
              condition: {lambda: return x <= 0;}
              then: [light.turn_off: backlight]
              else:
                - light.turn_on:
                    id: backlight
                    brightness: !lambda return x / 100.0f;
```

Checked on the host (2026.11.0): `light.turn_on` to 40% made the slider log `on_value 40` and no `on_change`,
so the light was not called back. `light.on_state` passes no `x`; read `remote_values` (the target) rather
than `current_values` (mid-transition). This shape compiles; keep it.

Same idea for a HA entity: `homeassistant` import or control entity `on_value` → `lvgl.*.update`, widget
`on_change`/`on_release` → `homeassistant.action` or the control entity. Use `on_release` for sliders that
drive HA, so a drag sends one action instead of dozens.

## 6. UI-only actions: internal template entities

An action the screen needs but HA does not (start a scene from a tile, cycle a mode, reset a page) can be a
template entity with `internal: true`: it has an id, can be used from several widgets and scripts, and does not
add clutter in HA.

```yaml
button:
  - platform: template
    id: ui_movie_scene
    internal: true
    on_press:
      - homeassistant.action:          # needs "allow actions"
          action: scene.turn_on
          data:
            entity_id: scene.movie

lvgl:
  widgets:
    - button:
        on_click: [button.press: ui_movie_scene]
```

| Entity | Needs | Widget calls it with |
|---|---|---|
| `button: template` | `on_press` | `button.press: <id>` |
| `number: template` | `min_value`, `max_value`, `step`, and `optimistic: true` or `set_action` (`x` float) | `number.set: {id, value}` |
| `select: template` | `options`, and `optimistic: true` or `set_action` (`x` string) | `select.set: {id, option}` / `select.set_index: {id, index}` |
| `switch: template` | `optimistic: true` or `turn_on_action`/`turn_off_action` | `switch.turn_on/turn_off/toggle` |
| `text: template` | `optimistic: true` or `set_action` (`x` string) | `text.set: {id, value}` |

`set_action` alone does not publish the new value; add `optimistic: true` when the entity should report it.
For one widget calling one action, put the action in the widget's `on_click` instead; the template entity
earns its place when the action is shared or needs a state. Drop `internal: true` (and give it a `name` and
an `entity_category`) only when HA should be able to trigger it too.

## 7. Actions toward Home Assistant

- `homeassistant.action` with `action:` (the old `homeassistant.service` / `service:` still validates in
  2026.11; write `action`). `data:` values are rendered on the device (`!lambda` allowed); `data_template:` with
  `variables:` is rendered by HA as Jinja. `capture_response: true` with `on_success` reads the result.
- `homeassistant.event` with `event: esphome.<name>` lets a HA automation react to the device without the
  device knowing what to do. Prefer an event (or a device entity HA watches) over a hard-coded action when the
  reaction is the user's policy.
- `api: actions:` exposes typed actions HA can call (`<device>_<verb>`, for example
  `stackchan_set_emotion` in `common/stackchan-voice-assistant-base.yaml`).

## 8. Check

1. `m5-firmware-verify` steps 1 and 2.
2. `m5-ui-preview`: on `host`, replace `homeassistant` imports with template entities of the same id and
   drive them from a script, so each widget state is captured; take a snapshot after each change and check
   that no `on_change` fired from a programmatic update (log it while testing).
3. Tell the user which HA entity ids the config expects (they are often substitutions) and whether "Allow the
   device to perform Home Assistant actions" must be on.
4. With the user's consent, read the device's entity list with aioesphomeapi to confirm the names HA will see.
