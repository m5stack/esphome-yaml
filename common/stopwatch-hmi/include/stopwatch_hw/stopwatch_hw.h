// SPDX-License-Identifier: MIT
#pragma once
#include "esphome/components/display/display.h"
#include "esphome/components/touchscreen/touchscreen.h"

namespace esphome::stopwatch_hw {
class Panel final : public display::Display {
 public:
  float get_setup_priority() const override { return 780; }
  void setup() override;
  void update() override {}
  display::DisplayType get_display_type() override { return display::DISPLAY_TYPE_COLOR; }
  void draw_pixel_at(int x, int y, Color color) override;
 protected:
  int get_width_internal() override;
  int get_height_internal() override;
  void draw_pixels_internal(int x, int y, int w, int h, const uint8_t *data, display::ColorBitness bitness,
                            bool big_endian, int x_offset, int y_offset, int x_pad) override;
 private:
  bool in_frame_{false}, swap_{false};
};
class Touch final : public touchscreen::Touchscreen {
 public:
  float get_setup_priority() const override { return 770; }
  void setup() override;
 protected:
  void update_touches() override;
};
}  // namespace esphome::stopwatch_hw
