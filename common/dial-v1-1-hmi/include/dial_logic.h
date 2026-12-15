#pragma once
#include <algorithm>
#include <cstdint>
#include <cmath>

namespace dial_logic {

class ClickClassifier {
 public:
  enum Result { NONE, SINGLE, DOUBLE };
  Result press(uint32_t now) {
    if (pending_ && uint32_t(now - stamp_) <= 300) { pending_ = false; return DOUBLE; }
    bool previous = pending_;
    pending_ = true; stamp_ = now;
    return previous ? SINGLE : NONE;
  }
  Result poll(uint32_t now) {
    if (pending_ && uint32_t(now - stamp_) > 300) { pending_ = false; return SINGLE; }
    return NONE;
  }
  void reset() { pending_ = false; }
 private:
  bool pending_{};
  uint32_t stamp_{};
};

inline float temperature_from_slider(int percent, float low, float high, float step) {
  if (step <= 0) step = 1;
  return std::clamp(low + std::round((high - low) * std::clamp(percent, 0, 100) / 100.0f / step) * step, low, high);
}

inline int fan_index_from_slider(int percent, int count) {
  return count < 2 ? 0 : std::lround(std::clamp(percent, 0, 100) * (count - 1) / 100.0f);
}

// Debounce recorded edge timestamps, even when both edges were queued while
// the consumer was busy. A held button emits exactly one press.
class ButtonDebouncer {
 public:
  explicit ButtonDebouncer(bool initially_down = false) : stable_(initially_down), candidate_(initially_down) {}
  bool settle(uint32_t now) {
    if (stable_ == candidate_ || uint32_t(now - since_) < 12) return false;
    stable_ = candidate_;
    return stable_;
  }
  bool edge(bool down, uint32_t timestamp) {
    bool pressed = settle(timestamp);
    if (candidate_ != down) { candidate_ = down; since_ = timestamp; }
    return pressed;
  }
 private:
  bool stable_{}, candidate_{};
  uint32_t since_{};
};

inline void copy_center_crop_tile(uint16_t *destination, int side, int source_width, int source_height,
                                  const uint16_t *tile, int tile_x, int tile_y, int tile_stride,
                                  int tile_width, int tile_height) {
  const int crop = std::min(source_width, source_height);
  const int offset_x = (source_width - crop) / 2;
  const int offset_y = (source_height - crop) / 2;
  for (int y = 0; y < side; ++y) {
    int source_y = offset_y + y * crop / side;
    if (source_y < tile_y || source_y >= tile_y + tile_height) continue;
    auto *row = destination + y * side;
    for (int x = 0; x < side; ++x) {
      int source_x = offset_x + x * crop / side;
      if (source_x >= tile_x && source_x < tile_x + tile_width)
        row[x] = tile[(source_y - tile_y) * tile_stride + source_x - tile_x];
    }
  }
}

}  // namespace dial_logic
