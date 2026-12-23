/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <hal/hal.h>
#include <m5gfx_backend.h>

namespace {

class MooncakeDisplayBackend final : public mcui::backend::M5GfxBackend<lgfx::LGFX_Device> {
public:
    explicit MooncakeDisplayBackend(Hal& hal)
        : M5GfxBackend(hal.getDisplay(),
                       {
                           .align_x = 2,
                           .align_y = 2,
                           .use_dma = false,
                           // Match the panel buffer so M5GFX can copy packed rows without color conversion.
                           .byte_swap_565 = hal.getDisplay().getColorDepth() == lgfx::rgb565_2Byte,
                       }),
          _hal(hal)
    {
    }

    void BeginFrame(const mcui::render::Rect& area) override
    {
        _swap_bytes = _hal.getDisplay().getSwapBytes();
        _hal.beginDisplayFrame();
        M5GfxBackend::BeginFrame(area);
    }

    void EndFrame() override
    {
        M5GfxBackend::EndFrame();
        _hal.presentDisplayFrame();
        _hal.getDisplay().setSwapBytes(_swap_bytes);
    }

private:
    Hal& _hal;
    bool _swap_bytes = false;
};

}  // namespace

mcui::render::IDisplayBackend& Hal::getMooncakeDisplay()
{
    static MooncakeDisplayBackend backend(*this);
    return backend;
}

bool Hal::refreshMooncakeFrameIfNeeded(mcui::render::Compositor& compositor)
{
    if (!takeFrameInvalidation()) return false;
    compositor.InvalidateAll();
    return true;
}
