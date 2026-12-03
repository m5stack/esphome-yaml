> [!NOTE]
> This feature is based on a community contribution and has been merged to move development forward.
> Full validation within the official M5Stack ESPHome integration is still in progress, and additional testing across hardware variants is planned.

The below example was for [M5Stack Core2](https://docs.m5stack.com/en/core/core2) (SKU: K010, original version)

```yaml
substitutions:
  friendly_name: "AXP192_test" #Core2
  esphome_name: "axp192test"
  sensor_update: "10s" #Usually 60s but shortened for demo purposes

esphome:
  name: ${esphome_name}
  build_path: <Your Path>

esp32:
  board: m5stack-core2
  framework:
    type: esp-idf
  flash_size: 16MB # Need to manually override defaults so M5STACK FIRE memory is correct

psram: #Need to include this so logs will display PSRAM detected, note only 4MB detected even though 8MB exists (probably because himem not implemented)
  mode: quad
  speed: 80MHz

api:

wifi:
  networks:
    - ssid: !secret wifi_comp_ssid
      password: !secret wifi_comp_password
    - ssid: !secret wifi_home_ssid
      password: !secret wifi_home_password
    - ssid: !secret wifi_phone_ssid
      password: !secret wifi_phone_password
    - ssid: !secret wifi_bshed_ssid
      password: !secret wifi_bshed_password

# Enable logging
logger:
  logs:
    component: DEBUG 

# Define I/O: I²C and SPI
i2c:
  id: bus_internal
  sda: 21
  scl: 22
  scan: true

spi:
  clk_pin: 18
  mosi_pin: 23
  miso_pin: 38

external_components:
  - source: github://m5stack/esphome-yaml/components
    components: [ axp192 ]
    refresh: 0s

axp192:
  id: axp192_pmu
  i2c_id: bus_internal

binary_sensor:
#Extends touchscreen area to detect teh 3 extar marked 'button circles' on M5Core 2
  - platform: touchscreen
    name: Button A
    x_min: 10
    x_max: 120
    y_min: 240
    y_max: 280
    use_raw: true

  - platform: touchscreen
    name: Button B
    x_min: 130
    x_max: 200
    y_min: 240
    y_max: 280
    use_raw: true

  - platform: touchscreen
    name: Button C
    x_min: 230
    x_max: 310
    y_min: 240
    y_max: 280
    use_raw: true

sensor:
# PMU
  - platform: axp192
    update_interval: ${sensor_update}
    id: axp192_sensor
    # Optional calibration settings for battery level calculation, suggest chart your own device battery voltage and charge current to configure these
    battery_discharge_100pc_voltage: 3670 #Battery voltage level at which 100% charge is assumed (when not charging, or charging finished) in mV
    battery_discharge_0pc_voltage: 3000 #Battery voltage level at which 0% charge is assumed (when not charging, or charging finished) in mV
    battery_charge_100pc_current: 60 #Battery charge current at which 100% charge is assumed (when charging) in mA
    battery_charge_0pc_current: 420 #Battery charge current at which 0% charge is assumed (when charging) in mA
    battery_voltage:
      name: "Battery Voltage"
    usb_voltage:
      name: "USB Voltage"
    usb_current:
      name: "USB Current"
    vbus_voltage:
      name: "VBus Voltage"
    vbus_current:
      name: "VBus Current"
    internal_temperature:
      name: "Int Temp"
    battery_power:
      name: "Battery Power"
    battery_charge_current:
      name: "Batt Charge I"
    battery_discharge_current:
      name: "Batt Discharge I"
    aps_voltage:
      name: "APS Voltage"
    battery_charging:
      id: charger_connected
      name: "Battery Charging"
    battery_level:
      name: "Battery Level"
      id: battery_percent
    usb_present:
      name: "USB Supply Present"
    usb_valid:
      name: "USB Supply Valid"
    vbus_present:
      name: "VBus Supply Present"
    vbus_valid:
      name: "VBus Supply Valid"
    battery_discharging:
      name: "Battery Discharging"
    over_temperature:
      name: "Over Temperature"
    battery_connected:
      name: "Battery Connected"
    battery_in_active_mode:
      name: "Battery in Active Mode"
    low_charge_current:
      name: "Charge current less than expected"

#Some useful standard sensors
  - platform: wifi_signal # Reports the WiFi signal strength/RSSI in dB
    icon: mdi:wifi
    name: "WiFi Signal dB"
    id: wifi_signal_db
    unit_of_measurement: "dB"
    update_interval: ${sensor_update}
    entity_category: "diagnostic"
                
  - platform: uptime
    name: ${esphome_name} Uptime

text_sensor:
  - platform: wifi_info
    ssid:
      icon: mdi:wifi
      id: wifi_ssid
      name: WiFi SSID
    dns_address:
      icon: mdi:wifi
      name: WiFi DNS Address
    ip_address:
      icon: mdi:wifi
      id: wifi_ip
      name: WiFi IP Address
      entity_category: "diagnostic"
  - platform: version
    name: "Firmware Version"
    id: firmware_version

output:
  - platform: axp192
    type: range
    channel: DCDC3
    id: lcd_backlight_output
    min_voltage: 2100
    max_voltage: 3500

  - platform: axp192
    channel: DLDO3
    id: vibration_motor
    voltage: 3300

  - platform: axp192
    channel: DLDO2
    id: lcd_power
    voltage: 3000

touchscreen:
  - platform: ft63x6
    id: touch
    # reset_pin:
    #   aw9523b: aw9523b_hub
    #   number: 0
    calibration:
      x_min: 0
      x_max: 320
      y_min: 0
      y_max: 240

display:
  - platform: mipi_spi
    model: M5CORE
    dc_pin:
      number: GPIO15
      ignore_strapping_warning: true
#     reset_pin:
#       aw9523b: aw9523b_hub
#       number: 9
    cs_pin: 
      number: GPIO5
      ignore_strapping_warning: true
    data_rate: 40MHz
    invert_colors: true
    id: m5core_lcd
    show_test_card: true

light:
  - platform: monochromatic
    id: display_backlight
    name: "LCD Backlight"
    icon: "mdi:television"
    entity_category: config
    output: lcd_backlight_output
    restore_mode: ALWAYS_ON #Always want to have a backlight on when we boot up
    default_transition_length: 250ms
  - platform: binary
    name: "Vibration"
    output: vibration_motor
  - platform: binary
    name: "LCD Power"
    output: lcd_power
    restore_mode: ALWAYS_ON #Always want to have a display on when we boot up

switch:
  - platform: axp192
    led_pwr:
      name: "Green LED"
    vibration_motor:
      name: "Vibration Motor"

```

The below example is for [M5StickC PLUS](https://docs.m5stack.com/en/core/StickC-Plus) (ESP32-PICO-D4 + AXP192).

On this board the AXP192 only powers the display: DCDC3 drives the backlight brightness and DLDO2 powers the ST7789v2 panel logic. The board has no AXP192-driven LED or vibration motor switch, so these are omitted (the red status LED is wired directly to a GPIO instead).

```yaml
substitutions:
  friendly_name: "M5StickC-Plus"
  esphome_name: "m5stickc-plus"

esphome:
  name: ${esphome_name}
  friendly_name: ${friendly_name}

esp32:
  board: m5stick-c
  framework:
    type: esp-idf

logger:

api:
  encryption:
    key: ""

ota:
  - platform: esphome
    password: ""

wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password
  ap:
    ssid: "${friendly_name} Fallback Hotspot"
    password: "fallback-password"

captive_portal:

# I2C bus shared with the AXP192 PMU
i2c:
  id: bus_internal
  sda: GPIO21
  scl: GPIO22
  scan: true

# SPI bus for the ST7789v2 display (no MISO wired)
spi:
  clk_pin: GPIO13
  mosi_pin: GPIO15

external_components:
  - source: github://m5stack/esphome-yaml/components
    components: [ axp192 ]
    refresh: 0s

axp192:
  id: axp192_pmu
  i2c_id: bus_internal

sensor:
  # PMU
  - platform: axp192
    update_interval: 60s
    id: axp192_sensor
    battery_voltage:
      name: "Battery Voltage"
    battery_level:
      name: "Battery Level"
    battery_charging:
      name: "Battery Charging"
    battery_discharging:
      name: "Battery Discharging"
    usb_voltage:
      name: "USB Voltage"
    usb_current:
      name: "USB Current"
    vbus_present:
      name: "VBus Supply Present"
    internal_temperature:
      name: "Internal Temperature"

  - platform: wifi_signal
    name: "WiFi Signal dB"
    update_interval: 60s
    entity_category: "diagnostic"

  - platform: uptime
    name: "${friendly_name} Uptime"

binary_sensor:
  - platform: gpio
    pin:
      number: GPIO37
      inverted: true
    name: "Button A"

  - platform: gpio
    pin:
      number: GPIO39
      inverted: true
    name: "Button B"

output:
  # LCD backlight brightness, driven through the AXP192 DCDC3 rail
  - platform: axp192
    type: range
    channel: DCDC3
    id: lcd_backlight_output
    min_voltage: 2500
    max_voltage: 3300

  # ST7789v2 display logic / VCI power rail
  - platform: axp192
    channel: DLDO2
    id: lcd_power
    voltage: 3000

  # Red status LED, wired directly to the ESP32 (not through the AXP192)
  - platform: ledc
    pin: GPIO10
    id: red_led_output
    inverted: true

light:
  - platform: monochromatic
    id: display_backlight
    name: "LCD Backlight"
    icon: "mdi:brightness-6"
    entity_category: config
    output: lcd_backlight_output
    restore_mode: ALWAYS_ON #Always want to have a backlight on when we boot up
    default_transition_length: 250ms

  - platform: binary
    name: "LCD Power"
    output: lcd_power
    restore_mode: ALWAYS_ON #Always want to have a display on when we boot up

  - platform: monochromatic
    name: "Red LED"
    output: red_led_output

remote_transmitter:
  - pin: GPIO9
    carrier_duty_percent: 50%

display:
  - platform: st7789v
    model: "TTGO TDisplay 135x240" # 1.14" 135x240 ST7789v2 panel used on the StickC Plus
    cs_pin: GPIO5
    dc_pin: GPIO23
    reset_pin: GPIO18
    rotation: 270
    show_test_card: true

```