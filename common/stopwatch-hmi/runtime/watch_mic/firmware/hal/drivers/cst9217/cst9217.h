/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <hal/touch_contacts.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

class Cst9217 {
public:
    struct Point {
        int id     = -1;
        uint16_t x = 0;
        uint16_t y = 0;
    };

    Cst9217() = default;
    ~Cst9217();
    Cst9217(const Cst9217&)            = delete;
    Cst9217& operator=(const Cst9217&) = delete;

    bool begin(i2c_master_bus_handle_t bus, gpio_num_t interrupt_pin);
    bool read(Point& point, input::TouchContacts& contacts);

private:
    i2c_master_dev_handle_t _device = nullptr;
    gpio_num_t _interrupt_pin       = GPIO_NUM_NC;
    std::atomic<bool> _report_ready{true};
    Point _point;
    input::TouchContacts _contacts{};
    bool _wait_for_release = false;

    static void on_report_ready(void* context);
    bool attach_interrupt(gpio_num_t pin);
    void update_point(const uint8_t* report);
    bool set_mode(uint8_t mode);
    bool read_register(uint16_t reg, uint8_t* data, size_t size);
    bool identify();
};
