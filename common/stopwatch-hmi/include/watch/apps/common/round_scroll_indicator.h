/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>
#include <mooncake_ui/core/animator.h>
#include <mooncake_ui/kit/style.h>
#include <mooncake_ui/render/canvas.h>

namespace view {

class RoundScrollIndicator {
public:
    void reset()
    {
        _visible   = false;
        _scrolling = false;
    }

    bool needsFrame(uint32_t now) const
    {
        return _visible && !_scrolling && now - _settled_at >= HoldMs;
    }

    void draw(mcui::render::DisplayList& list, const mcui::render::Rect& screen, mcui::core::WidgetId id,
              const mcui::core::ScrollState* scroll, uint32_t now)
    {
        using namespace mcui::render;
        if (!scroll || !(scroll->max_offset > scroll->min_offset)) {
            reset();
            return;
        }
        const bool scrolling = scroll->dragging || scroll->active;
        if (scrolling) {
            _visible = true;
        } else if (_scrolling) {
            _settled_at = now;
        }
        _scrolling = scrolling;
        if (!_visible) return;

        const uint32_t elapsed = scrolling ? 0 : now - _settled_at;
        if (elapsed >= HoldMs + FadeMs) {
            reset();
            return;
        }
        const int opacity = elapsed <= HoldMs ? 255 : int((HoldMs + FadeMs - elapsed) * 255 / FadeMs);
        // The right edge is black. Shade the opaque paint so the overlapping caps fade with the arc.
        const auto gray = [opacity](int level) {
            const auto shade = uint8_t((level * opacity + 127) / 255);
            return Color::FromRgb(shade, shade, shade);
        };
        const int span       = HalfSweep * 2;
        const float range    = scroll->max_offset - scroll->min_offset;
        const float fraction = screen.height / (screen.height + range);
        const float position = std::isfinite(scroll->offset)
                                   ? std::clamp((scroll->offset - scroll->min_offset) / range, 0.0f, 1.0f)
                                   : 0.0f;
        const int length     = std::clamp(int(std::lround(span * fraction)), MinThumb, span);
        const int start      = -HalfSweep + int(std::lround((span - length) * position));
        const Point center{int16_t(screen.x + screen.width / 2), int16_t(screen.y + screen.height / 2)};
        const int16_t radius = std::min(screen.width, screen.height) / 2 - Inset;
        Canvas canvas(list, screen);
        drawArc(canvas, list, id, 0, center, radius, -HalfSweep, HalfSweep, gray(0x39));
        drawArc(canvas, list, id, 3, center, radius, start, start + length, gray(0xb2));
    }

private:
    static constexpr uint32_t HoldMs   = 450;
    static constexpr uint32_t FadeMs   = 180;
    static constexpr int16_t HalfSweep = 200;
    static constexpr int MinThumb      = 40;
    static constexpr int16_t Thickness = 4;
    static constexpr int16_t Inset     = 11;

    static void drawArc(mcui::render::Canvas& canvas, mcui::render::DisplayList& list, mcui::core::WidgetId id,
                        unsigned sub_id, mcui::render::Point center, int16_t radius, int16_t start, int16_t end,
                        mcui::render::Color color)
    {
        using mcui::kit::SubDrawId;
        using mcui::render::Rect;
        constexpr float Radians = std::numbers::pi_v<float> / 1800;
        constexpr int CapRadius = Thickness / 2;
        constexpr float Pad     = 2;
        const float a           = start * Radians;
        const float b           = end * Radians;
        const float sin_a       = std::sin(a);
        const float sin_b       = std::sin(b);
        const float cos_a       = std::cos(a);
        const float cos_b       = std::cos(b);
        const float inner       = radius - CapRadius - 0.5f;
        const float outer       = radius + CapRadius + 0.5f;
        const float near_cos    = start <= 0 && end >= 0 ? 1.0f : std::max(cos_a, cos_b);
        const int16_t left      = std::floor(center.x + inner * std::min(cos_a, cos_b) - Pad);
        const int16_t right     = std::ceil(center.x + outer * near_cos + Pad);
        const int16_t top       = std::floor(center.y + (start < 0 ? outer : inner) * sin_a - Pad);
        const int16_t bottom    = std::ceil(center.y + (end > 0 ? outer : inner) * sin_b + Pad);

        if (canvas.Arc(SubDrawId(id, sub_id), center, radius, Thickness, start, end, color)) {
            // MooncakeUI v1.8 uses the whole circle for Arc's command bounds.
            auto& cmd  = list.MutableData()[list.Count() - 1];
            cmd.bounds = cmd.bounds.Intersect(Rect{left, top, int16_t(right - left), int16_t(bottom - top)});
        }
        const auto cap = [&](unsigned index, float x, float y) {
            canvas.RoundRect(SubDrawId(id, index),
                             {int16_t(center.x + std::lround(radius * x) - CapRadius),
                              int16_t(center.y + std::lround(radius * y) - CapRadius), Thickness, Thickness},
                             CapRadius, color);
        };
        cap(sub_id + 1, cos_a, sin_a);
        cap(sub_id + 2, cos_b, sin_b);
    }

    bool _visible        = false;
    bool _scrolling      = false;
    uint32_t _settled_at = 0;
};

}  // namespace view
