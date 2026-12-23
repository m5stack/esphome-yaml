/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>

namespace stopwatch {

enum class WifiMode {
    Off,
    Connecting,
    Connected,
    ConfigAp,
    BadgeAp,
    Error,
};

struct WifiStatus {
    bool enabled    = false;
    WifiMode mode   = WifiMode::Off;
    bool connected  = false;
    bool configMode = false;
    bool badgeMode  = false;
    std::string ssid;
    std::string ipAddress;
    std::string apSsid;
    std::string apUrl;
    std::string message;

    bool operator==(const WifiStatus&) const = default;
};

}  // namespace stopwatch
