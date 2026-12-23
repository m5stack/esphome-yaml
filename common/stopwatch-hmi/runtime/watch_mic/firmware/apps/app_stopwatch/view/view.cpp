/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "stopwatch_view.h"

#include <hal/hal.h>
#include <StopwatchButtonFont.h>
#include <StopwatchElapsedFont.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <string_view>

namespace {

using namespace mcui::render;

constexpr int16_t PanelWidth   = 466;
constexpr int16_t PanelY       = 148;
constexpr int16_t PanelHeight  = 330;
constexpr int16_t PanelRadius  = 60;
constexpr int16_t LapsY        = PanelY + 104;
constexpr int16_t LapsHeight   = 214;
constexpr int16_t LapTop       = 24;
constexpr int16_t LapBottom    = 74;
constexpr int16_t LapSide      = 64;
constexpr int16_t LapRowHeight = 48;
constexpr int16_t ButtonWidth  = 105;
constexpr int16_t ButtonHeight = 72;
constexpr int16_t ButtonRadius = 34;
constexpr auto PanelColor      = Color::FromHex(0x41484b);
constexpr auto TimeColor       = Color::FromHex(0xd8f2ff);
constexpr mcui::core::SpringConfig ButtonSpring{.stiffness = 285.0F, .damping = 17.3F, .rest_epsilon = 0.1F};
constexpr auto ScrollConfig = mcui::core::ScrollConfig{.deceleration = 6.0F, .max_overscroll = 36.0F};

int clock_minute()
{
    const auto now = std::time(nullptr);
    std::tm time{};
    localtime_r(&now, &time);
    return time.tm_hour * 60 + time.tm_min;
}

int text_width(const BitmapFont& font, std::string_view text)
{
    return font.MeasureText(text.data(), text.size()).width;
}

void draw_elapsed_time(Canvas& canvas, int center_x, std::string_view elapsed)
{
    const auto& font = StopwatchElapsedFont;
    int x            = center_x - text_width(font, elapsed) / 2;
    uint32_t id      = 20;
    // Stable IDs keep the frequently changing centisecond glyphs in a narrow dirty region.
    for (const char character : elapsed) {
        const char text[]{character, '\0'};
        canvas.Text(id++, {int16_t(x), PanelY + 26}, text, font, TimeColor);
        x += text_width(font, text);
    }
}

void draw_button(Canvas& canvas, uint32_t id, const Rect& rect, const char* text, Color bg, float touch)
{
    Color fg          = Color::FromRgb(std::abs(bg.r - 0x85), std::abs(bg.g - 0x85), std::abs(bg.b - 0x85));
    const auto darken = [amount = 255 - int(35 * touch)](Color color) {
        return Color::FromRgb(color.r * amount / 255, color.g * amount / 255, color.b * amount / 255);
    };
    const int16_t grow = 2 * touch;
    const Rect body{int16_t(rect.x - grow), int16_t(rect.y - grow), int16_t(rect.width + grow * 2),
                    int16_t(rect.height + grow * 2)};
    canvas.RoundRect(id, {body.x, int16_t(body.y + 2), body.width, body.height}, ButtonRadius,
                     darken(Color::FromHex(0x4a4d4a)));
    canvas.RoundRect(id + 1, body, ButtonRadius, darken(bg));
    const auto& font = StopwatchButtonFont;
    canvas.Text(id + 2,
                {int16_t(rect.x + rect.width / 2 - text_width(font, text) / 2),
                 int16_t(rect.y + rect.height / 2 - font.line_height / 2)},
                text, font, darken(fg));
}

}  // namespace

