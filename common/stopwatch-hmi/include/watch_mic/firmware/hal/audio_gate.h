// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <cstddef>

namespace watchaudio {
// Only the PA is gated. Keep the ES8311, microphone, clocks and DMA alive.
// The hold covers the TX queue and short packet gaps, not an entire HA session.
struct PowerGate {
    bool enabled = false;
    uint32_t lastSignal = 0;
    static constexpr uint32_t holdMs = 160;
    bool feed(const int16_t* pcm, size_t frames, int volume, uint32_t now) {
        if (volume > 0) {
            for (size_t i = 0; i < frames; ++i) {
                if (pcm[i] > 3 || pcm[i] < -3) {
                    lastSignal = now;
                    return enabled = true;
                }
            }
        }
        if (volume <= 0 || now - lastSignal >= holdMs) enabled = false;
        return enabled;
    }
};
}  // namespace watchaudio
