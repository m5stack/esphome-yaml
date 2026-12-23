/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "view.h"
#include <LauncherTitleFont.h>
#include <UiMontserrat28.h>
#include <cmath>
#include <cstring>

namespace view {
namespace {

using namespace mcui::core;
using namespace mcui::kit;
using namespace mcui::render;

constexpr int16_t RollerHeight  = 164;
constexpr int16_t RollerWidth   = 160;
constexpr int16_t RollerTop     = 138;
constexpr int16_t ConfirmTop    = 343;
constexpr int16_t ConfirmWidth  = 374;
constexpr int16_t ConfirmHeight = 130;
constexpr auto White            = Color::FromHex(0xffffff);
constexpr std::array Counts{24, 60};
constexpr auto NumberLabels = [] {
    std::array<std::array<char, 3>, 60> labels{};
    for (int i = 0; i < int(labels.size()); ++i) labels[i] = {char('0' + i / 10), char('0' + i % 10), 0};
    return labels;
}();
constexpr auto Numbers = [] {
    std::array<const char*, NumberLabels.size()> options{};
    for (size_t i = 0; i < options.size(); ++i) options[i] = NumberLabels[i].data();
    return options;
}();

int wrapRow(int64_t index, int count)
{
    return int((index % count + count) % count);
}

void centerText(Canvas& canvas, uint32_t id, int x, int y, const char* text, const BitmapFont& font)
{
    const auto size = font.MeasureText(text, std::strlen(text));
    canvas.Text(id, {int16_t(x - size.width / 2), int16_t(y)}, text, font, White);
}

}  // namespace

void AlarmClockView::cancelRollerMotion()
{
    for (size_t i = 0; i < _rollers.size(); ++i) {
        auto& state = _rollers[i];
        if (state.IsActive()) {
            const auto row = state.has_target ? state.target_row : std::llround(state.visual_offset / RollerRowHeight);
            _add_values[i] = wrapRow(row, Counts[i]);
            state.SnapTo(_add_values[i], RollerRowHeight);
        }
    }
}

void AlarmClockView::drawRoller(Canvas& canvas, WidgetId id, const Rect& rect, const RollerProps& props,
                                const RollerResult& result, const Theme&, void*)
{
    const auto center_x = rect.x + rect.width / 2;
    const auto center_y = rect.y + rect.height / 2;
    canvas.RoundRect(SubDrawId(id, 0), rect, 52, Color::FromHex(0x343434));
    canvas.FillRect(SubDrawId(id, 1), {rect.x, int16_t(center_y - 23), rect.width, 47}, Color::FromHex(0x696969));

    const int row = int(std::floor(result.visual_index));
    for (int delta = -2; delta <= 3; ++delta) {
        const auto y = center_y + std::lround((row + delta - result.visual_index) * props.item_height) -
                       UiMontserrat28.line_height / 2;
        if (y + UiMontserrat28.line_height <= rect.y || y >= rect.Bottom()) continue;
        centerText(canvas, SubDrawId(id, 4 + delta), center_x, y,
                   props.options[wrapRow(row + delta, int(props.option_count))], UiMontserrat28);
    }
}

void AlarmClockView::drawAdd(PageBuilder& page, Canvas& canvas)
{
    const auto center = _screen.width / 2;
    centerText(canvas, 1, center, 75, "Add Alarm", LauncherTitleFont);
    page.Spacer(RollerTop);
    page.HStack({.gap = 0, .height = RollerHeight}, [&] {
        page.Spacer(center - 170);
        for (size_t i = 0; i < _rollers.size(); ++i) {
            if (i > 0) page.Spacer(20);
            page.Roller({.id           = WidgetId(20 + i),
                         .options      = Numbers.data(),
                         .option_count = size_t(Counts[i]),
                         .selected     = Binding<int>::FromPointer(&_add_values[i]),
                         .state        = &_rollers[i],
                         .visible_rows = 3,
                         .item_height  = RollerRowHeight,
                         .loop         = true,
                         .width        = RollerWidth,
                         .height       = RollerHeight});
        }
    });
    page.Spacer(ConfirmTop - RollerTop - RollerHeight);
    page.HStack({.gap = 0, .height = ConfirmHeight}, [&] {
        page.Spacer(center - ConfirmWidth / 2);
        if (page.Button({.id      = 22,
                         .label   = "OK",
                         .width   = ConfirmWidth,
                         .height  = ConfirmHeight,
                         .variant = ButtonVariant::kPrimary})
                .clicked) {
            cancelRollerMotion();
            _alarm_clock.addAlarm({uint8_t(_add_values[0]), uint8_t(_add_values[1])}, true);
            closeAdd();
        }
    });
}

}  // namespace view
