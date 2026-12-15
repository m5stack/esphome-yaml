#pragma once
#include "esphome.h"
#include "dial_input_capture.h"
#include "dial_camera_worker.h"
#include <esp_heap_caps.h>

// ESP-IDF's task stack high-water marks are in bytes, not FreeRTOS words.
inline void dial_report_resources() {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  ESP_LOGI("dial_memory", "internal free=%u minimum=%u largest=%u camera buffers=%u input drops=%u",
           unsigned(heap_caps_get_free_size(caps)), unsigned(heap_caps_get_minimum_free_size(caps)),
           unsigned(heap_caps_get_largest_free_block(caps)), unsigned(dial_camera.buffer_bytes()),
           unsigned(dial_button_capture.dropped()));
#ifdef CONFIG_FREERTOS_USE_TRACE_FACILITY
  static TaskStatus_t tasks[48];
  UBaseType_t count = uxTaskGetSystemState(tasks, 48, nullptr);
  if (!count) {
    ESP_LOGW("dial_memory", "Task snapshot unavailable (task count=%u)", unsigned(uxTaskGetNumberOfTasks()));
    return;
  }
  for (UBaseType_t i = 0; i < count; ++i)
    ESP_LOGI("dial_stack", "%s: minimum unused stack=%u bytes", tasks[i].pcTaskName,
             unsigned(tasks[i].usStackHighWaterMark));
#endif
}
