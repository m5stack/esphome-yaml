// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>

namespace stopwatch {
void init_board();
inline std::atomic<bool> button_a{false};
inline std::atomic<bool> button_b{false};
}  // namespace stopwatch

// Fixed wiring for the shared M5PM1/M5IOE1, ES8311 and CO5300 HAL.
namespace watch_config {
inline constexpr int outputs_primary_address = 0x4F;
inline constexpr int outputs_secondary_address = 0x6F;
inline constexpr int outputs_amplifier_pin = 14;
inline constexpr int i2c_sda = 47;
inline constexpr int i2c_scl = 48;
inline constexpr int i2c_frequency = 100000;
inline constexpr int i2s_mclk = 18;
inline constexpr int i2s_bclk = 17;
inline constexpr int i2s_data_in = 16;
inline constexpr int i2s_lrclk = 15;
inline constexpr int i2s_data_out = 21;
inline constexpr int display_clk = 40;
inline constexpr int display_data0 = 41;
inline constexpr int display_data1 = 42;
inline constexpr int display_data2 = 46;
inline constexpr int display_data3 = 45;
inline constexpr int display_cs = 39;
inline constexpr int display_te = 38;
inline constexpr int display_frequency = 80000000;
inline constexpr int touch_interrupt_pin = 13;
inline constexpr int touch_sample_interval = 8;
inline constexpr int touch_max_age = 50;
}  // namespace watch_config
