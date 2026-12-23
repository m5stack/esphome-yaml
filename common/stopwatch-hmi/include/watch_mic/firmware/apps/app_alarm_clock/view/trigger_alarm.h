/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "../model/alarm_clock.h"
#include <array>
#include <mooncake_ui/core/behaviors.h>
#include <mooncake_ui/render/compositor.h>
#include <mooncake_ui/render/software_rasterizer.h>
#include <vector>

namespace view {

class AlarmTriggerView {
public:
    explicit AlarmTriggerView(const model::AlarmClock::Time24& time);
    bool update();

private:
    static constexpr int16_t StripRows = 16;
    static constexpr int CommandCount  = 5;

    void render();

    const mcui::render::DisplayCaps _caps;
    const mcui::render::Rect _button_bounds;
    std::array<char, 8> _time{};
    mcui::core::WidgetStateSlot _button{};
    mcui::render::Point _position{};
    uint32_t _last_update     = 0;
    int _press_ms             = 0;
    bool _waiting_for_release = false;
    bool _touch_down          = false;

    std::vector<uint16_t> _strip;
    std::array<mcui::render::DrawCmd, CommandCount> _commands{};
    std::array<mcui::render::DrawCmd, CommandCount> _previous{};
    mcui::render::DisplayList _list;
    mcui::render::SoftwareRasterizer _rasterizer;
    mcui::render::Compositor _compositor;
};

}  // namespace view
