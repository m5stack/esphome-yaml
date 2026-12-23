/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "cst9217.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {

constexpr uint8_t Address       = 0x5A;
constexpr int TimeoutMs         = 12;
constexpr uint8_t ReportMarker  = 0xAB;
constexpr uint8_t ActiveContact = 0x06;
constexpr int MaxContacts       = 2;
constexpr int TouchSize         = 466;

}  // namespace

Cst9217::~Cst9217()
{
    if (_interrupt_pin != GPIO_NUM_NC) gpio_isr_handler_remove(_interrupt_pin);
    if (_device) i2c_master_bus_rm_device(_device);
}

bool Cst9217::begin(i2c_master_bus_handle_t bus, gpio_num_t interrupt_pin)
{
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address  = Address;
    config.scl_speed_hz    = 100000;
    if (i2c_master_bus_add_device(bus, &config, &_device) != ESP_OK) return false;

    for (int retry = 0; retry < 3; ++retry) {
        if (i2c_master_probe(bus, Address, TimeoutMs) == ESP_OK && identify() && set_mode(0x09)) {
            vTaskDelay(pdMS_TO_TICKS(5));
            return attach_interrupt(interrupt_pin);
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }

    i2c_master_bus_rm_device(_device);
    _device = nullptr;
    return false;
}

bool Cst9217::attach_interrupt(gpio_num_t pin)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << pin,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_NEGEDGE,
    };
    if (gpio_config(&config) != ESP_OK) return false;
    const auto service = gpio_install_isr_service(0);
    if (service != ESP_OK && service != ESP_ERR_INVALID_STATE) return false;
    if (gpio_isr_handler_add(pin, on_report_ready, this) != ESP_OK) return false;

    _interrupt_pin = pin;
    return true;
}

void Cst9217::on_report_ready(void* context)
{
    static_cast<Cst9217*>(context)->_report_ready.store(true, std::memory_order_relaxed);
}

bool Cst9217::identify()
{
    if (!set_mode(0x01)) return false;
    vTaskDelay(pdMS_TO_TICKS(10));

    uint8_t data[4];
    if (!read_register(0xD1FC, data, sizeof(data)) || data[2] != 0xCA || data[3] != 0xCA) return false;
    return read_register(0xD204, data, sizeof(data)) && data[2] == 0x17 && data[3] == 0x92;
}

bool Cst9217::read(Point& point, input::TouchContacts& contacts)
{
    point    = _point;
    contacts = _contacts;
    // The interrupt announces a fresh report. Keep the last contact between reports.
    if (!_report_ready.exchange(false, std::memory_order_relaxed) && gpio_get_level(_interrupt_pin) != 0) return true;

    uint8_t data[15];
    if (!read_register(0xD000, data, sizeof(data))) {
        _report_ready.store(true, std::memory_order_relaxed);
        return false;
    }
    if (data[6] != ReportMarker || data[0] == ReportMarker) return true;

    const uint8_t ack[] = {0xD0, 0x00, ReportMarker};
    if (i2c_master_transmit(_device, ack, sizeof(ack), TimeoutMs) != ESP_OK) {
        _report_ready.store(true, std::memory_order_relaxed);
        return false;
    }

    update_point(data);
    point    = _point;
    contacts = _contacts;
    return true;
}

void Cst9217::update_point(const uint8_t* report)
{
    _contacts = {};
    Point first;
    Point primary;
    const int slots = report[5] & 0x7F;
    for (int slot = 0; slot < slots && slot < MaxContacts; ++slot) {
        // The first contact is followed by the count and marker before the second contact.
        const auto* contact = &report[slot == 0 ? 0 : 7];
        const int id        = contact[0] >> 4;
        if ((contact[0] & 0x0F) != ActiveContact || id >= MaxContacts) continue;
        if (_contacts[id].active()) continue;

        const uint16_t x = (contact[1] << 4) | (contact[3] >> 4);
        const uint16_t y = (contact[2] << 4) | (contact[3] & 0x0F);
        if (x >= TouchSize || y >= TouchSize) continue;

        _contacts[id] = {x, y};
        if (id == _point.id) primary = {id, x, y};
        if (first.id < 0) first = {id, x, y};
    }

    if (primary.id >= 0) {
        _point = primary;
        return;
    }

    // End the gesture when the primary lifts and wait for all contacts to lift.
    if (first.id < 0) {
        _wait_for_release = false;
    } else if (_point.id >= 0) {
        _wait_for_release = true;
    }
    _point = _wait_for_release ? Point{} : first;
}

bool Cst9217::set_mode(uint8_t mode)
{
    const uint8_t command[] = {0xD1, mode};
    return i2c_master_transmit(_device, command, sizeof(command), TimeoutMs) == ESP_OK;
}

bool Cst9217::read_register(uint16_t reg, uint8_t* data, size_t size)
{
    const uint8_t address[] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg)};
    return i2c_master_transmit_receive(_device, address, sizeof(address), data, size, TimeoutMs) == ESP_OK;
}
