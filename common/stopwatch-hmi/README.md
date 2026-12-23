# M5Stack StopWatch HMI

Build with ESPHome Device Builder **2026.12.2**, ESP-IDF 5.5.6, ESP32-S3 (16 MB flash, octal PSRAM). The factory HAL owns the Wi-Fi portal, buttons, RTC, display and shared audio hardware. Do not add another `wifi:`, `lvgl:` or I2S driver. Connect to the M5StopWatch hotspot to provision Wi-Fi; add the device in Home Assistant and configure the entity IDs there. HA supplies local time and timezone.

Use `examples/hmi/stopwatch-hmi.factory.yaml` as a remote package. The first build requires GitHub, Google Fonts and the Espressif component registry. The renderer builds the PNG atlas and Google Fonts into flash at compile time. `glyphs.json` selects code points for each size. The optional GB2312 level-one set is for HA replies and song metadata. No local font installation is needed.

The external component uses ESPHome's font loader and native ESP-IDF generator. The compatibility changes for network ownership and voice cancellation apply only to the generated build tree. Revalidate these hooks before upgrading ESPHome. The component installs `partitions.csv` instead of ESPHome's default table to preserve the 0x20000/0x510000 OTA slots and factory FAT volume. Use a full flash when migrating from a different layout.

For an upstream release, change `stopwatch_repo` to `m5stack/esphome-yaml` and `stopwatch_ref` to `main` in the base package. Change the package URL/ref and image override together in the consumer configuration after the files are merged upstream. Do not mix branches.
