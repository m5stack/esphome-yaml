// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstdint>

#include "esphome/components/lvgl/lvgl_esphome.h"
namespace stopwatch {
void start_ui(lv_obj_t *surface);
void tick(esphome::lvgl::LvglComponent *lvgl, lv_obj_t *label, lv_obj_t *dot, lv_obj_t *clock, lv_obj_t *progress);
void touch(int x, int y);
void release();
// The UI loop alone persists settings, including changes from HA.
inline std::atomic<int> screen_off{3};
inline std::atomic<int> screensaver{0};

template<typename Select, typename Value>
inline void set_delay(Select *select, const Value &value, std::atomic<int> &target) {
    if (auto index = select->index_of(value.c_str())) target.store(*index);
}
}  // namespace stopwatch
