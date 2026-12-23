// SPDX-License-Identifier: MIT
#pragma once
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/components/provisioning/provisioning.h"
#include "hal/wifi_status.h"

namespace stopwatch {
bool wifi_enabled();
void publish_wifi(WifiStatus status);

// Only the ESPHome loop touches the radio. The UI reads a locked snapshot.
inline void sync_wifi(esphome::wifi::WiFiComponent &radio) {
    WifiStatus state;
    state.enabled = wifi_enabled();
    if (!state.enabled) {
        if (!radio.is_disabled()) radio.disable();
    } else {
        if (radio.is_disabled()) radio.enable();
        state.mode = WifiMode::Connecting;
        if (radio.is_connected()) {
            char ssid[esphome::wifi::SSID_BUFFER_SIZE]{};
            state.ssid = radio.wifi_ssid_to(ssid);
            char ip[esphome::network::IP_ADDRESS_BUFFER_SIZE]{};
            state.ipAddress = radio.get_ip_addresses()[0].str_to(ip);
            state.connected = !state.ipAddress.empty() && state.ipAddress != "0.0.0.0";
            if (state.connected) state.mode = WifiMode::Connected;
        } else if (esphome::provisioning::global_provisioning_manager->closed()) {
            state.mode = WifiMode::Error;
        } else if (radio.is_ap_active()) {
            state.mode = WifiMode::ConfigAp;
            state.apSsid = radio.get_ap().get_ssid().c_str();
            char ip[esphome::network::IP_ADDRESS_BUFFER_SIZE]{};
            state.apUrl = std::string("http://") + radio.wifi_soft_ap_ip().str_to(ip);
        }
    }
    publish_wifi(std::move(state));
}
}  // namespace stopwatch
