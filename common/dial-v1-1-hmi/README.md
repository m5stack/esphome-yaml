# M5Dial v1.1 ESPHome LVGL HMI

[Chinese guide](README_CN.md)

A 240x240 round touchscreen and rotary Home Assistant controller. Pages: Settings, Light, Fan, AC, Music and Camera, plus the digital screensaver. Hardware uses ft63x6 touch, RTC, backlight and buzzer. NFC, Sendspin and Music Wizard are not included.

## Configuration

Use ESPHome 2026.11.3 for initial validation. A Home Assistant version supporting keyless ESPHome provisioning is required; the exact minimum HA version and physical pairing remain to be verified.

- Shared package: common/dial-v1-1-hmi/dial-v1-1-hmi-base.yaml
- Factory entry: examples/hmi/dial-v1-1-hmi.factory.yaml
- board/: hardware and startup; services/: API, OTA, networking, bindings and diagnostics.
- ui/: settings, timers and LVGL surface; theme/: images and fonts.
- include/dial_ui.h: page layouts and interaction.

Keep the directory structure: resource paths resolve relative to their declaring module. The Noto Sans SC font is distributed under fonts/OFL.txt. Icons are supplied artwork from the original project; their redistribution permission must be confirmed before submitting upstream.

## Clean-device installation from the fork

Push the project to the test branch first. In Device Builder replace the generated device YAML with:

```yaml
packages:
  dial:
    url: https://github.com/allen1279960730/esphome-yaml
    ref: feat/dial-v1-1-hmi
    files:
      - examples/hmi/dial-v1-1-hmi.factory.yaml
    refresh: 0s
```

Remove wizard-generated static API keys, Wi-Fi credentials and OTA passwords for this factory-flow test. Validate and compile. Download the complete factory image, erase the test device after backing up anything needed, and flash the factory image at 0x0 over USB. Erasure destroys saved Wi-Fi, bindings and keys. Never flash the OTA application image at 0x0.

Connect to the open M5Dial-V1.1 AP, visit http://192.168.4.1 and configure Wi-Fi. Add the device in Home Assistant within the 15-minute provisioning window; compatible HA provisions a per-device key, which is persisted. If HA only asks for an existing key, capture its version and logs instead of inventing a key. Power-cycle to retry an expired provisioning window.

Enable HA action permission. Configure light.*, fan.*, climate.*, media_player.* and camera.* entity IDs, plus the HA root URL for camera access. Music source helper is optional. An input_boolean is not a light entity.

## Controls

Rotate/swipe on the menu, single-click to enter, double-click to leave detail pages. Light/Fan: toggle and adjust percentage. Music: play/pause and volume. AC: power toggle, touch mode selection, rotary adjustment. Settings: single-click to edit, rotate to change, single-click to finish. Camera single-click is inactive.

## Credentials and updates

Public YAML contains no fixed API key or OTA password. The first controller provisions and stores the API key. ESPHome 2026.11.3 OTA can authenticate using the runtime API key. Builder and HA are separate clients: do not assume Builder already knows HA's key. Use Builder credential support, or the same actual key in a private local configuration if required by that Builder version. Never commit it or generate an unrelated replacement. USB recovery does not count as successful OTA validation.

Verify remote compilation, factory flashing, Wi-Fi, first pairing, power-cycle persistence, all controls/camera and authenticated OTA on hardware. Local compilation alone does not prove these flows. Only the clean-device installation path is supported by this release; no migration from previous fixed-key firmware is claimed.
