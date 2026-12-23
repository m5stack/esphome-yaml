/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include <stopwatch_board.h>
#include "hal.h"
#include <memory>
#include <mooncake_log.h>
#include <nvs_flash.h>

static std::unique_ptr<Hal> _hal_instance;
static const std::string_view _tag = "HAL";

Hal& GetHAL()
{
    if (!_hal_instance) {
        mclog::tagInfo(_tag, "creating hal instance");
        _hal_instance = std::make_unique<Hal>();
    }
    return *_hal_instance.get();
}

bool Hal::init(int port)
{
    mclog::tagInfo(_tag, "init");

    // ESPHome initializes NVS before running boot automations.
    if (!i2c_init(port)) return false;
    pmic_init();
    ioe_init();
    delay(50);
    return true;
}

void Hal::start_services()
{
    audio_init();
    imu_init();
    rtc_init();
    button_init();
    fs_init();
    wifi_init();
    input_sampler_init();
}

/* -------------------------------------------------------------------------- */
/*                                   System                                   */
/* -------------------------------------------------------------------------- */
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_mac.h>

void Hal::delay(std::uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

std::uint32_t Hal::millis()
{
    return esp_timer_get_time() / 1000;
}

void Hal::feedTheDog()
{
    vTaskDelay(1);
}

std::array<uint8_t, 6> Hal::getFactoryMac()
{
    std::array<uint8_t, 6> mac;
    esp_efuse_mac_get_default(mac.data());
    return mac;
}

std::string Hal::getFactoryMacString(std::string divider)
{
    auto mac = getFactoryMac();
    return fmt::format("{:02X}{}{:02X}{}{:02X}{}{:02X}{}{:02X}{}{:02X}", mac[0], divider, mac[1], divider, mac[2],
                       divider, mac[3], divider, mac[4], divider, mac[5]);
}

void Hal::reboot()
{
    esp_restart();
}

void Hal::factoryReset()
{
    mclog::tagInfo(_tag, "start factory reset");
    ESP_ERROR_CHECK(nvs_flash_erase());
    reboot();
}

/* -------------------------------------------------------------------------- */
/*                                     I2C                                    */
/* -------------------------------------------------------------------------- */
#include <i2c_bus.h>

bool Hal::i2c_init(int port)
{
    // The IDF i2c_bus v2 adapter reuses this port; never start a second master.
    i2c_master_bus_handle_t bus = nullptr;
    if (i2c_master_get_bus_handle(port, &bus) != ESP_OK || !bus) return false;
    i2c_config_t conf{};
    conf.mode = I2C_MODE_MASTER;
    conf.sda_io_num = static_cast<gpio_num_t>(watch_config::i2c_sda);
    conf.scl_io_num = static_cast<gpio_num_t>(watch_config::i2c_scl);
    conf.master.clk_speed = watch_config::i2c_frequency;
    _i2c_bus = i2c_bus_create(static_cast<i2c_port_t>(port), &conf);
    return _i2c_bus && i2c_bus_get_internal_bus_handle(_i2c_bus) == bus;
}

/* -------------------------------------------------------------------------- */
/*                                    Guide                                   */
/* -------------------------------------------------------------------------- */
#include "utils/settings/settings.h"

namespace {

constexpr const char* _guide_launch_count_key = "launch_count";
constexpr int _guide_show_limit               = 5;

}  // namespace

bool Hal::shouldShowGuide()
{
    Settings settings(std::string(Hal::SettingsNs), true);
    const int launch_count = settings.GetInt(_guide_launch_count_key, 0);
    if (launch_count >= _guide_show_limit) {
        mclog::tagInfo(_tag, "skip guide, launch count: {}", launch_count);
        return false;
    }

    settings.SetInt(_guide_launch_count_key, launch_count + 1);
    mclog::tagInfo(_tag, "show guide, launch count: {} -> {}", launch_count, launch_count + 1);
    return true;
}
