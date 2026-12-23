#pragma once
#include <cstddef>

namespace watchha {
// The native API carries no turn id in audio or stream-end packets. Only an
// open stream may consume an end. Reset at every turn, including follow-ups.
struct AssistStream {
    bool open = false;
    bool ended = false;
    bool aborted = false;
    // Remain terminal across IDLE. Only the next accepted run opens the gate.
    bool abort() {
        const bool notify = accepting();
        aborted = true;
        open = false;
        ended = true;
        return notify;
    }
    void newRun() { aborted = false; reset(); }
    void reset() { open = false; ended = aborted; }
    bool start(bool expectingResponse) {
        if (!expectingResponse || open || ended) return false;
        open = true;
        return true;
    }
    bool accepting() const { return open && !ended; }
    bool finish() {
        if (!accepting()) return false;
        ended = true;
        return true;
    }
    bool followUp(bool requested, std::size_t bytes) const {
        return !aborted && requested && ended && bytes != 0;
    }
};
// UI posts under the same lock used by the ESPHome poll. A later page change
// cannot erase a pending exit. Never send API messages from the LVGL task.
struct AssistExit {
    bool pending = false;
    bool draining = false;
    void post() { pending = true; }
    bool take() {
        if (!pending) return false;
        pending = false;
        draining = true;
        return true;
    }
    bool hold(bool running) {
        if (!running) draining = false;
        return pending || draining;
    }
};
}  // namespace watchha
