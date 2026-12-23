/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "app_alarm_clock.h"
#include "view/trigger_alarm.h"
#include <icon_clock.h>
#include <hal/hal.h>
#include <mooncake.h>
#include <mooncake_log.h>

using namespace mooncake;

AppAlarmClock::AppAlarmClock()
{
    setAppInfo().name = "AlarmClock";
    setAppInfo().icon = const_cast<mcui::render::SurfaceView*>(&stopwatch_assets::icon_clock);
}

void AppAlarmClock::onCreate()
{
    mclog::tagInfo(getAppInfo().name, "on create");

    _alarm_clock = std::make_unique<model::AlarmClock>();
    if (!_alarm_clock->init()) {
        mclog::tagError(getAppInfo().name, "failed to init alarm clock model");
        return;
    }

    _alarm_clock->setTriggerCallback([](const model::AlarmClock::Time24& time) {
        auto& hal         = GetHAL();
        auto trigger_view = std::make_unique<view::AlarmTriggerView>(time);

        if (!hal.getBackLightBrightness()) hal.setBackLightBrightness(80);
        hal.startAlarm();
        while (!trigger_view->update()) {
            hal.feedTheDog();
            hal.delay(10);
        }
        hal.stopAlarm();
        hal.invalidateMooncakeFrame();
    });
}

void AppAlarmClock::onOpen()
{
    mclog::tagInfo(getAppInfo().name, "on open");

    _key_manager = std::make_unique<input::KeyManager>();

    if (_alarm_clock) {
        _view = std::make_unique<view::AlarmClockView>(*_alarm_clock);
    }
}

void AppAlarmClock::onRunning()
{
    if (_key_manager && _key_manager->update() == input::KeyEvent::GoHome) {
        close();
        return;
    }

    if (_alarm_clock) {
        _alarm_clock->update();
    }

    if (_view) {
        const auto key = _key_manager->getEvent();
        if (key == input::KeyEvent::GoPrevious || key == input::KeyEvent::GoNext)
            _view->step(key == input::KeyEvent::GoPrevious ? -1 : 1);
        _view->update();
    }
}

void AppAlarmClock::onSleeping()
{
    if (_alarm_clock) {
        _alarm_clock->update();
    }
}

void AppAlarmClock::onClose()
{
    mclog::tagInfo(getAppInfo().name, "on close");

    _key_manager.reset();

    _view.reset();
}

void AppAlarmClock::onDestroy()
{
    mclog::tagInfo(getAppInfo().name, "on destroy");

    _alarm_clock.reset();
}
