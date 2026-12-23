// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstdint>

namespace stopwatch {
void start_ui();
// The display task alone persists settings, including changes from HA.
inline std::atomic<int> screen_off{3};
inline std::atomic<int> screensaver{0};

template<typename Select, typename Value>
inline void set_delay(Select *select, const Value &value, std::atomic<int> &target) {
    if (auto index = select->index_of(value.c_str())) target.store(*index);
}
}  // namespace stopwatch

namespace watch_config {
inline constexpr uint32_t camera_frame_interval = 33;
inline constexpr uint32_t camera_stale_timeout = 7000;
inline constexpr uint32_t guide_duration = 5000;
inline constexpr const char *labels[] = {
    "HA Bot", "Music", "Settings", "Light", "AC", "Camera", "Fan", "Alarm", "Stopwatch"
};
}  // namespace watch_config
