#include "../include/dial_logic.h"
#include <cassert>
#include <vector>
#include <iostream>

void test_button() {
  using dial_logic::ButtonDebouncer;
  ButtonDebouncer b;
  assert(!b.edge(true, 100));
  assert(!b.edge(false, 102)); // contact bounce
  assert(!b.edge(true, 105));
  assert(!b.settle(116));
  assert(b.settle(117));
  assert(!b.settle(1000)); // long hold is one press
  assert(!b.edge(false, 1010));
  assert(!b.settle(1022));
  assert(!b.edge(true, 1050));
  assert(b.edge(false, 1080)); // delayed consumer still catches complete short tap
  assert(!b.settle(1092));
  assert(!b.edge(true, 1200));
  assert(!b.edge(false, 1205)); // shorter than debounce is rejected
  assert(!b.settle(1220));
  ButtonDebouncer wrap;
  assert(!wrap.edge(true, 0xFFFFFFF8));
  assert(wrap.settle(8)); // timer rollover
}

void test_crop(int width, int height, int side) {
  std::vector<uint16_t> output(side * side + 2, 0xFFFF);
  std::vector<uint16_t> source(width * height);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) source[y * width + x] = (y * 97 + x) % 65535;
  for (int y = 0; y < height; y += 16) {
    for (int x = 0; x < width; x += 32) {
      int valid = std::min(32, width - x), rows = std::min(16, height - y);
      std::vector<uint16_t> tile(32 * rows, 0xDEAD);
      for (int row = 0; row < rows; ++row)
        for (int col = 0; col < valid; ++col) tile[row * 32 + col] = source[(y + row) * width + x + col];
      dial_logic::copy_center_crop_tile(output.data() + 1, side, width, height,
                                       tile.data(), x, y, 32, valid, rows);
    }
  }
  int crop = std::min(width, height);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x)
      assert(output[1 + y * side + x] ==
             source[((height - crop) / 2 + y * crop / side) * width + (width - crop) / 2 + x * crop / side]);
  assert(output.front() == 0xFFFF && output.back() == 0xFFFF);
}

int main() {
  using Click = dial_logic::ClickClassifier;
  Click clicks;
  assert(clicks.press(100) == Click::NONE);
  assert(clicks.poll(400) == Click::NONE);
  assert(clicks.poll(401) == Click::SINGLE);
  assert(clicks.press(500) == Click::NONE);
  assert(clicks.press(800) == Click::DOUBLE);
  assert(clicks.poll(1200) == Click::NONE);
  assert(clicks.press(1300) == Click::NONE);
  assert(clicks.press(1700) == Click::SINGLE);
  assert(clicks.poll(2001) == Click::SINGLE);
  assert(clicks.press(0xFFFFFFF0) == Click::NONE);
  assert(clicks.press(20) == Click::DOUBLE);
  assert(clicks.press(100) == Click::NONE);
  clicks.reset();
  assert(clicks.poll(900) == Click::NONE);

  assert(dial_logic::temperature_from_slider(0, 16, 30, .5f) == 16);
  assert(dial_logic::temperature_from_slider(100, 16, 30, .5f) == 30);
  assert(dial_logic::temperature_from_slider(51, 16, 30, .5f) == 23);
  assert(dial_logic::temperature_from_slider(0, 18, 30, 1) == 18);
  assert(dial_logic::temperature_from_slider(50, 16, 30, 0) == 23);
  for (int count : {0, 1, 2, 3, 5}) {
    assert(dial_logic::fan_index_from_slider(0, count) == 0);
    assert(dial_logic::fan_index_from_slider(100, count) == std::max(count - 1, 0));
    for (int p = 0; p <= 100; ++p) {
      int idx = dial_logic::fan_index_from_slider(p, count);
      assert(idx >= 0 && idx <= std::max(count - 1, 0));
    }
  }
  test_button();
  for (int side : {128, 160, 240}) {
    test_crop(240, 135, side);
    test_crop(135, 240, side);
    test_crop(241, 239, side);
    test_crop(640, 360, side);
    test_crop(240, 240, side);
  }
  std::cout << "PASS: slider temperature quantization/fan modes; button bounce/short tap/long hold/rollover; 15 tiled crop cases\n";
}
