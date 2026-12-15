#pragma once
#include <atomic>
#include "dial_logic.h"
#include <algorithm>
#include <string>
#include <cstring>
#include <memory>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <JPEGDEC.h>

// Only this task downloads/decodes. LVGL is exclusively owned by the main loop.
// A ready frame stays immutable until the UI swaps the displayed buffer.
class DialCameraWorker {
 public:
  void start() {
    mutex_ = xSemaphoreCreateMutex();
    if (mutex_) xTaskCreatePinnedToCore(task_entry, "dial_camera", 8192, this, 1, &task_, 0);
  }
  void request(const std::string &url) {
    if (!task_) return;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (url_ != url || !active_) {
      url_ = url;
      generation_.fetch_add(1);
      active_ = true;
    }
    xSemaphoreGive(mutex_);
  }
  // Call only after the image widget has been deleted/detached.
  void stop() {
    if (!task_) return;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    active_ = false;
    generation_.fetch_add(1);
    front_.store(-1);
    ready_.store(-1);
    xSemaphoreGive(mutex_);
  }
  const lv_image_dsc_t *take_frame() {
    if (!task_ || xSemaphoreTake(mutex_, 0) != pdTRUE) return nullptr;
    int index = ready_.load();
    const lv_image_dsc_t *result = nullptr;
    if (active_ && index >= 0) {
      front_.store(index);
      ready_.store(-1);
      result = &descriptors_[index];
    }
    xSemaphoreGive(mutex_);
    return result;
  }
  uint32_t stack_free() const { return task_ ? uxTaskGetStackHighWaterMark(task_) : 0; }
  uint32_t buffer_bytes() const { return allocated_.load(); }
  int error() const { return error_.load(); }
  bool running() const { return task_ != nullptr; }

 private:
  TaskHandle_t task_{};
  SemaphoreHandle_t mutex_{};
  bool active_{};
  std::string url_;
  std::atomic<uint32_t> generation_{}, allocated_{};
  std::atomic<int> front_{-1}, ready_{-1}, error_{};
  uint16_t *pixels_[2]{};
  uint8_t *compressed_{};
  lv_image_dsc_t descriptors_[2]{};
  static constexpr size_t JPEG_CAPACITY = 48 * 1024;
  int size_{}, decode_width_{}, decode_height_{}, write_index_{};
  uint32_t decode_generation_{};

  static void task_entry(void *arg) { static_cast<DialCameraWorker *>(arg)->run(); }
  bool current(uint32_t generation) const { return generation_.load() == generation; }
  void release_buffers() {
    for (auto &buffer : pixels_) { heap_caps_free(buffer); buffer = nullptr; }
    heap_caps_free(compressed_);
    compressed_ = nullptr;
    allocated_.store(0);
    size_ = 0;
  }
  bool allocate() {
    if (pixels_[0]) return true;
    compressed_ = static_cast<uint8_t *>(heap_caps_malloc(JPEG_CAPACITY, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!compressed_) { error_.store(2); return false; }
    // Require headroom for TCP, API and UI after allocation. All options still
    // cover the full 240px panel; reduced decode resolution is reported in logs.
    for (int side : {240, 160, 128}) {
      size_t bytes = side * side * sizeof(uint16_t);
      if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < bytes * 2 + 48 * 1024) continue;
      pixels_[0] = static_cast<uint16_t *>(heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
      pixels_[1] = static_cast<uint16_t *>(heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
      if (pixels_[0] && pixels_[1]) {
        size_ = side;
        for (int i = 0; i < 2; ++i) {
          auto &d = descriptors_[i];
          d = {};
          d.header.magic = LV_IMAGE_HEADER_MAGIC;
          d.header.cf = LV_COLOR_FORMAT_RGB565;
          d.header.w = d.header.h = side;
          d.header.stride = side * 2;
          d.data_size = bytes;
          d.data = reinterpret_cast<uint8_t *>(pixels_[i]);
        }
        allocated_.store(bytes * 2 + JPEG_CAPACITY);
        ESP_LOGI("dial_camera", "Decode %dx%d; buffers %u bytes", side, side, unsigned(allocated_.load()));
        return true;
      }
      for (auto &buffer : pixels_) { heap_caps_free(buffer); buffer = nullptr; }
    }
    release_buffers();
    return false;
  }

  static int draw(JPEGDRAW *block) {
    auto *self = static_cast<DialCameraWorker *>(block->pUser);
    if (!self->current(self->decode_generation_)) return 0;
    dial_logic::copy_center_crop_tile(self->pixels_[self->write_index_], self->size_,
        self->decode_width_, self->decode_height_, block->pPixels, block->x, block->y,
        block->iWidth, block->iWidthUsed, block->iHeight);
    return 1;
  }

  bool fetch(const std::string &url, uint32_t generation) {
    esp_http_client_config_t config{};
    config.url = url.c_str();
    config.timeout_ms = 900;
    config.buffer_size = 2048;
    config.disable_auto_redirect = true;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    auto client = esp_http_client_init(&config);
    if (!client) return false;
    bool ok = esp_http_client_open(client, 0) == ESP_OK;
    int64_t content_length = ok ? esp_http_client_fetch_headers(client) : -1;
    ok = ok && current(generation) && esp_http_client_get_status_code(client) == 200 &&
         content_length <= int64_t(JPEG_CAPACITY);
    size_t used = 0;
    int64_t began = esp_timer_get_time();
    while (ok && current(generation) && used < JPEG_CAPACITY) {
      if (esp_timer_get_time() - began > 2500000) { ok = false; break; }
      int got = esp_http_client_read(client, reinterpret_cast<char *>(compressed_ + used), JPEG_CAPACITY - used);
      if (got < 0) { ok = false; break; }
      used += got;
      if (esp_http_client_is_complete_data_received(client)) break;
      if (!got) vTaskDelay(pdMS_TO_TICKS(5));
    }
    ok = ok && current(generation) && used > 4 && esp_http_client_is_complete_data_received(client);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (!ok) return false;
    auto decoder = std::make_unique<JPEGDEC>();
    if (!decoder->openRAM(compressed_, used, draw)) return false;
    decode_width_ = decoder->getWidth();
    decode_height_ = decoder->getHeight();
    if (decode_width_ <= 0 || decode_height_ <= 0 || decode_width_ > 4096 || decode_height_ > 4096) {
      decoder->close();
      return false;
    }
    decode_generation_ = generation;
    decoder->setUserPointer(this);
    decoder->setPixelType(RGB565_LITTLE_ENDIAN);
    ok = decoder->decode(0, 0, 0) != 0;
    decoder->close();
    return ok && current(generation);
  }

  void run() {
    while (true) {
      std::string url;
      uint32_t generation;
      xSemaphoreTake(mutex_, portMAX_DELAY);
      bool active = active_;
      generation = generation_.load();
      if (active) url = url_;
      else release_buffers();
      xSemaphoreGive(mutex_);
      if (!active || ready_.load() >= 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
      if (!allocate()) { error_.store(2); vTaskDelay(pdMS_TO_TICKS(500)); continue; }
      write_index_ = front_.load() == 0 ? 1 : 0;
      bool ok = fetch(url, generation);
      xSemaphoreTake(mutex_, portMAX_DELAY);
      if (active_ && current(generation)) {
        if (ok) { ready_.store(write_index_); error_.store(0); }
        else error_.store(1);
      }
      xSemaphoreGive(mutex_);
      vTaskDelay(pdMS_TO_TICKS(ok ? 20 : 150));
    }
  }
};

static DialCameraWorker dial_camera;
