/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "../model/alarm_clock.h"
#include <apps/common/round_scroll_indicator.h>
#include <array>
#include <memory>
#include <mooncake_ui/kit/builder.h>
#include <mooncake_ui/render/software_rasterizer.h>
#include <vector>

namespace view {

class AlarmClockView {
public:
    explicit AlarmClockView(model::AlarmClock& alarmClock);
    void update();
    void step(int direction);

private:
    static constexpr int StripRows           = 16;
    static constexpr size_t CommandCount     = 48;
    static constexpr size_t HitCount         = 2 * AlarmStorageSnapshot::maxAlarmCount + 3;
    static constexpr int16_t RollerRowHeight = 46;

    void render(const mcui::core::InputEvent* input, const mcui::core::GestureEvent* gesture, uint32_t dt);
    void drawList(mcui::kit::PageBuilder& page);
    void drawDelete(mcui::kit::PageBuilder& page, mcui::render::Canvas& canvas);
    void drawAdd(mcui::kit::PageBuilder& page, mcui::render::Canvas& canvas);
    void resetPointer();
    void cancelRollerMotion();
    void openAdd();
    void closeAdd();
    void drawCapsule(mcui::render::Canvas& canvas, uint32_t id, const mcui::render::Rect& bounds, bool pressed);
    void drawTime(mcui::render::Canvas& canvas, uint32_t id, const mcui::render::Rect& bounds, int alarm_id,
                  model::AlarmClock::Time24 time, bool pressed);
    static void drawButton(mcui::render::Canvas& canvas, mcui::core::WidgetId id, const mcui::render::Rect& rect,
                           const mcui::kit::ButtonProps&, const mcui::core::ClickableResult&, const mcui::kit::Theme&,
                           void*);
    static void drawRoller(mcui::render::Canvas& canvas, mcui::core::WidgetId id, const mcui::render::Rect& rect,
                           const mcui::kit::RollerProps&, const mcui::kit::RollerResult&, const mcui::kit::Theme&,
                           void*);
    static void drawSwitch(mcui::render::Canvas& canvas, mcui::core::WidgetId id, const mcui::render::Rect& rect,
                           const mcui::kit::SwitchProps&, const mcui::core::ToggleableResult&, const mcui::kit::Theme&,
                           void*);

    model::AlarmClock& _alarm_clock;
    const mcui::render::DisplayCaps _caps;
    const mcui::render::Rect _screen;
    mcui::core::GestureRecognizer _gesture;
    mcui::render::Point _position{};
    bool _touch_down       = false;
    bool _wait_for_release = true;
    bool _needs_frame      = true;
    uint32_t _last_frame   = 0;
    uint32_t _frame        = 0;
    bool _adding           = false;
    int _delete_id         = -1;
    RoundScrollIndicator _scroll_indicator;
    std::array<int, 2> _add_values{7, 0};
    std::array<mcui::kit::RollerState, 2> _rollers{};
    std::array<mcui::core::WidgetStateSlot, HitCount> _slots{};
    mcui::core::UiStateStore _state;
    std::array<std::array<mcui::core::HitEntry, HitCount>, 2> _hit_storage{};
    std::array<mcui::core::HitRegistry, 2> _hits;
    unsigned _active_hits = 0;
    std::vector<uint16_t> _strip;
    std::unique_ptr<uint16_t[]> _capsule;
    std::unique_ptr<uint16_t[]> _row_details;
    std::array<uint16_t, AlarmStorageSnapshot::maxAlarmCount> _cached_times;
    std::array<mcui::render::DrawCmd, CommandCount> _commands{};
    std::array<mcui::render::DrawCmd, CommandCount> _previous{};
    mcui::render::DisplayList _list;
    mcui::render::SoftwareRasterizer _rasterizer;
    mcui::render::Compositor _compositor;
};

}  // namespace view
