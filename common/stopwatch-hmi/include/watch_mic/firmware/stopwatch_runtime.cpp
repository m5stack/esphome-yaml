/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include <mooncake_log.h>
#include <mooncake.h>
#include <apps/apps.h>
#include <hal/hal.h>
#include <stopwatch_board.h>
#include <stopwatch_ui.h>
#include <hal/utils/settings/settings.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>

using namespace mooncake;

void stopwatch::init_board() {
    mclog::set_level(mclog::level_info);
    mclog::set_time_format(mclog::time_format_unix_milliseconds);
    GetHAL().init();

    Settings settings("system");
    screen_off.store(std::clamp<int>(settings.GetInt("ui_timeout", 3), 0, 3));
    screensaver.store(std::clamp<int>(settings.GetInt("ui_saver", 0), 0, 3));
}

static void ui_task(void *) {
    // Install apps
    GetMooncake().installApp(std::make_unique<AppLauncher>());
    GetMooncake().installApp(std::make_unique<AppAlarmClock>());
    GetMooncake().installApp(std::make_unique<AppStopWatch>());

    // Main loop
    while (1) {
        GetHAL().feedTheDog();
        GetMooncake().update();
    }
}

// Do not block ESPHome's scheduler while the factory apps render.
void stopwatch::start_ui() {
    if (xTaskCreatePinnedToCore(ui_task, "watchUI", 10240, nullptr, 1, nullptr, 0) != pdPASS) {
        mclog::tagError("UI", "Unable to create the display task");
    }
}
