// SPDX-License-Identifier: MIT
#include "hal.h"
#include "utils/settings/settings.h"
#include <mutex>

namespace {
std::mutex wifi_lock;
Hal::WifiStatus current;
}

namespace stopwatch {
bool wifi_enabled() {
    std::lock_guard lock(wifi_lock);
    return current.enabled;
}
void publish_wifi(WifiStatus state) {
    std::lock_guard lock(wifi_lock);
    if (current.enabled == state.enabled) current = std::move(state);
}
}  // namespace stopwatch

void Hal::wifi_init() {
    setWifiEnabled(Settings("system").GetBool("wifi_enabled", true), false);
}
void Hal::setWifiEnabled(bool enabled, bool save) {
    if (save) Settings("system", true).SetBool("wifi_enabled", enabled);
    std::lock_guard lock(wifi_lock);
    current = {};
    current.enabled = enabled;
    current.mode = enabled ? WifiMode::Connecting : WifiMode::Off;
}
Hal::WifiStatus Hal::getWifiStatus() {
    std::lock_guard lock(wifi_lock);
    return current;
}
