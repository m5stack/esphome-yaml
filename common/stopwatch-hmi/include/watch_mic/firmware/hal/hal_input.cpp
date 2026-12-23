/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include <stopwatch_board.h>
#include "hal.h"
#include <algorithm>
#include <freertos/task.h>
#include <mooncake_log.h>
#include <sdkconfig.h>

namespace {

constexpr uint32_t TouchMaxAgeMs       = watch_config::touch_max_age;
constexpr uint32_t InputPollIntervalMs = watch_config::touch_sample_interval;

}  // namespace

void Hal::input_sampler_init()
{
    const auto entry              = [](void* context) { static_cast<Hal*>(context)->input_sampler_loop(); };
    // UI runs on core 0, independent of the task that initialized the HAL.
    const BaseType_t sampler_core = configNUMBER_OF_CORES == 2 ? 1 : tskNO_AFFINITY;
    if (xTaskCreatePinnedToCore(entry, "input_sampler", 4096, this, 2, nullptr, sampler_core) != pdPASS) {
        _input_fallback.store(true, std::memory_order_release);
        mclog::tagError("HAL-Input", "sampler start failed, using synchronous input");
        return;
    }

}

void Hal::input_sampler_loop()
{
    constexpr auto interval = std::max<TickType_t>(1, pdMS_TO_TICKS(InputPollIntervalMs));
    for (;;) {
        TouchSample sample;
        sample.valid      = sample_touch(sample);
        sample.sampled_at = millis();

        portENTER_CRITICAL(&_input_lock);
        _touch_sample = sample;
        portEXIT_CRITICAL(&_input_lock);

        if (_imu_requested.exchange(false, std::memory_order_relaxed)) {
            sample_imu();
        }
        vTaskDelay(interval);
    }
}

Hal::TouchSample Hal::touch_snapshot()
{
    portENTER_CRITICAL(&_input_lock);
    const auto sample = _touch_sample;
    portEXIT_CRITICAL(&_input_lock);
    return sample;
}

Hal::TouchPoint Hal::getTouchPoint()
{
    return current_touch_sample().point;
}

input::TouchContacts Hal::getTouchContacts()
{
    return current_touch_sample().contacts;
}

Hal::TouchSample Hal::current_touch_sample()
{
    if (_input_fallback.load(std::memory_order_acquire)) {
        TouchSample sample;
        return sample_touch(sample) ? sample : TouchSample{};
    }

    const auto sample = touch_snapshot();
    return sample.valid && millis() - sample.sampled_at <= TouchMaxAgeMs ? sample : TouchSample{};
}

void Hal::updateImuData()
{
    if (_input_fallback.load(std::memory_order_acquire)) {
        sample_imu();
    } else {
        _imu_requested.store(true, std::memory_order_relaxed);
    }
}

Hal::ImuData Hal::getImuData() const
{
    portENTER_CRITICAL(&_input_lock);
    const auto sample = _imu_data;
    portEXIT_CRITICAL(&_input_lock);
    return sample;
}
