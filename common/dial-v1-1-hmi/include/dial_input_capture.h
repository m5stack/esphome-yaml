#pragma once
#include <atomic>
#include "dial_logic.h"
#include <driver/gpio.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

// The ISR only records transitions. Debouncing runs independently of the UI task.
class DialButtonCapture {
 public:
  void start() {
    edges_ = xQueueCreate(24, sizeof(Edge));
    presses_ = xQueueCreate(12, sizeof(uint32_t));
    if (!edges_ || !presses_) return;
    gpio_config_t config{};
    config.pin_bit_mask = 1ULL << GPIO_NUM_42;
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    config.intr_type = GPIO_INTR_ANYEDGE;
    gpio_config(&config);
    auto result = gpio_install_isr_service(0);
    if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return;
    if (xTaskCreatePinnedToCore(task_entry, "dial_button", 3072, this, 5, &task_, 1) != pdPASS) return;
    gpio_isr_handler_add(GPIO_NUM_42, on_edge, this);
  }
  bool pop(uint32_t &stamp) {
    return presses_ && xQueueReceive(presses_, &stamp, 0) == pdTRUE;
  }
  uint32_t stack_free() const { return task_ ? uxTaskGetStackHighWaterMark(task_) : 0; }
  uint32_t dropped() const { return dropped_.load(); }

 private:
  struct Edge { uint32_t time; bool down; };
  QueueHandle_t edges_{}, presses_{};
  TaskHandle_t task_{};
  std::atomic<uint32_t> dropped_{};
  static void on_edge(void *arg);
  static void task_entry(void *arg) { static_cast<DialButtonCapture *>(arg)->run(); }
  void run() {
    dial_logic::ButtonDebouncer debounce(gpio_get_level(GPIO_NUM_42) == 0);
    auto emit = [&](uint32_t stamp) {
      if (xQueueSend(presses_, &stamp, 0) != pdTRUE) dropped_.fetch_add(1);
    };
    while (true) {
      Edge edge;
      if (xQueueReceive(edges_, &edge, pdMS_TO_TICKS(2)) == pdTRUE) {
        if (debounce.edge(edge.down, edge.time)) emit(edge.time);
      } else {
        const uint32_t now = esp_timer_get_time() / 1000;
        if (debounce.edge(gpio_get_level(GPIO_NUM_42) == 0, now)) emit(now);
        if (debounce.settle(now)) emit(now);
      }
    }
  }
};

void IRAM_ATTR __attribute__((noinline)) DialButtonCapture::on_edge(void *arg) {
    auto *self = static_cast<DialButtonCapture *>(arg);
    Edge edge{uint32_t(esp_timer_get_time() / 1000), gpio_get_level(GPIO_NUM_42) == 0};
    BaseType_t wake = pdFALSE;
    if (xQueueSendFromISR(self->edges_, &edge, &wake) != pdTRUE) self->dropped_.fetch_add(1);
    if (wake) portYIELD_FROM_ISR();
  }

static DialButtonCapture dial_button_capture;
