/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "draw_arc_clock.h"
#include <mooncake_ui/render/compositor.h>
#include <span>

namespace view {

class ArcClockSurface {
public:
    explicit ArcClockSurface(mcui::render::Color color = mcui::render::Color::FromHex(0xffffff)) : _color(color)
    {
    }

    void Update(mcui::render::IRasterizer& rasterizer, const mcui::render::Rect& screen, int minute,
                mcui::render::PixelFormat format)
    {
        using namespace mcui::render;
        const int cx       = screen.width / 2;
        const float radius = screen.height / 2.0F;
        if (minute == _minute && cx == _cx && radius == _radius && format == _surface.format) return;
        _minute  = minute;
        _cx      = cx;
        _radius  = radius;
        _surface = {};

        // Keep screen coordinates so bilinear coverage rounds the same way as direct drawing.
        DrawCmd commands[5];
        DisplayList list(commands, std::size(commands));
        Canvas canvas(list, screen);
        if (!draw_arc_clock(canvas, 1, {float(cx), radius}, radius, minute, _color)) {
            return;
        }
        const auto glyphs = std::span(list.Data(), list.Count());
        Rect bounds{};
        for (const auto& glyph : glyphs) {
            bounds = bounds.Union(glyph.bounds.Intersect(glyph.clip));
        }
        if (bounds.Empty() || bounds.Area() > int(_pixels.size()) ||
            rasterizer.PrepareFrame(list, screen) != RenderStatus::kOk) {
            return;
        }

        // The clock is over the solid black background, above all moving app content.
        _position = {bounds.x, bounds.y};
        const Surface target{_pixels.data(), bounds.width, bounds.height, bounds.width, format};
        rasterizer.FillRectRaw(target, _position, bounds, Color::FromHex(0), nullptr);
        for (const auto& glyph : glyphs) {
            rasterizer.Draw(target, _position, bounds, glyph, nullptr);
        }
        rasterizer.FinishSurface(target);
        _surface = SurfaceView::FromSurface(target);
    }

    mcui::render::SurfaceView View() const
    {
        return _surface;
    }
    mcui::render::Point Position() const
    {
        return _position;
    }

private:
    const mcui::render::Color _color;
    static constexpr int Height = ArcClockTop + ArcClockHeight + 4;
    std::array<uint16_t, ArcClockWidth * Height> _pixels{};
    mcui::render::SurfaceView _surface{};
    mcui::render::Point _position{};
    int _minute   = -1;
    int _cx       = 0;
    float _radius = 0;
};

}  // namespace view
