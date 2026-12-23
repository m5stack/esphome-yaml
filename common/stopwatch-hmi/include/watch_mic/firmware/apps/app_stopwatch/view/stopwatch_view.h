/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "../model/stopwatch.h"
#include <arc_clock_surface.h>
#include <mooncake_ui/core/animator.h>
#include <mooncake_ui/render/software_rasterizer.h>
#include <array>
#include <vector>

namespace view {

class StopwatchView {
public:
    StopwatchView();
    void update(int action);

private:
    using Rect  = mcui::render::Rect;
    using Point = mcui::render::Point;

    enum class TouchTarget { None, Left, Right, Laps };

    struct TouchFeedback {
        float initial       = 0;
        uint32_t changed_at = 0;
        bool pressed        = false;

        float value(uint32_t now) const;
        void set_pressed(bool next, uint32_t now);
    };

    static constexpr int16_t StripRows      = 16;
    static constexpr size_t CommandCapacity = 40;

    model::Stopwatch _stopwatch;
    mcui::core::ScrollState _lap_scroll;
    mcui::core::SpringState _left_press;
    mcui::core::SpringState _right_press;
    TouchFeedback _left_touch;
    TouchFeedback _right_touch;
    TouchTarget _touch_target  = TouchTarget::None;
    bool _touch_down           = false;
    bool _touch_button_pressed = false;
    Point _touch_start{};
    int _touch_last_y         = 0;
    float _scroll_velocity    = 0;
    uint32_t _touch_motion_at = 0;
    uint32_t _last_update     = 0;
    uint32_t _last_clock_poll = 0;
    int _minute               = 0;

    const mcui::render::DisplayCaps _caps;
    std::vector<uint16_t> _strip;
    std::array<mcui::render::DrawCmd, CommandCapacity> _commands{};
    std::array<mcui::render::DrawCmd, CommandCapacity> _previous{};
    mcui::render::DisplayList _list;
    mcui::render::SoftwareRasterizer _rasterizer;
    ArcClockSurface _clock{mcui::render::Color::FromHex(0xcdebf9)};
    mcui::render::Compositor _compositor;

    Rect button_bounds(TouchTarget target);
    void update_touch(uint32_t now, Point position, bool down);
    void activate(TouchTarget button);
    void update_scroll_range();
    void render();
};

}  // namespace view
