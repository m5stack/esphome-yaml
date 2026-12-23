/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "trigger_alarm.h"
#include <UiCommissioner108.h>
#include <alarm_icon.h>
#include <algorithm>
#include <cstdio>
#include <hal/hal.h>
#include <UiMontserrat28.h>
#include <mooncake_ui/render/canvas.h>

namespace {

using namespace mcui::render;

constexpr int16_t ButtonWidth   = 333;
constexpr int16_t ButtonHeight  = 103;
constexpr int PressTransitionMs = 80;
constexpr auto Green            = Color::FromHex(0x4ad78c);
constexpr auto DarkGreen        = Color::FromHex(0x0f5831);
// Match the original RGB rounding on the firmware and SDL targets.
#ifdef ESP_PLATFORM
constexpr int MixRounding = 128;
#else
constexpr int MixRounding = 0;
#endif

Color pressed_color(Color color, int press_ms)
{
    const int alpha  = press_ms * 35 / PressTransitionMs;
    const auto shade = [alpha](uint8_t channel) { return uint8_t((channel * (255 - alpha) + MixRounding) / 255); };
    return Color::FromRgb(shade(color.r), shade(color.g), shade(color.b));
}

void draw_centered_text(mcui::render::Canvas& canvas, uint32_t id, Point center, const char* text,
                        const BitmapFont& font, Color color)
{
    const auto size = font.MeasureText(text, 24);
    canvas.Text(id, {int16_t(center.x - size.width / 2), int16_t(center.y - size.height / 2)}, text, font, color);
}

}  // namespace

namespace view {

AlarmTriggerView::AlarmTriggerView(const model::AlarmClock::Time24& time)
    : _caps(GetHAL().getMooncakeDisplay().Caps()),
      _button_bounds{int16_t(_caps.width / 2 - ButtonWidth / 2), int16_t(_caps.height / 2 + 101 - ButtonHeight / 2),
                     ButtonWidth, ButtonHeight},
      _last_update(GetHAL().millis()),
      _waiting_for_release(GetHAL().getTouchPoint().num > 0),
      _strip(_caps.width * StripRows),
      _list(_commands.data(), _commands.size()),
      _compositor(GetHAL().getMooncakeDisplay(), _rasterizer,
                  {.mode              = RenderMode::kPartialStrip,
                   .primary_surface   = {_strip.data(), _caps.width, StripRows, _caps.width, _caps.format},
                   .prev_cmd_storage  = _previous.data(),
                   .prev_cmd_capacity = _previous.size()})
{
    std::snprintf(_time.data(), _time.size(), "%02u:%02u", unsigned(time.hour), unsigned(time.minute));
    render();
}

bool AlarmTriggerView::update()
{
    using namespace mcui::core;

    auto& hal        = GetHAL();
    const auto touch = hal.getTouchPoint();
    const bool down  = touch.num > 0;
    const auto now   = hal.millis();
    const int dt     = std::min<uint32_t>(now - _last_update, PressTransitionMs);
    _last_update     = now;

    if (_waiting_for_release) {
        _waiting_for_release = down;
        return false;
    }

    if (down) _position = {int16_t(touch.x), int16_t(touch.y)};
    auto type =
        down ? (_touch_down ? InputEventType::kPointerMove : InputEventType::kPointerDown) : InputEventType::kPointerUp;
    if (type == InputEventType::kPointerMove && !_button_bounds.Contains({_position.x, _position.y, 1, 1})) {
        type = InputEventType::kPointerUp;
    }
    const InputEvent input{type, now, _position};
    const auto result = UpdateClickable({.id = 1, .bounds = _button_bounds}, &_button,
                                        down || _touch_down ? &input : nullptr, nullptr, 0, false);
    _touch_down       = down;
    if (result.clicked) return true;

    const int next = std::clamp(_press_ms + (result.pressed ? dt : -dt), 0, PressTransitionMs);
    if (_press_ms != next) {
        _press_ms = next;
        render();
    }
    return false;
}

void AlarmTriggerView::render()
{
    const Rect screen{0, 0, _caps.width, _caps.height};
    const int16_t cx = _caps.width / 2;
    const int16_t cy = _caps.height / 2;
    const int grow   = (_press_ms * 2 + PressTransitionMs / 2) / PressTransitionMs;
    const Rect button{int16_t(_button_bounds.x - grow), int16_t(_button_bounds.y - grow),
                      int16_t(ButtonWidth + 2 * grow), int16_t(ButtonHeight + 2 * grow)};

    _list.Clear();
    mcui::render::Canvas canvas(_list, screen);
    canvas.FillRect(1, screen, Color::FromHex(0));
    canvas.BlitSurface(2, stopwatch_assets::alarm_icon, {int16_t(cx - 61), int16_t(cy - 143)});
    draw_centered_text(canvas, 3, {cx, int16_t(cy - 48)}, _time.data(), UiCommissioner108, Color::FromHex(0xffffff));
    canvas.RoundRect(4, button, button.height / 2, pressed_color(Green, _press_ms));
    draw_centered_text(canvas, 5, {cx, int16_t(cy + 101)}, "OK", UiMontserrat28, pressed_color(DarkGreen, _press_ms));
    _compositor.RenderFrame(_list);
}

}  // namespace view
