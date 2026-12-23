/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <mooncake_ui/render/canvas.h>

namespace view {

inline mcui::render::Rect drawDialogPanel(mcui::render::Canvas& canvas, uint32_t id, const mcui::render::Rect& screen)
{
    using mcui::render::Color;
    constexpr int16_t Width  = 404;
    constexpr int16_t Height = 202;
    const mcui::render::Rect panel{int16_t(screen.x + (screen.width - Width) / 2),
                                   int16_t(screen.y + (screen.height - Height) / 2), Width, Height};
    canvas.RoundRect(id, panel, 58, Color::FromHex(0x2b2b2b), 3, Color::FromHex(0x6a6a6a));
    return panel;
}

}  // namespace view
