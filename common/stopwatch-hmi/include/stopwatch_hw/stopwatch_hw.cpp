// SPDX-License-Identifier: MIT
#include "stopwatch_hw.h"
#include <stopwatch_board.h>
#include <hal/hal.h>
#include <lvgl.h>

namespace esphome::stopwatch_hw {
int Panel::get_width_internal() { return watch_config::display_width; }
int Panel::get_height_internal() { return watch_config::display_height; }
void Panel::setup() {
  if (!stopwatch::ready()) return mark_failed();
  GetHAL().display_init();
}
void Panel::draw_pixel_at(int x, int y, Color color) {
  if (!is_failed()) GetHAL().getDisplay().drawPixel(x, y, (color.r << 16) | (color.g << 8) | color.b);
}
void Panel::draw_pixels_internal(int x, int y, int w, int h, const uint8_t *data, display::ColorBitness bitness,
                                 bool big_endian, int xo, int yo, int pad) {
  if (is_failed() || bitness != display::COLOR_BITNESS_565 || !data) return;
  auto &hal = GetHAL();
  auto &lcd = hal.getDisplay();
  if (!in_frame_) {
    swap_ = lcd.getSwapBytes();
    hal.beginDisplayFrame();
    lcd.setSwapBytes(!big_endian);
    in_frame_ = true;
  }
  const int stride = w + xo + pad;
  auto pixels = reinterpret_cast<const uint16_t *>(data) + yo * stride + xo;
  if (stride == w) lcd.pushImage(x, y, w, h, pixels);
  else for (int row = 0; row < h; ++row) lcd.pushImage(x, y + row, w, 1, pixels + row * stride);
  if (lv_display_flush_is_last(lv_display_get_default())) {
    hal.presentDisplayFrame();
    lcd.setSwapBytes(swap_);
    in_frame_ = false;
  }
}
void Touch::setup() {
  if (!stopwatch::ready()) return mark_failed();
  GetHAL().touchpad_init();
  set_calibration(0, watch_config::display_width - 1, 0, watch_config::display_height - 1);
}
void Touch::update_touches() {
  const auto point = GetHAL().getTouchPoint();
  if (point.num > 0) add_raw_touch_position_(0, point.x, point.y);
}
}  // namespace esphome::stopwatch_hw
