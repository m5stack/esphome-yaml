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

#include <apps/app_launcher/dashboard.h>
#include <apps/app_alarm_clock/view/trigger_alarm.h>

static bool board_ready = false, running = false;
static std::unique_ptr<view::AlarmTriggerView> alarm_view;
bool stopwatch::ready() { return board_ready; }
void stopwatch::start_services() {
    if (board_ready) GetHAL().start_services();
}
void stopwatch::init_board(int port, Amplifier pa) {
    mclog::set_level(mclog::level_info);
    mclog::set_time_format(mclog::time_format_unix_milliseconds);
    set_amplifier = pa;
    board_ready = GetHAL().init(port);
    if (!board_ready) { mclog::tagError("HAL", "Shared I2C bus unavailable"); return; }

    Settings settings("system");
    screen_off.store(std::clamp<int>(settings.GetInt("ui_timeout", 3), 0, 3));
    screensaver.store(std::clamp<int>(settings.GetInt("ui_saver", 0), 0, 3));
}

// Do not spin inside the alarm callback: ESPHome must keep servicing HA and LVGL.
void show_watch_alarm(const model::AlarmClock::Time24 &time) {
    if (alarm_view) return;
    auto &hal = GetHAL();
    alarm_view = std::make_unique<view::AlarmTriggerView>(time);
    if (!hal.getBackLightBrightness()) hal.setBackLightBrightness(80);
    hal.startAlarm();
}

void stopwatch::start_ui(lv_obj_t *surface) {
    if (running || !surface) return;
    dashboard::attach(surface);
    GetMooncake().installApp(std::make_unique<AppLauncher>());
    GetMooncake().installApp(std::make_unique<AppAlarmClock>());
    GetMooncake().installApp(std::make_unique<AppStopWatch>());
    running = true;
}

void stopwatch::tick(esphome::lvgl::LvglComponent *lvgl, lv_obj_t *label, lv_obj_t *dot, lv_obj_t *clock, lv_obj_t *progress) {
    if (!running) return;
    if (alarm_view) {
        if (alarm_view->update()) {
            GetHAL().stopAlarm();
            alarm_view.reset();
            GetHAL().invalidateMooncakeFrame();
        }
    } else {
        GetMooncake().update();
    }
    const bool pause = alarm_view || !dashboard::owns_panel();
    if (lvgl->is_paused() != pause) lvgl->set_paused(pause, false);
    if (!pause) dashboard::sync_menu(label, dot, clock, progress);
}
