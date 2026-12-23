# M5Stack StopWatch HMI

Build with ESPHome Device Builder **2026.12.2**, ESP-IDF 5.5.6, ESP32-S3 (16 MB flash, octal PSRAM). The factory HAL owns the Wi-Fi portal, buttons, RTC, display and shared audio hardware. Do not add another `wifi:`, `lvgl:` or I2S driver. Connect to the M5StopWatch hotspot to provision Wi-Fi; add the device in Home Assistant and configure the entity IDs there. HA supplies local time and timezone.

Use `examples/hmi/stopwatch-hmi.factory.yaml` as a remote package. The first build requires GitHub, Google Fonts and the Espressif component registry. The renderer builds the PNG atlas and Google Fonts into flash at compile time. `theme/fonts.yaml` selects code points for each size. The optional GB2312 level-one set is for HA replies and song metadata. No local font installation is needed.

The external component uses ESPHome's font loader and native ESP-IDF generator. The compatibility changes for network ownership and voice cancellation apply only to the generated build tree. Revalidate these hooks before upgrading ESPHome. The component installs `board/partitions.csv` instead of ESPHome's default table to preserve the 0x20000/0x510000 OTA slots and factory FAT volume. Use a full flash when migrating from a different layout.

For an upstream release, change `stopwatch_repo` to `m5stack/esphome-yaml` and `stopwatch_ref` to `main` in the base package. Change the package URL/ref and image override together in the consumer configuration after the files are merged upstream. Do not mix branches.

## Package map

- `board/`: ESP32-S3, PSRAM, partition layout, I2C, expander outputs, QSPI panel, touch, A/B buttons, ES8311 audio and HA-to-RTC synchronization.
- `services/`: factory logging, native API and provisioning, entity bindings, camera pacing, Sendspin music and Assist.
- `theme/`: remote artwork, startup audio, Google Fonts and per-size glyphs.
- `ui/`: launcher labels, key guide, saved settings defaults and the HA polling interval.
- `include/watch_mic/`: ESPHome adapter, build scripts and native `firmware/` sources. The HAL uses the validated board values in the generated `watch_config.h`. Only the HAL initializes these peripherals. The original display and input tasks do not use a rotary encoder or a second LVGL instance.
