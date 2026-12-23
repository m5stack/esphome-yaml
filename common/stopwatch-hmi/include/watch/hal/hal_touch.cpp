/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include <stopwatch_board.h>
#include "hal.h"
#include "drivers/cst820/cst820.h"
#include "drivers/cst9217/cst9217.h"
#include <memory>
#include <mooncake_log.h>
#include <string_view>
#include <utility>

namespace {

constexpr std::string_view Tag         = "HAL-Touch";
constexpr gpio_num_t TouchInterruptPin = static_cast<gpio_num_t>(watch_config::touch_interrupt_pin);
std::unique_ptr<Cst820> cst820;
std::unique_ptr<Cst9217> cst9217;

}  // namespace

void Hal::touchpad_init()
{
    ioe_tp_reset();
    const auto bus = i2c_bus_get_internal_bus_handle(_i2c_bus);

    auto legacy = std::make_unique<Cst820>();
    if (legacy->begin(bus)) {
        cst820 = std::move(legacy);
        mclog::tagInfo(Tag, "CST820 detected");
        return;
    }
    legacy.reset();

    auto v11 = std::make_unique<Cst9217>();
    if (v11->begin(bus, TouchInterruptPin)) {
        cst9217 = std::move(v11);
        mclog::tagInfo(Tag, "CST9217 detected");
        return;
    }

    mclog::tagError(Tag, "no supported touch controller found");
}

bool Hal::supportsMultiTouch() const
{
    return static_cast<bool>(cst9217);
}

bool Hal::sample_touch(TouchSample& sample)
{
    if (cst820) {
        if (!cst820->read()) return false;
        const int count = cst820->getFingerNum();
        if (count > 0) sample.point = {count, cst820->getX(), cst820->getY()};
        return true;
    }

    Cst9217::Point contact;
    if (!cst9217 || !cst9217->read(contact, sample.contacts)) return false;
    if (contact.id >= 0) sample.point = {1, contact.x, contact.y};
    return true;
}
