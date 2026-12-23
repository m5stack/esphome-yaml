/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <cstdio>
#include <icon_bat_lightning.h>
#include <hal/wifi_status.h>
#include <UiMontserrat16.h>
#include <mooncake_ui/render/canvas.h>

namespace view {

inline constexpr int16_t StatusBarWidth  = 184;
inline constexpr int16_t StatusBarHeight = 65;

inline void draw_status_bar(mcui::render::Canvas& canvas, uint32_t first_id, mcui::render::Point at, int level,
                            bool charging, stopwatch::WifiMode wifi)
{
    using namespace mcui::render;
    constexpr auto background       = Color::FromHex(0xEDF4FF);
    constexpr auto foreground       = Color::FromHex(0x385179);
    constexpr int16_t BatteryWidth  = 30;
    constexpr int16_t BatteryHeight = 12;
    const int16_t battery_left      = at.x + StatusBarWidth - 43 - BatteryWidth;
    const int16_t terminal          = battery_left + BatteryWidth;
    const int16_t text_right        = at.x + StatusBarWidth - 78;
    const int16_t cy                = at.y + StatusBarHeight / 2 + 8;
    const int16_t battery_top       = cy - BatteryHeight / 2;
    const auto percent              = std::clamp(level, 0, 100);

    canvas.RoundRect(first_id, {at.x, at.y, StatusBarWidth, StatusBarHeight}, 27, background);

    using stopwatch::WifiMode;
    if (wifi != WifiMode::Off && wifi != WifiMode::Error) {
        const Point wifi_center{int16_t(at.x + 35), int16_t(cy + 6)};
        const auto wifi_color = wifi == WifiMode::Connected ? foreground : Color::FromHex(0x8798b2);
        canvas.Arc(first_id + 8, wifi_center, 12, 2, 2230, 3170, wifi_color);
        canvas.Arc(first_id + 9, wifi_center, 8, 2, 2230, 3170, wifi_color);
        canvas.Arc(first_id + 10, wifi_center, 4, 2, 2230, 3170, wifi_color);
        canvas.RoundRect(first_id + 11, {int16_t(wifi_center.x - 1), wifi_center.y, 3, 3}, 1, wifi_color);
    }

    // Draw the terminal before the body so the outlines meet as in the original.
    canvas.RoundRect(first_id + 1, {int16_t(terminal - 3), int16_t(cy - 3), 6, 6}, 3, foreground);
    canvas.RoundRect(first_id + 2, {int16_t(terminal - 2), int16_t(cy - 2), 4, 4}, 2, background);
    canvas.RoundRect(first_id + 3,
                     {int16_t(battery_left - 1), int16_t(battery_top - 1), BatteryWidth + 2, BatteryHeight + 2}, 5,
                     foreground);
    canvas.RoundRect(first_id + 4, {battery_left, battery_top, BatteryWidth, BatteryHeight}, 4, background);
    const int16_t fill_width = (BatteryWidth - 2) * percent / 100;
    if (fill_width > 0) {
        canvas.RoundRect(first_id + 5,
                         {int16_t(battery_left + 1), int16_t(battery_top + 1), fill_width, BatteryHeight - 2}, 3,
                         charging ? Color::FromHex(0x19C25F) : foreground);
    }

    char text[5];
    const auto length       = std::snprintf(text, sizeof(text), "%d%%", percent);
    const int16_t text_left = text_right - UiMontserrat16.MeasureText(text, length).width;
    const int16_t text_top  = cy - UiMontserrat16.line_height / 2;
    canvas.Text(first_id + 6, {text_left, text_top}, text, UiMontserrat16, foreground);

    if (charging) {
        const auto& icon = stopwatch_assets::icon_bat_lightning_mask;
        canvas.AlphaMask(first_id + 7,
                         {int16_t(battery_left + BatteryWidth / 2 - icon.width / 2), int16_t(cy - icon.height / 2)},
                         icon, foreground);
    }
}

}  // namespace view
