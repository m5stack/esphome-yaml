// LVGL label, battery, date, network, and Wi-Fi glyph helpers for Tab5 HMI.

#pragma once

#include <cmath>
#include <cstdio>
#include <string>

namespace tab5_ui {

template<typename ObjT>
ObjT *label_at(ObjT *parent, bool last) {
  if (parent == nullptr)
    return nullptr;
  return lv_obj_get_child_by_type(parent, last ? -1 : 0, &lv_label_class);
}

inline lv_obj_t *first_label(lv_obj_t *parent) { return label_at(parent, false); }
inline lv_obj_t *last_label(lv_obj_t *parent) { return label_at(parent, true); }

inline const char *battery_glyph(float level, bool charging, bool present) {
  if (!present)
    return "\U000F06A5"; // mdi:power-plug
  if (level >= 90.0f)
    return charging ? "\U000F0085" : "\U000F0079"; // mdi:battery-charging-100 / mdi:battery
  if (level >= 70.0f)
    return charging ? "\U000F008A" : "\U000F0081"; // mdi:battery-charging-80 / mdi:battery-80
  if (level >= 50.0f)
    return charging ? "\U000F0089" : "\U000F007F"; // mdi:battery-charging-60 / mdi:battery-60
  if (level >= 30.0f)
    return charging ? "\U000F0088" : "\U000F007D"; // mdi:battery-charging-40 / mdi:battery-40
  return charging ? "\U000F0086" : "\U000F007B"; // mdi:battery-charging-20 / mdi:battery-20
}

inline std::string network_label(const std::string &ssid, const std::string &ip) {
  const bool has_ssid = !ssid.empty();
  const bool has_ip = !ip.empty() && ip != "0.0.0.0";
  if (has_ssid && has_ip)
    return ssid + " · " + ip;
  if (has_ssid)
    return ssid;
  if (has_ip)
    return ip;
  return "—";
}

inline const char *wifi_glyph(float dbm, bool connected) {
  if (!connected)
    return "\U000F05AA"; // mdi:wifi-off
  if (!std::isfinite(dbm))
    return "\U000F0922"; // mdi:wifi-strength-2
  if (dbm >= -55.0f)
    return "\U000F0928"; // mdi:wifi-strength-4
  if (dbm >= -65.0f)
    return "\U000F0925"; // mdi:wifi-strength-3
  if (dbm >= -75.0f)
    return "\U000F0922"; // mdi:wifi-strength-2
  return "\U000F091F"; // mdi:wifi-strength-1
}

}