namespace view {

float StopwatchView::TouchFeedback::value(uint32_t now) const
{
    const uint32_t delay   = pressed ? 0 : 70;
    const uint32_t elapsed = now - changed_at;
    const float progress   = elapsed > delay ? std::min<uint32_t>(elapsed - delay, 80) / 80.0F : 0;
    return std::lerp(initial, pressed ? 1.0F : 0.0F, progress);
}

void StopwatchView::TouchFeedback::set_pressed(bool next, uint32_t now)
{
    if (pressed == next) return;
    initial    = value(now);
    changed_at = now;
    pressed    = next;
}

StopwatchView::StopwatchView()
    : _last_update(GetHAL().millis()),
      _last_clock_poll(_last_update),
      _minute(clock_minute()),
      _caps(GetHAL().getMooncakeDisplay().Caps()),
      _strip(_caps.width * StripRows),
      _list(_commands.data(), _commands.size()),
      _compositor(GetHAL().getMooncakeDisplay(), _rasterizer,
                  {.mode              = mcui::render::RenderMode::kPartialStrip,
                   .primary_surface   = {_strip.data(), _caps.width, StripRows, _caps.width, _caps.format},
                   .prev_cmd_storage  = _previous.data(),
                   .prev_cmd_capacity = _previous.size()})
{
    render();
}

void StopwatchView::update(int action)
{
    auto& hal      = GetHAL();
    const auto now = hal.millis();
    if (hal.refreshMooncakeFrameIfNeeded(_compositor)) {
        _touch_down           = false;
        _touch_target         = TouchTarget::None;
        _touch_button_pressed = false;
        if (_lap_scroll.dragging) _lap_scroll.EndDrag(0);
        _last_update = now;
    }
    if (now - _last_clock_poll >= 1000) {
        _minute          = clock_minute();
        _last_clock_poll = now;
    }

    const auto elapsed = now - _last_update;
    _left_press.Step(elapsed, ButtonSpring);
    _right_press.Step(elapsed, ButtonSpring);

    if (action) activate(action < 0 ? TouchTarget::Left : TouchTarget::Right);
    if (hal.btnA.wasPressed()) {
        _left_press.SetTarget(8);
    } else if (hal.btnA.wasReleased()) {
        _left_press.SetTarget(0);
    }

    if (hal.btnB.wasPressed()) {
        _right_press.SetTarget(8);
    } else if (hal.btnB.wasReleased()) {
        _right_press.SetTarget(0);
    }

    _lap_scroll.Step(elapsed, ScrollConfig);
    _last_update     = now;
    const auto touch = hal.getTouchPoint();
    update_touch(now, {int16_t(touch.x), int16_t(touch.y)}, touch.num > 0);
    _left_touch.set_pressed(_touch_button_pressed && _touch_target == TouchTarget::Left, now);
    _right_touch.set_pressed(_touch_button_pressed && _touch_target == TouchTarget::Right, now);
    render();
}

StopwatchView::Rect StopwatchView::button_bounds(TouchTarget target)
{
    const bool left  = target == TouchTarget::Left;
    const int offset = std::lround(left ? _left_press.value : _right_press.value);
    return {int16_t(_caps.width / 2 - ButtonWidth / 2 + (left ? -72 + offset : 72 - offset)),
            int16_t((_caps.height - ButtonHeight) / 2 - 143 + offset), ButtonWidth, ButtonHeight};
}

void StopwatchView::activate(TouchTarget button)
{
    using State      = model::Stopwatch::State_t;
    const auto state = _stopwatch.getState();
    if (button == TouchTarget::Right) {
        if (state == State::Running)
            _stopwatch.pause();
        else
            _stopwatch.start();
    } else if (state == State::Running) {
        _stopwatch.lap();
        update_scroll_range();
    } else if (state == State::Paused) {
        _stopwatch.reset();
        _lap_scroll = {};
    }
}

void StopwatchView::update_scroll_range()
{
    const int content =
        LapTop + int(_stopwatch.getLaps().size() - 1) * LapRowHeight + ArcClockFont.line_height + LapBottom;
    _lap_scroll.SetRange(0, std::max(0, content - LapsHeight));
}

void StopwatchView::update_touch(uint32_t now, Point position, bool down)
{
    const Rect sample{position.x, position.y, 1, 1};
    if (down && !_touch_down) {
        _touch_target = TouchTarget::None;
        for (auto button : {TouchTarget::Left, TouchTarget::Right}) {
            if (button_bounds(button).Contains(sample)) _touch_target = button;
        }
        _touch_button_pressed = _touch_target != TouchTarget::None;
        if (!_touch_button_pressed && position.y >= LapsY && _lap_scroll.max_offset > 0) {
            _touch_target    = TouchTarget::Laps;
            _touch_start     = position;
            _touch_last_y    = position.y;
            _touch_motion_at = now;
            _scroll_velocity = 0;
            // Contact stops any previous fling before a new drag is recognized.
            _lap_scroll.BeginDrag();
        }
    } else if (down && _touch_target == TouchTarget::Laps && position.y != _touch_last_y) {
        const int delta      = _touch_last_y - position.y;
        _touch_last_y        = position.y;
        const int vertical   = std::abs(_touch_start.y - position.y);
        const int horizontal = std::abs(_touch_start.x - position.x);
        if (_scroll_velocity != 0 || (vertical >= 10 && vertical >= horizontal)) {
            const bool overscrolling =
                (_lap_scroll.offset <= 0 && delta < 0) || (_lap_scroll.offset >= _lap_scroll.max_offset && delta > 0);
            _lap_scroll.DragBy(overscrolling ? delta * 0.5F : delta, ScrollConfig);
            const auto elapsed = std::max<uint32_t>(1, now - _touch_motion_at);
            _scroll_velocity   = std::clamp(delta * 1000.0F / elapsed, -1500.0F, 1500.0F);
            _touch_motion_at   = now;
        }
    } else if (down && _touch_button_pressed) {
        _touch_button_pressed = button_bounds(_touch_target).Contains(sample);
    } else if (!down && _touch_down) {
        if (_touch_target == TouchTarget::Laps) {
            constexpr uint32_t ReleaseWindow = 180;
            const float remaining = 1.0F - std::min(now - _touch_motion_at, ReleaseWindow) / float(ReleaseWindow);
            _lap_scroll.EndDrag(_scroll_velocity * remaining);
        } else if (_touch_button_pressed) {
            activate(_touch_target);
        }
        _touch_button_pressed = false;
        _touch_target         = TouchTarget::None;
    }
    _touch_down = down;
}

void StopwatchView::render()
{
    using namespace mcui::render;
    using State = model::Stopwatch::State_t;
    const Rect screen{0, 0, _caps.width, _caps.height};
    const int16_t panel_x = (screen.width - PanelWidth) / 2;
    const int cx          = screen.width / 2;

    _clock.Update(_rasterizer, screen, _minute, _caps.format);
    _list.Clear();
    Canvas canvas(_list, screen);
    if (_clock.View().Valid()) {
        canvas.BlitSurface(1, _clock.View(), _clock.Position(), _minute);
    }

    const auto state = _stopwatch.getState();
    draw_button(canvas, 2, button_bounds(TouchTarget::Left), state == State::Paused ? "RESET" : "LAP",
                Color::FromHex(0xb3cdff), _left_touch.value(_last_update));
    draw_button(canvas, 5, button_bounds(TouchTarget::Right), state == State::Running ? "STOP" : "START",
                state == State::Running ? Color::FromHex(0xff9eab) : Color::FromHex(0x9cf1b6),
                _right_touch.value(_last_update));

    canvas.RoundRect(8, {panel_x, PanelY, PanelWidth, PanelHeight}, PanelRadius, PanelColor);
    canvas.RoundRect(9, {panel_x, LapsY, PanelWidth, LapsHeight}, PanelRadius, PanelColor);
    // This part of the panel is opaque at every y. It lets changing text skip replaying the corners.
    canvas.FillRect(10, {int16_t(panel_x + PanelRadius), PanelY, PanelWidth - PanelRadius * 2, PanelHeight},
                    PanelColor);
    canvas.RoundRect(11, {int16_t(cx - 80), PanelY + 98, 160, 4}, 2, Color::FromHex(0x58646a));

    draw_elapsed_time(canvas, cx, _stopwatch.getElapsedtimeString());

    const auto& laps = _stopwatch.getLaps();
    if (laps.empty()) {
        canvas.Text(13, {int16_t(cx - text_width(ArcClockFont, "-.-") / 2), LapsY + LapTop + 42}, "-.-", ArcClockFont,
                    Color::FromHex(0x738086));
    } else {
        canvas.PushClip({panel_x, LapsY, PanelWidth, LapsHeight});
        const int scroll = std::lround(_lap_scroll.offset);
        const auto first = size_t(std::max(0, (scroll - LapTop - ArcClockFont.line_height) / LapRowHeight));
        for (size_t row = first; row < laps.size(); ++row) {
            const int y = LapsY + LapTop + int(row) * LapRowHeight - scroll;
            if (y >= LapsY + LapsHeight) break;
            if (y + ArcClockFont.line_height <= LapsY) continue;
            const auto index  = laps.size() - 1 - row;
            const uint32_t id = 100 + index * 2;
            char name[16];
            std::snprintf(name, sizeof(name), "LAP %u", unsigned(index + 1));
            canvas.Text(id, {int16_t(panel_x + LapSide), int16_t(y)}, name, ArcClockFont, TimeColor);
            const auto& lap_time = _stopwatch.elapsedtimeToString(laps[index]);
            canvas.Text(id + 1,
                        {int16_t(panel_x + PanelWidth - LapSide - text_width(ArcClockFont, lap_time)), int16_t(y)},
                        lap_time.c_str(), ArcClockFont, TimeColor);
        }
        canvas.PopClip();
    }

    _compositor.RenderFrame(_list);
}

}  // namespace view
