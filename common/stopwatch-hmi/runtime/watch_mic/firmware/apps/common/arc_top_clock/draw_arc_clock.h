/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <array>
#include <ArcClockFont.h>
#include <mooncake_ui/render/canvas.h>

namespace view {

inline constexpr int ArcClockWidth  = 114;
inline constexpr int ArcClockHeight = 36;
inline constexpr int ArcClockTop    = 4;

namespace detail {

template <const mcui::render::BitmapFont& Font>
inline constexpr int ArcPixelsPerByte = Font.bpp == mcui::render::FontBpp::k1Bit ? 8 : 2;

// Expand each packed row once. Keeping the row padding lets the glyph offsets address the atlas directly.
template <const mcui::render::BitmapFont& Font>
inline constexpr auto ArcClockAlpha = [] {
    constexpr int pixels_per_byte = ArcPixelsPerByte<Font>;
    constexpr int bits            = 8 / pixels_per_byte;
    constexpr int mask            = (1 << bits) - 1;
    std::array<uint8_t, Font.bitmap_size * pixels_per_byte> pixels{};
    for (size_t i = 0; i < Font.bitmap_size; ++i) {
        for (int pixel = 0; pixel < pixels_per_byte; ++pixel) {
            const int coverage                  = (Font.bitmap_data[i] >> (8 - bits * (pixel + 1))) & mask;
            pixels[i * pixels_per_byte + pixel] = coverage * (255 / mask);
        }
    }
    return pixels;
}();

}  // namespace detail

template <const mcui::render::BitmapFont& Font = ArcClockFont>
inline bool draw_arc_clock(mcui::render::Canvas& canvas, uint32_t first_id, mcui::render::PointF center,
                           float display_radius, int minute_of_day, mcui::render::Color color)
{
    using namespace mcui::render;
    static_assert(Font.line_height > 0);
    if (minute_of_day < 0 || minute_of_day >= 24 * 60) return false;

    const auto zero  = Font.FindGlyph('O') ? 'O' : '0';
    const auto digit = [zero](int value) { return value == 0 ? zero : '0' + value; };
    const int hour   = minute_of_day / 60;
    const int minute = minute_of_day % 60;
    const std::array<int, 5> text{digit(hour / 10), digit(hour % 10), ':', digit(minute / 10), digit(minute % 10)};

    std::array<const Glyph*, text.size()> glyphs{};
    int advance = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        glyphs[i] = Font.FindGlyph(text[i]);
        if (!glyphs[i]) return false;
        advance += glyphs[i]->x_advance;
    }
    if (advance <= 0) return false;

    constexpr float max_arc_advance = ArcClockWidth - 8.0F;
    const float scale           = std::min({1.0F, max_arc_advance / advance, float(ArcClockHeight) / Font.line_height});
    const float line_top        = ArcClockTop + (ArcClockHeight - Font.line_height * scale) / 2;
    const float baseline_radius = display_radius - line_top - Font.baseline * scale;
    if (!(baseline_radius > 0)) return false;

    constexpr int pixels_per_byte = detail::ArcPixelsPerByte<Font>;
    const auto origin             = Matrix2D::Translate(center.x, center.y);
    float arc_position            = -advance * scale / 2;
    for (size_t i = 0; i < glyphs.size(); ++i) {
        const auto& glyph        = *glyphs[i];
        const float half_advance = glyph.x_advance * scale / 2;
        const auto tangent       = Matrix2D::Rotate((arc_position + half_advance) / baseline_radius);
        arc_position += half_advance * 2;
        if (glyph.width == 0 || glyph.height == 0) continue;

        const int stride = (glyph.width + pixels_per_byte - 1) / pixels_per_byte * pixels_per_byte;
        const auto source =
            SurfaceView::FromAlpha8(detail::ArcClockAlpha<Font>.data() + glyph.bitmap_offset * pixels_per_byte,
                                    glyph.width, glyph.height, stride);
        const Matrix2D place_glyph{
            .a  = scale,
            .d  = scale,
            .tx = glyph.x_offset * scale - half_advance,
            .ty = glyph.y_offset * scale - baseline_radius,
        };
        const auto transform = Matrix2D::Multiply(origin, Matrix2D::Multiply(tangent, place_glyph));
        if (!canvas.AlphaMaskTransform(first_id + i, source, transform, color, SampleMode::kBilinear)) {
            return false;
        }
    }
    return true;
}

}  // namespace view
