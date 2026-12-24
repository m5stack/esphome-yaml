// SPDX-License-Identifier: MIT
#pragma once
#include "esphome/components/stopwatch_hw/stopwatch_hw.h"

namespace stopwatch_hmi {

template<typename Bus> inline void init(Bus *bus, stopwatch::Amplifier amplifier) {
  if (!bus->is_failed()) stopwatch::init_board(bus->get_port(), amplifier);
}

template<typename Display, typename Ui> inline void launch(Display *display, Ui *ui) {
  if (display->is_failed() || ui->is_failed() || !stopwatch::ready()) return;
  stopwatch::start_ui(ui->get_screen_active());
}

template<typename Points> inline void update_touch(const Points &points) {
  if (!points.empty() && points[0].state == esphome::touchscreen::STATE_UPDATED)
    stopwatch::touch(points[0].x, points[0].y);
}

}  // namespace stopwatch_hmi
