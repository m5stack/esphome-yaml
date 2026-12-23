// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>

namespace stopwatch {
using Amplifier = void (*)(bool);
inline Amplifier set_amplifier = nullptr;
void init_board(int port, Amplifier pa);
void start_services();
bool ready();
inline std::atomic<bool> button_a{false};
inline std::atomic<bool> button_b{false};
}  // namespace stopwatch

#include <watch_hardware.h>
#include <watch_panel.h>
#include <watch_touch.h>
