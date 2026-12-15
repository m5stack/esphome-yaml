#pragma once

#include "esphome.h"
#include <array>
#include <cmath>
#include <initializer_list>
#include <map>
#include <deque>
#include "dial_input_capture.h"
#include "dial_camera_worker.h"

class DialUI {
 public:
  std::string media_id;
  std::string camera_origin;

  using Image = esphome::image::Image;
  std::function<void(int, int)> setting_write;

  void start(lv_obj_t *root, const std::array<std::array<Image *, 2>, 6> &art,
             const std::array<Image *, 8> &extras, const lv_font_t *font, const lv_font_t *big, const lv_font_t *weekday,
             esphome::api::APIServer *server,
             esphome::time::RealTimeClock *rtc, esphome::time::RealTimeClock *ha_clock,
             esphome::light::LightState *backlight) {
    root_ = root;
    font_ = font;
    big_ = big;
    weekday_font_ = weekday;
    server_ = server;
    rtc_ = rtc;
    ha_clock_ = ha_clock;
    backlight_ = backlight;
    for (size_t i = 0; i < art.size(); ++i) {
      for (size_t step = 0; step < 2; ++step) artwork_[i][step] = art[i][step]->get_lv_image_dsc();
    }
    for (size_t i = 0; i < extras.size(); ++i) extras_[i] = extras[i]->get_lv_image_dsc();
    prefs_ = esphome::global_preferences->make_preference<std::array<int, 3>>(0xD1A12026);
    prefs_.load(&last_percent_);
    configure("brightness", settings_[1]);
    dial_button_capture.start();
    dial_camera.start();
    render();
  }

  bool started() const { return root_ != nullptr; }

  void notice(const char *message) {
    if (!root_) return;
    toast_text_ = message;
    toast_until_ = millis() + 2200;
  }

  void configure(const std::string &key, float value) {
    if (key == "sleep") screen_off_min_ = settings_[0] = value;
    if (key == "brightness") {
      settings_[1] = value;
      if (backlight_ && !dark_) {
        auto call = backlight_->turn_on();
        call.set_brightness(value / 100.0f);
        call.perform();
      }
    }
    if (key == "delay") saver_delay_ = settings_[3] = value;
    settings_dirty_ = true;
  }

  void configure(const std::string &key, const std::string &value) {
    if (key == "light" || key == "fan")
      dim_override_[key == "light" ? 1 : 2] = value == "Enable" ? 1 : value == "Disable" ? -1 : 0;
    if (key == "zone") {
      const auto it = std::find_if(cities_.begin(), cities_.end(), [&value](const char *city) { return value == city; });
      if (it != cities_.end()) {
        settings_[2] = it - cities_.begin();
        if (rtc_ && ha_clock_) {
          esphome::time::set_global_tz(zones_[settings_[2]]);

        }
      }
    }
    settings_dirty_ = true;
  }

  void touch_start(int x, int y) {
    if (!root_) return;
    touching_ = true;
    touch_x_ = x;
    touch_y_ = y;
    drag_pos_ = pos_;
    setting_drag_origin_ = setting_position_;
    dragging_ = false;
    touch_consumed_ = wake();
  }

  void touch_move(int x, int y) {
    if (!root_ || sleep_ || touch_consumed_) return;
    activity_ = millis();
    if (!detail_ && (dragging_ || std::abs(x - touch_x_) > 10)) {
      dragging_ = true;
      pos_ = target_ = drag_pos_ - (x - touch_x_) / 88.0f;
      selected_ = wrap_slot(std::lround(pos_));
    }
    if (detail_ && selected_ == 0 && (dragging_ || std::abs(y - touch_y_) > 12)) {
      dragging_ = true;
      settings_edit_ = false;
      settings_dirty_ = true;
      setting_position_ = std::clamp(setting_drag_origin_ + (touch_y_ - y) / 45.0f, 0.0f, 3.0f);
      setting_target_ = setting_position_;
      setting_row_ = std::lround(setting_position_);
    }
  }

  void touch_end() {
    touching_ = false;
    if (!root_) return;
    if (!detail_ && dragging_) target_ = std::round(pos_);
    if (detail_ && selected_ == 0) {
      setting_target_ = std::round(setting_position_);
      setting_row_ = std::lround(setting_target_);
    }
  }

  void rotate(int direction) {
    if (!root_ || wake()) return;
    if (!detail_) {
      target_ += direction;
      selected_ = wrap_slot(std::lround(target_));
      return;
    }
    if (selected_ == 0) {
      if (!settings_edit_) {
        setting_row_ = std::clamp(setting_row_ + direction, 0, 3);
        setting_target_ = setting_row_;
        return;
      }
      int step = setting_row_ == 1 ? 5 : 1;
      int next = settings_[setting_row_] + direction * step;
      constexpr std::array<int, 4> lo{0, 20, 0, 5};
      constexpr std::array<int, 4> hi{60, 100, 15, 59};
      if (setting_row_ == 2)
        next = (next + hi[setting_row_] + 1) % (hi[setting_row_] + 1);
      else
        next = std::clamp(next, lo[setting_row_], hi[setting_row_]);
      if (setting_write) setting_write(setting_row_, next);
    } else if (selected_ == 1 || selected_ == 2) {
      int step = millis() - last_turn_ < 40 ? 3 : 1;
      last_turn_ = millis();
      if (!can_control()) return;
      if (!dimmable()) return;
      int base = pending_dim_ >= 0 ? pending_dim_ : on() ? percent() : last_percent_[selected_];
      set_dim(std::clamp(base + step * direction, 0, 100), 260);
    } else if (selected_ == 3) {
      if (mode_popup_) {
        if (!modes_.empty()) mode_index_ = (int(mode_index_) + direction + int(modes_.size())) % modes_.size();
        update_mode_overlay();
      } else adjust_temperature(direction);
    } else if (selected_ == 4 && (features() & 4) && can_control()) {
      auto base = pending_value_ >= 0 ? pending_value_ : number("volume_level", 0) * 100;
      queue_value(std::clamp(base + direction * 2, 0.0f, 100.0f), 300);
    }
  }

  void press() {
    if (!root_ || wake()) return;
    if (!detail_) {
      detail_ = true;
      settings_edit_ = false;
      redraw_ = true;
      return;
    }
    if (mode_popup_) { choose_mode(mode_index_); return; }
    if (selected_ == 0) {
      settings_edit_ = !settings_edit_;
      setting_position_ = setting_target_ = setting_row_;
      settings_dirty_ = true;
    } else if (selected_ == 1 || selected_ == 2) { flush(); toggle_dim(); }
    else if (selected_ == 3) { flush(); activate(3); }
    else if (selected_ == 4) media(1);
  }

  void exit_detail() {
    if (!detail_) return;
    flush();
    detail_ = false;
    settings_edit_ = false;
    mode_popup_ = false;
    hold_dim_ = -1;
    hold_value_ = -1;
    clicks_.reset();
    redraw_ = true;
  }

  void tick() {
    if (!root_) return;
    uint32_t stamp;
    while (dial_button_capture.pop(stamp)) {
      auto result = clicks_.press(stamp);
      if (result == dial_logic::ClickClassifier::DOUBLE) {
        if (!wake()) exit_detail();
      } else if (result == dial_logic::ClickClassifier::SINGLE) press();
    }
    if (clicks_.poll(uint32_t(esp_timer_get_time() / 1000)) == dial_logic::ClickClassifier::SINGLE) press();
    const uint32_t now = millis();
    if (sleep_ && setup_screen_ != !connected()) redraw_ = true;
    {
      struct tm local{};
      const auto epoch = rtc_->timestamp_now();
      if (esphome::time::epoch_to_local_tm(epoch, zones_[settings_[2]], &local))
        clock_ = esphome::ESPTime::from_c_tm(&local, epoch);
    }
    const uint32_t idle = now - activity_;
    if (screen_off_min_ && idle >= screen_off_min_ * 60000u && !dark_) {
      auto call = backlight_->turn_off();
      call.set_save(false);
      call.perform();
      dark_ = true;
      lv_display_enable_invalidation(lv_obj_get_display(root_), false);
    }
    if (!sleep_ && !(detail_ && selected_ == 5) && idle >= saver_delay_ * 1000u) {
      flush();
      sleep_ = true;
      redraw_ = true;
      }
    if (pending_at_ && (int32_t)(now - pending_at_) >= 0) flush();
    if (prefs_due_ && (int32_t)(now - prefs_due_) >= 0) {
      prefs_due_ = 0;
      prefs_.save(&last_percent_);
    }
    if (redraw_ && !dark_) {
      redraw_ = false;
      render();
    }
    if (dark_) { send_next_action(); return; }
    if (sleep_ && clock_label_ && now - visual_tick_ >= 1000) {
      visual_tick_ = now;
      update_clock();
    }
    if (!sleep_ && !detail_) {
      update_carousel();
      set_text(clock_label_, clock_.is_valid() ? clock_.strftime("%H:%M") : "--:--");
    }
    if (!sleep_ && detail_ && selected_ == 0) update_settings();
    if (preview_) {
      if (auto *frame = dial_camera.take_frame()) {
        lv_image_set_src(preview_, frame);
        lv_obj_invalidate(preview_);
        last_frame_ = now;
      }
    }
    if (!sleep_ && detail_ && selected_ == 2 && art_) update_fan(now);
    if (!sleep_ && detail_ && selected_ == 4 && now - visual_tick_ >= 40) {
      visual_tick_ = now;
      update_music(now);
    }
    if (preview_ && now - last_camera_request_ >= 420) refresh_camera();
    if (now - status_tick_ >= 16) {
      status_tick_ = now;
      if (status_) update_status();
      if (connect_) lv_obj_set_style_bg_color(connect_, lv_color_hex(connected() ? 0x2EAE75 : 0xD85555), 0);
      if (toast_) {
        bool visible = (int32_t)(toast_until_ - now) > 0;
        set_text(toast_, visible ? toast_text_ : "");
        lv_obj_set_style_bg_opa(toast_, visible ? LV_OPA_90 : LV_OPA_TRANSP, 0);
      }
      check_actions(now);
    }
    // UI/input work finishes before the next queued network action is sent.
    send_next_action();
  }

  void prepare_music_rebind() {
    std::erase_if(actions_, [](const Action &a) { return a.slot == 4; });
    std::erase_if(confirmations_, [](const Action &a) { return a.slot == 4; });
    values_[4].clear();
    predicted_[4].clear();
    entities_[4].clear();
    if (selected_ == 4) { pending_value_ = -1; pending_at_ = 0; hold_value_ = -1; }
  }

  void bind(size_t slot, const std::string &entity) {
    static const char *domains[] = {"", "light.", "fan.", "climate.", "media_player.", "camera.", "input_text."};
    std::string prefix(domains[slot]);
    if (entity.compare(0, prefix.size(), prefix) != 0 || entity.size() <= prefix.size() ||
        entity.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_", prefix.size()) != std::string::npos) {
      return;
    }
    entities_[slot] = entity;
    watch(slot, nullptr);
    if (slot == 1) for (auto *a : {"brightness", "supported_color_modes"}) watch(slot, a);
    if (slot == 2) for (auto *a : {"percentage", "percentage_step", "supported_features"}) watch(slot, a);
    if (slot == 3) {
      for (auto *attr : {"temperature", "min_temp", "max_temp", "target_temp_step",
                         "hvac_modes", "fan_modes", "fan_mode"}) watch(slot, attr);
    }
    if (slot == 4) {
      for (auto *attr : {"media_title", "media_artist", "supported_features", "volume_level"}) watch(slot, attr);
    }
    if (slot == 5) watch(slot, "entity_picture");
  }

 private:
  static constexpr std::array<const char *, 6> titles_{"SETTINGS", "LIGHT", "FAN", "AC", "MUSIC", "CAMERA"};
  static constexpr std::array<uint32_t, 6> accents_{0x2DD494, 0xFFC53D, 0x2EC4F1, 0x3875D8, 0xAC78F5, 0xFF426B};
  static constexpr std::array<const char *, 16> cities_{"Honolulu", "Los Angeles", "Denver", "Chicago", "New York", "Sao Paulo", "London", "Berlin", "Cairo", "Moscow", "Dubai", "Karachi", "Bangkok", "Beijing", "Tokyo", "Sydney"};
  using ZoneRule = esphome::time::DSTRuleType;
  static constexpr std::array<esphome::time::ParsedTimezone, 16> zones_{{
    {36000, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {28800, 25200, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 3, 2, 0}, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 11, 1, 0}},
    {25200, 21600, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 3, 2, 0}, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 11, 1, 0}},
    {21600, 18000, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 3, 2, 0}, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 11, 1, 0}},
    {18000, 14400, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 3, 2, 0}, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 11, 1, 0}},
    {10800, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {0, -3600, {3600, 0, ZoneRule::MONTH_WEEK_DAY, 3, 5, 0}, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 10, 5, 0}},
    {-3600, -7200, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 3, 5, 0}, {10800, 0, ZoneRule::MONTH_WEEK_DAY, 10, 5, 0}},
    {-7200, -10800, {0, 0, ZoneRule::MONTH_WEEK_DAY, 4, 5, 5}, {86400, 0, ZoneRule::MONTH_WEEK_DAY, 10, 5, 4}},
    {-10800, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-14400, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-18000, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-25200, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-28800, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-32400, 0, {0, 0, ZoneRule::NONE, 0, 0, 0}, {0, 0, ZoneRule::NONE, 0, 0, 0}},
    {-36000, -39600, {7200, 0, ZoneRule::MONTH_WEEK_DAY, 10, 1, 0}, {10800, 0, ZoneRule::MONTH_WEEK_DAY, 4, 1, 0}},
  }};
  static constexpr std::array<const char *, 4> setting_names_{"Sleep", "Brightness", "Time Zone", "Screensaver"};
  lv_obj_t *root_{}, *status_{}, *clock_label_{}, *secondary_{}, *preview_{}, *connect_{}, *toast_{}, *art_{}, *arc_{}, *power_{}, *spinner_{}, *live_{}, *mode_label_{}, *progress_{};
  std::array<lv_obj_t *, 6> carousel_{}, dots_{}, device_dots_{};
  std::array<int, 6> size_index_{};
  std::array<lv_obj_t *, 8> eq_{};
  std::array<lv_obj_t *, 5> media_controls_{};
  esphome::time::RealTimeClock *rtc_{}, *ha_clock_{};
  esphome::light::LightState *backlight_{};
  esphome::api::APIServer *server_{};
  const lv_font_t *font_{}, *big_{}, *weekday_font_{};
  std::array<std::array<const lv_image_dsc_t *, 2>, 6> artwork_{};
  std::array<const lv_image_dsc_t *, 8> extras_{};
  std::array<std::string, 7> entities_{};
  std::array<std::map<std::string, std::string>, 7> values_{};
  std::array<int, 3> last_percent_{0, 100, 33}, dim_override_{};
  std::array<int, 4> settings_{0, 100, 13, 5};
  esphome::ESPPreferenceObject prefs_{};
  esphome::ESPTime clock_{};
  std::string camera_url_, toast_text_, last_mode_{"cool"};
  std::vector<std::string> modes_;
  unsigned mode_index_{}, saver_delay_{5}, screen_off_min_{0}, fan_frame_{};
  int selected_{}, setting_row_{1}, drag_setting_{}, touch_x_{}, touch_y_{}, pending_dim_{-1};
  float pos_{}, target_{}, drag_pos_{}, last_carousel_{-100}, pending_value_{-1}, demo_temp_{24};
  unsigned demo_fan_{};
  bool touching_{}, detail_{}, sleep_{}, dark_{}, dragging_{}, touch_consumed_{}, redraw_{}, mode_popup_{}, suppress_arc_{}, dim_drag_{}, demo_on_{true};
  uint32_t activity_{millis()}, woke_{}, toast_until_{}, pending_at_{},
           hold_until_{}, last_camera_request_{}, last_frame_{}, opened_camera_{}, visual_tick_{}, status_tick_{},
           last_fan_{}, last_turn_{}, media_position_seen_{};
  int hold_dim_{-1};
  float hold_value_{-1};

  static int wrap_slot(int n) { return (n % 6 + 6) % 6; }
  bool connected() const { return server_->is_connected_with_state_subscription(); }
  bool wake() {
    activity_ = millis();
    if (dark_) {
      dark_ = false;
      woke_ = millis();
      sleep_ = true;
      lv_display_enable_invalidation(lv_obj_get_display(root_), true);
      auto call = backlight_->turn_on();
      call.set_brightness(settings_[1] / 100.0f);
      call.set_save(false);
      call.perform();
      redraw_ = true;
      return true;
    }
    if (!sleep_) return false;
    if (woke_ && millis() - woke_ < 1000) return true;
    sleep_ = false;

    redraw_ = true;
    return true;
  }

  void watch(size_t slot, const char *attribute) {
    esphome::optional<std::string> attr;
    if (attribute) attr = attribute;
    server_->subscribe_home_assistant_state(
      entities_[slot], attr, std::function<void(esphome::StringRef)>([this, slot, attr](esphome::StringRef state) {
        values_[slot][attr.value_or("")] = state.str();
        if (slot == 6) media_id = state.str();
        if (slot == 4 && attr == "media_position") media_position_seen_ = millis();
      }));
  }

  const std::string &raw_value(int slot, const std::string &attribute) const {
    static const std::string empty;
    auto found = values_[slot].find(attribute);
    return found == values_[slot].end() ? empty : found->second;
  }

  const std::string &value(const char *attribute = "") const {
    auto predicted = predicted_[selected_].find(attribute);
    if (predicted != predicted_[selected_].end() && int32_t(prediction_until_[selected_] - millis()) > 0)
      return predicted->second;
    return raw_value(selected_, attribute);
  }

  float number(const char *attribute, float fallback) const {
    const auto &raw = value(attribute);
    char *end = nullptr;
    float result = strtof(raw.c_str(), &end);
    return end == raw.c_str() || !std::isfinite(result) ? fallback : result;
  }

  bool available() const {
    return server_->is_connected_with_state_subscription() && !entities_[selected_].empty() &&
           !raw_value(selected_, "").empty() && raw_value(selected_, "") != "unavailable" && raw_value(selected_, "") != "unknown";
  }

  std::string camera_snapshot_url() const {
    auto origin = camera_origin;
    while (!origin.empty() && origin.back() == '/') origin.pop_back();
    size_t host = origin.rfind("https://", 0) == 0 ? 8 :
                  origin.rfind("http://", 0) == 0 ? 7 : 0;
    if (!host || origin.size() <= host || origin.find_first_of("/?#@ \\\r\n\t", host) != std::string::npos)
      return {};
    const std::string prefix = "/api/camera_proxy/" + entities_[5] + "?token=";
    const auto &path = value("entity_picture");
    if (path.rfind(prefix, 0) != 0 || path.size() <= prefix.size() ||
        path.find_first_not_of("0123456789abcdefABCDEF", prefix.size()) != std::string::npos)
      return {};
    return origin + path + "&width=240&height=240";
  }

  void refresh_camera() {
    last_camera_request_ = millis();
    if (!available()) return;
    auto url = camera_snapshot_url();
    if (!url.empty()) dial_camera.request(url);
  }

  bool on() const {
    return available() && value() != "off" && value() != "idle" && value() != "standby";
  }

  int features() const { return number("supported_features", 0); }

  bool can_control() {
    if (available()) return true;
    notice(!connected() ? "HA offline" : entities_[selected_].empty() ? "Not bound" : "Unavailable");
    return false;
  }

  struct Action {
    int slot{};
    std::string entity, service, attribute, expected, previous;
    std::vector<std::pair<std::string, std::string>> data;
    uint32_t deadline{};
  };
  std::deque<Action> actions_, confirmations_;
  std::array<std::map<std::string, std::string>, 7> predicted_;
  std::array<uint32_t, 7> prediction_until_{};
  uint32_t last_send_{};

  void call(const std::string &action,
            std::initializer_list<std::pair<const char *, std::string>> params = {},
            const char *check = nullptr) {
    if (!can_control()) return;
    if (actions_.size() >= 12) { notice("Busy"); return; }
    Action item;
    item.slot = selected_;
    item.entity = entities_[selected_];
    item.service = action;
    item.attribute = check ? check : "";
    item.previous = raw_value(selected_, item.attribute);
    for (const auto &param : params) item.data.emplace_back(param.first, param.second);
    const auto suffix = action.substr(action.find('.') + 1);
    if (suffix == "turn_off") item.expected = "off";
    else if (suffix == "turn_on") item.expected = "on";
    else if (suffix == "media_play" || suffix == "play_media") item.expected = "playing";
    else if (suffix == "media_pause") item.expected = "paused";
    for (const auto &param : item.data) {
      if (param.first == "brightness_pct") {
        item.attribute = "brightness";
        item.expected = std::to_string(std::lround(std::stof(param.second) * 2.55f));
        predicted_[selected_][""] = "on";
      } else if (param.first == "percentage") {
        item.attribute = "percentage"; item.expected = param.second;
        predicted_[selected_][""] = std::stof(param.second) > 0 ? "on" : "off";
      } else if (param.first == "hvac_mode") item.expected = param.second;
      else if (param.first == "temperature" || param.first == "fan_mode" ||
               param.first == "volume_level" || param.first == "repeat") {
        item.attribute = param.first; item.expected = param.second;
      } else if (param.first == "shuffle") {
        item.attribute = "shuffle"; item.expected = param.second == "true" ? "on" : "off";
      }
    }
    if (suffix == "media_next_track" || suffix == "media_previous_track") {
      // Tracks can legitimately repeat or have identical metadata.
      item.attribute.clear();
      item.expected.clear();
    }
    item.previous = raw_value(selected_, item.attribute);
    if (!item.expected.empty()) {
      predicted_[selected_][item.attribute] = item.expected;
      prediction_until_[selected_] = millis() + 3500;
    }
    actions_.push_back(std::move(item));
    status_tick_ = 0;
  }

  void send_next_action() {
    if (actions_.empty() || millis() - last_send_ < 35) return;
    Action item = std::move(actions_.front());
    actions_.pop_front();
    last_send_ = millis();
    if (!connected()) { notice("HA offline"); predicted_[item.slot].clear(); return; }
    esphome::api::HomeassistantActionRequest request;
    request.service = esphome::ProgmemStringRef(item.service.data(), item.service.size());
    request.data.init(item.data.size() + 1);
    auto &target = request.data.emplace_back();
    target.key = esphome::ProgmemStringRef("entity_id", 9);
    target.value = esphome::ProgmemStringRef(item.entity.data(), item.entity.size());
    for (const auto &param : item.data) {
      auto &entry = request.data.emplace_back();
      entry.key = esphome::ProgmemStringRef(param.first.data(), param.first.size());
      entry.value = esphome::ProgmemStringRef(param.second.data(), param.second.size());
    }
    server_->send_homeassistant_action(request);
    if (!item.expected.empty()) {
      std::erase_if(confirmations_, [&](const Action &old) {
        return old.slot == item.slot && old.attribute == item.attribute;
      });
      item.deadline = millis() + 3000;
      confirmations_.push_back(std::move(item));
    }
  }

  static bool matches(const std::string &actual, const std::string &expected, const std::string &attribute) {
    if (actual == expected) return true;
    char *end_a, *end_b;
    float a = strtof(actual.c_str(), &end_a), b = strtof(expected.c_str(), &end_b);
    return end_a != actual.c_str() && !*end_a && end_b != expected.c_str() && !*end_b &&
           std::isfinite(a) && std::isfinite(b) && std::abs(a - b) < (attribute == "brightness" || attribute == "percentage" ? 1.01f : .01f);
  }

  void check_actions(uint32_t now) {
    for (auto it = confirmations_.begin(); it != confirmations_.end();) {
      bool done = matches(raw_value(it->slot, it->attribute), it->expected, it->attribute);
      bool expired = int32_t(now - it->deadline) >= 0;
      if (done || expired) {
        if (!done) {
          notice(connected() ? "No response" : "HA offline");
          predicted_[it->slot].clear();
          if (it->slot == selected_) { hold_until_ = 0; hold_dim_ = -1; hold_value_ = -1; }
        }
        it = confirmations_.erase(it);
      } else ++it;
    }
    for (int slot = 0; slot < 7; ++slot)
      if (int32_t(now - prediction_until_[slot]) >= 0) predicted_[slot].clear();
  }

  bool holding() const { return (int32_t)(hold_until_ - millis()) > 0; }

  bool dimmable() const {
    if (dim_override_[selected_]) return dim_override_[selected_] > 0;
    if (selected_ == 2) return (features() & 1) || !value("percentage").empty();
    const auto &modes = value("supported_color_modes");
    return modes.empty() ? !value("brightness").empty() :
      modes.find("brightness") != std::string::npos || modes.find("color_temp") != std::string::npos ||
      modes.find("rgb") != std::string::npos || modes.find("'hs'") != std::string::npos ||
      modes.find("'xy'") != std::string::npos || modes.find("'white'") != std::string::npos;
  }

  int percent() const {
    if (pending_dim_ >= 0) return pending_dim_;
    if (holding() && hold_dim_ >= 0) return hold_dim_;
    if (!on()) return 0;
    return std::clamp(int(std::lround(selected_ == 1 ?
      number("brightness", last_percent_[1] * 2.55f) / 2.55f :
      number("percentage", last_percent_[2]))), 0, 100);
  }

  void set_dim(int value, uint32_t delay) {
    pending_dim_ = value;
    pending_at_ = delay ? millis() + delay : 0;
  }

  void queue_value(float value, uint32_t delay) {
    pending_value_ = value;
    pending_at_ = millis() + delay;
  }

  void flush() {
    pending_at_ = 0;
    if (pending_dim_ >= 0 && (selected_ == 1 || selected_ == 2)) {
      int pct = pending_dim_;
      pending_dim_ = -1;
      hold_dim_ = pct;
      hold_until_ = millis() + 1500;
      if (pct > 0) {
        last_percent_[selected_] = pct;
        prefs_due_ = millis() + 1200;
      }
      if (selected_ == 1) {
        if (pct) call("light.turn_on", {{"brightness_pct", std::to_string(pct)}}, "brightness");
        else call("light.turn_off", {}, "");
      } else {
        if (pct) call("fan.set_percentage", {{"percentage", std::to_string(pct)}}, "percentage");
        else call("fan.turn_off", {}, "");
      }
    }
    if (pending_value_ < 0) return;
    float next = pending_value_;
    pending_value_ = -1;
    hold_value_ = next;
    hold_until_ = millis() + (selected_ == 3 ? 4000 : 1500);
    if (selected_ == 3) call("climate.set_temperature", {{"temperature", std::to_string(next)}}, "temperature");
    if (selected_ == 4) call("media_player.volume_set", {{"volume_level", std::to_string(next / 100)}}, "volume_level");
  }

  void toggle_dim() {
    if (!can_control()) return;
    bool enabled = dimmable();
    bool active = enabled ? percent() > 0 : on();
    if (enabled) {
      if (active) {
        last_percent_[selected_] = percent();
        prefs_due_ = millis() + 1200;
      }
      set_dim(active ? 0 : last_percent_[selected_], 0);
      flush();
    } else {
      call(selected_ == 1 ? (active ? "light.turn_off" : "light.turn_on") :
                           (active ? "fan.turn_off" : "fan.turn_on"), {}, "");
    }
  }

  std::vector<std::string> options(const char *attribute) const {
    std::vector<std::string> result;
    const auto &raw = value(attribute);
    for (size_t pos = 0; pos < raw.size();) {
      pos = raw.find_first_of("'\"", pos);
      if (pos == std::string::npos) break;
      size_t end = raw.find(raw[pos], pos + 1);
      if (end == std::string::npos) break;
      result.push_back(raw.substr(pos + 1, end - pos - 1));
      pos = end + 1;
    }
    return result;
  }

  std::string mode() const {
    if (entities_[3].empty() || value() == "off" || value().empty()) return last_mode_;
    return value();
  }

  static const char *mode_name(const std::string &mode) {
    if (mode == "cool") return "Cool";
    if (mode == "heat") return "Heat";
    if (mode == "dry") return "Dry";
    if (mode == "fan_only") return "Fan";
    if (mode == "auto") return "Auto";
    return "AC";
  }

  uint32_t mode_color() const {
    auto m = mode();
    if (m == "heat") return 0xDC643F;
    if (m == "dry") return 0xB7802B;
    if (m == "fan_only") return 0x28978A;
    if (m == "auto") return 0x8361BF;
    return accents_[3];
  }

  float temperature() const {
    if (entities_[3].empty()) return demo_temp_;
    if (pending_value_ >= 0) return pending_value_;
    if (holding() && hold_value_ >= 0) return hold_value_;
    return number("temperature", NAN);
  }

  void adjust_temperature(int direction) {
    auto m = mode();
    if (m == "auto") return;
    bool demo = entities_[3].empty();
    if (!demo && !can_control()) return;
    if (m == "fan_only") {
      if (demo) { demo_fan_ = (demo_fan_ + direction + 3) % 3; return; }
      auto fans = options("fan_modes");
      if (fans.empty()) return;
      int current = std::find(fans.begin(), fans.end(), value("fan_mode")) - fans.begin();
      int next = (current + direction + int(fans.size())) % int(fans.size());
      call("climate.set_fan_mode", {{"fan_mode", fans[next]}}, "fan_mode");
      return;
    }
    float t = temperature();
    if (!std::isfinite(t)) return;
    float minimum = std::max(number("min_temp", 16), m == "dry" ? 18.0f : -100.0f);
    float maximum = number("max_temp", 30);
    if (minimum > maximum) return;
    t = std::clamp(t + direction * number("target_temp_step", 1), minimum, maximum);
    if (demo) demo_temp_ = t;
    else queue_value(t, 400);
  }

  void open_modes() {
    if (entities_[3].empty()) modes_ = {"heat", "cool", "dry", "fan_only", "auto"};
    else {
      modes_ = options("hvac_modes");
      std::erase_if(modes_, [](const std::string &m) { return std::string_view(mode_name(m)) == "AC"; });
    }
    if (modes_.empty()) { notice("No modes"); return; }
    mode_index_ = 0;
    auto current = std::find(modes_.begin(), modes_.end(), mode());
    if (current != modes_.end()) mode_index_ = current - modes_.begin();
    mode_popup_ = true;
    create_mode_overlay();
  }

  void choose_mode(size_t index) {
    if (index >= modes_.size()) return;
    flush();
    last_mode_ = modes_[index];
    hold_value_ = -1;
    if (!entities_[3].empty()) call("climate.set_hvac_mode", {{"hvac_mode", last_mode_}}, "");
    mode_popup_ = false;
    close_mode_overlay();
  }

  bool shuffled() const {
    const auto &state = value("shuffle");
    return state == "on" || state == "true" || state == "True";
  }

  void media(int action) {
    if (!can_control()) return;
    int supported = features();
    if (action == 0 && (supported & 16)) call("media_player.media_previous_track", {}, "media_title");
    if (action == 2 && (supported & 32)) call("media_player.media_next_track", {}, "media_title");
    if (action == 1) {
      if ((value() == "idle" || value() == "off") && (supported & 512) &&
          !media_id.empty() && media_id != "unknown" && media_id != "unavailable") {
        std::string type = "music";
        for (const char *kind : {"playlist", "track", "radio"})
          if (media_id.rfind(std::string("library://") + kind, 0) == 0) type = kind;
        call("media_player.play_media", {{"media_content_id", media_id}, {"media_content_type", type}}, "");
      } else if (value() == "playing" && (supported & 1)) call("media_player.media_pause", {}, "");
      else if (supported & 16384) call("media_player.media_play", {}, "");
    }

  }

  static void set_text(lv_obj_t *obj, const std::string &text) {
    if (obj && text != lv_label_get_text(obj)) lv_label_set_text(obj, text.c_str());
  }

  lv_obj_t *label(const char *text, int x, int y, int width, uint32_t color, bool large = false, lv_obj_t *parent = nullptr) {
    auto *obj = lv_label_create(parent ? parent : root_);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_font(obj, large ? big_ : font_, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(obj, text);
    lv_obj_set_pos(obj, x, y);
    return obj;
  }

  lv_obj_t *picture(const lv_image_dsc_t *image, int x, int y, lv_obj_t *parent = nullptr) {
    auto *obj = lv_image_create(parent ? parent : root_);
    if (image) lv_image_set_src(obj, image);
    lv_obj_set_pos(obj, x, y);
    return obj;
  }

  lv_obj_t *shape(int x, int y, int w, int h, int radius, uint32_t color) {
    auto *obj = lv_obj_create(root_);
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    return obj;
  }

  void click(lv_obj_t *obj, int action) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(obj, reinterpret_cast<void *>(static_cast<intptr_t>(action)));
    lv_obj_add_event_cb(obj, [](lv_event_t *event) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(event));
      auto *obj = lv_event_get_target_obj(event);
      if (ui->dragging_ || ui->touch_consumed_ || ui->wake()) return;
      ui->activate(static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(obj))));
    }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(obj, [](lv_event_t *event) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(event));
      if (ui->touch_consumed_) return;
      auto *target = lv_event_get_target_obj(event);
      if (lv_event_get_code(event) == LV_EVENT_PRESSED)
        lv_obj_set_style_opa(target, LV_OPA_70, 0);
      if (ui->detail_ && (ui->selected_ == 1 || ui->selected_ == 2) && ui->art_)
        lv_obj_set_style_opa(ui->art_, LV_OPA_70, 0);
      if (ui->halo_) lv_obj_set_style_opa(ui->halo_, LV_OPA_70, 0);

    }, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(obj, [](lv_event_t *event) {
      lv_obj_set_style_opa(lv_event_get_target_obj(event), LV_OPA_COVER, 0);
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(event));
      if (ui->art_) lv_obj_set_style_opa(ui->art_, LV_OPA_COVER, 0);
      if (ui->halo_) lv_obj_set_style_opa(ui->halo_, LV_OPA_COVER, 0);
    }, LV_EVENT_RELEASED, this);
  }

  void activate(int action) {
    if (action >= 100 && action < 106) {
      int slot = action - 100;
      if (slot == selected_) press();
      else target_ = pos_ + std::remainder(float(slot) - pos_, 6.0f);
      return;
    }
    if (action >= 30) { media(action - 30); return; }
    if (action >= 20) { choose_mode(action - 20); return; }
    if (action >= 10) { clicks_.reset(); setting_row_ = action - 10; setting_target_ = setting_row_; settings_edit_ = true; settings_dirty_ = true; return; }
    if (action == 1) toggle_dim();
    if (action == 2) open_modes();
    if (action == 3) {
      if (entities_[3].empty()) demo_on_ = !demo_on_;
      else {
        if (on()) last_mode_ = mode();
        call("climate.set_hvac_mode", {{"hvac_mode", on() ? "off" : last_mode_}}, "");
      }
    }
    if (action == 4) { mode_popup_ = false; close_mode_overlay(); }
  }

  lv_obj_t *button(const char *title, int x, int y, int w, int h, uint32_t color, int action, uint32_t text = 0xFFFFFF) {
    auto *obj = shape(x, y, w, h, h / 2, color);
    if (title) {
      auto *caption = label(title, 0, 0, w, text, false, obj);
      // Align using the font's actual line height, not an assumed 20px height.
      lv_obj_align(caption, LV_ALIGN_CENTER, 0, 0);
    }
    click(obj, action);
    return obj;
  }

  void make_arc(uint32_t color, bool input) {
    arc_ = lv_arc_create(root_);
    lv_obj_set_size(arc_, 212, 212);
    lv_obj_center(arc_);
    lv_arc_set_bg_angles(arc_, 0, 360);
    lv_arc_set_rotation(arc_, 270);
    lv_arc_set_range(arc_, 0, 100);
    lv_obj_set_style_arc_width(arc_, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_, lv_color_hex(0xDDE3E8), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);
    if (!input) lv_obj_clear_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
    if (!input) return;
    lv_obj_add_event_cb(arc_, [](lv_event_t *e) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(e));
      if (ui->suppress_arc_ || ui->touch_consumed_ || ui->sleep_ || !ui->available() || !ui->dimmable()) return;
      if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        ui->dim_drag_ = true;
        ui->set_dim(lv_arc_get_value(ui->arc_), 0);
      } else if (ui->dim_drag_) {
        ui->dim_drag_ = false;
        ui->flush();
      }
    }, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(arc_, [](lv_event_t *e) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(e));
      if (ui->dim_drag_) {
        ui->dim_drag_ = false;
        ui->flush();
      }
    }, LV_EVENT_RELEASED, this);
  }

  void arc_value(int v) {
    if (!arc_ || lv_arc_get_value(arc_) == v) return;
    suppress_arc_ = true;
    lv_arc_set_value(arc_, v);
    suppress_arc_ = false;
  }

  lv_obj_t *slider_{}, *halo_{};
  bool slider_drag_{}, slider_sync_{}, slider_enabled_{};
  uint32_t fan_angle_{};

  void make_slider(uint32_t color) {
    slider_ = lv_slider_create(root_);
    lv_obj_set_size(slider_, 100, 6);
    lv_obj_set_pos(slider_, 70, 222);
    lv_slider_set_range(slider_, 0, 100);
    lv_obj_set_style_bg_color(slider_, lv_color_hex(0x252D39), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider_, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider_, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider_, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(slider_, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider_, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider_, 0, LV_PART_KNOB);
    lv_obj_set_ext_click_area(slider_, 10);
    lv_obj_add_event_cb(slider_, [](lv_event_t *event) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(event));
      if (ui->slider_sync_ || !ui->slider_enabled_ || ui->touch_consumed_) return;
      if (lv_event_get_code(event) == LV_EVENT_VALUE_CHANGED) {
        ui->slider_drag_ = true;
        ui->slider_input(lv_slider_get_value(ui->slider_));
      } else if (ui->slider_drag_) {
        ui->slider_drag_ = false;
        ui->flush();
      }
    }, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(slider_, [](lv_event_t *event) {
      auto *ui = static_cast<DialUI *>(lv_event_get_user_data(event));
      if (ui->slider_drag_) { ui->slider_drag_ = false; ui->flush(); }
    }, LV_EVENT_RELEASED, this);
  }

  void update_slider(float value, bool enabled) {
    if (!slider_) return;
    slider_enabled_ = enabled;
    if (enabled) lv_obj_remove_state(slider_, LV_STATE_DISABLED);
    else lv_obj_add_state(slider_, LV_STATE_DISABLED);
    lv_obj_set_style_opa(slider_, enabled ? LV_OPA_COVER : LV_OPA_40, 0);
    if (slider_drag_) return;
    slider_sync_ = true;
    lv_slider_set_value(slider_, std::clamp(int(std::lround(value)), 0, 100), LV_ANIM_OFF);
    slider_sync_ = false;
  }

  void slider_input(int percentage) {
    activity_ = millis();
    if (selected_ == 1 || selected_ == 2) {
      if (can_control() && dimmable()) set_dim(percentage, 180);
    } else if (selected_ == 4) {
      if (can_control() && (features() & 4)) queue_value(percentage, 180);
    } else if (selected_ == 3) {
      bool demo = entities_[3].empty();
      if (!demo && !can_control()) return;
      auto m = mode();
      if (m == "auto" || !(demo ? demo_on_ : on())) return;
      if (m == "fan_only") {
        auto fans = options("fan_modes");
        int count = demo ? 3 : fans.size();
        if (count < 2) return;
        int index = dial_logic::fan_index_from_slider(percentage, count);
        if (demo) demo_fan_ = index;
        else if (fans[index] != value("fan_mode")) call("climate.set_fan_mode", {{"fan_mode", fans[index]}}, "fan_mode");
      } else {
        float low = number("min_temp", 16), high = number("max_temp", 30);
        if (m == "dry") low = std::max(low, 18.0f);
        if (high <= low || !std::isfinite(temperature())) return;
        float step = number("target_temp_step", 1);
        float t = dial_logic::temperature_from_slider(percentage, low, high, step);
        if (demo) demo_temp_ = t;
        else queue_value(t, 180);
      }
    }
  }

  void update_carousel() {
    pos_ += (target_ - pos_) * 0.28f;
    if (std::abs(target_ - pos_) < 0.005f) pos_ = target_;
    int nearest = wrap_slot(std::lround(pos_));
    selected_ = nearest;
    if (std::abs(pos_ - last_carousel_) < .002f) return;
    last_carousel_ = pos_;
    for (int i = 0; i < 6; ++i) {
      float dd = std::remainder(float(i) - pos_, 6.0f);
      if (std::abs(dd) > 1.55f) { lv_obj_add_flag(carousel_[i], LV_OBJ_FLAG_HIDDEN); continue; }
      int index = i == nearest ? 1 : 0;
      int size = index ? 96 : 48;
      if (size_index_[i] != index) {
        size_index_[i] = index;
        lv_image_set_src(carousel_[i], artwork_[i][index]);
      }
      lv_obj_set_pos(carousel_[i], std::lround(120 + dd * 88) - size / 2, 101 - size / 2);
      lv_obj_remove_flag(carousel_[i], LV_OBJ_FLAG_HIDDEN);
    }
  }

  void update_fan(uint32_t now) {
    bool active = available() && on() && (!dimmable() || percent() > 0);
    if (!active) { fan_angle_ = 0; last_fan_ = now; return; }
    if (now - last_fan_ < 40) return;
    uint32_t elapsed = std::min(uint32_t(now - last_fan_), uint32_t(100));
    last_fan_ = now;
    fan_angle_ = (fan_angle_ + elapsed * (2 + percent() / 20)) % 3600;
    lv_image_set_rotation(art_, fan_angle_);
  }

  static std::string utf8_prefix(const std::string &text, size_t count) {
    size_t i = 0;
    for (; i < text.size(); ++i) {
      if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80 && count-- == 0) break;
    }
    return i < text.size() ? text.substr(0, i) + "…" : text;
  }

  void update_music(uint32_t) {
    bool active = available() && value() == "playing";
    int support = features();
    int idx[] = {4, active ? 7 : 6, 5};
    bool enable[] = {bool(support & 16), active ? bool(support & 1) : bool(support & (16384 | 512)), bool(support & 32)};
    for (int i = 0; i < 3; ++i) {
      auto *obj = media_controls_[i];
      if (!obj) continue;
      auto *image = lv_obj_get_child(obj, 0);
      if (lv_image_get_src(image) != extras_[idx[i]]) lv_image_set_src(image, extras_[idx[i]]);
      lv_obj_set_style_opa(obj, !enable[i] ? LV_OPA_40 : lv_obj_has_state(obj, LV_STATE_PRESSED) ? LV_OPA_70 : LV_OPA_COVER, 0);
    }
    float volume = pending_value_ >= 0 ? pending_value_ : holding() && hold_value_ >= 0 ? hold_value_ : number("volume_level", 0) * 100;
    update_slider(volume, available() && (support & 4));
  }

  void update_clock() {
    if (setup_screen_) {
      const bool ap = esphome::wifi::global_wifi_component->is_ap_active();
      set_text(clock_label_, ap ? "AP hotspot is active" : "Starting AP hotspot");
      set_text(secondary_, esphome::wifi::global_wifi_component->is_connected() ? "Add ESPHome in HA" : "Open 192.168.4.1");
      return;
    }
    if (!clock_.is_valid()) {
      set_text(clock_label_, "--:--:--");
      return;
    }
    set_text(clock_label_, clock_.strftime("%H:%M:%S"));
    set_text(status_, clock_.strftime("%Y-%m-%d"));
    set_text(mode_label_, clock_.strftime("%a"));
  }
  void update_status() {
    if (sleep_) return;
    const std::string &bound = entities_[selected_];
    std::string text;
    if (!detail_) {
      set_text(mode_label_, titles_[selected_]);
      for (int i = 0; i < 6; ++i) {
        int width = i == selected_ ? 14 : 6;
        lv_obj_set_size(dots_[i], width, 6);
        lv_obj_set_x(dots_[i], 85 + i * 14 - width / 2);
        lv_obj_set_style_bg_color(dots_[i], lv_color_hex(i == selected_ ? accents_[selected_] : 0x252D39), 0);
      }
      if (selected_ == 0) text = esphome::wifi::global_wifi_component->is_connected() ? "WI-FI OK" : "Wi-Fi offline";
      else if (bound.empty()) text = "Not bound";
      else if (!connected()) text = "HA offline";
      else if (!available()) text = "Unavailable";
      else if (selected_ == 1 || selected_ == 2) text = !on() ? "OFF" : dimmable() ? std::to_string(percent()) + "%" : "ON";
      else if (selected_ == 3) {
        float t = number("temperature", NAN);
        text = on() ? mode_name(mode()) : "OFF";
        if (on() && std::isfinite(t) && mode() != "fan_only") {
          char temp[24]; snprintf(temp, sizeof(temp), " %.1f°C", t); text += temp;
        }
      } else if (selected_ == 4) text = value() == "playing" ? "PLAYING" : value() == "paused" ? "PAUSED" : "IDLE";
      else text = "AVAILABLE";
      lv_obj_set_style_text_color(status_, lv_color_hex((selected_ && !available()) || (!selected_ && !esphome::wifi::global_wifi_component->is_connected()) ? 0xE53935 : 0x8191A8), 0);
      set_text(status_, text);
      return;
    }
    if (selected_ == 0) return;
    if (selected_ == 5) {
      uint32_t now = millis();
      bool recent = last_frame_ && now - last_frame_ < 5000;
      bool timeout = now - (last_frame_ ? last_frame_ : opened_camera_) >= 5000;
      if (bound.empty()) text = "Not bound";
      else if (!connected()) text = "HA offline";
      else if (camera_origin.empty()) text = "Set camera URL";
      else if (!dial_camera.running() || dial_camera.error() == 2) text = "Low memory";
      else if (timeout) text = "No video";
      else if (!recent) text = "Connecting…";
      if (recent) {
        lv_obj_remove_flag(live_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(live_, now - last_frame_ < 95 ? LV_OPA_60 : LV_OPA_COVER, 0);
      } else lv_obj_add_flag(live_, LV_OBJ_FLAG_HIDDEN);
      if (!recent && !timeout && !bound.empty()) lv_obj_remove_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(spinner_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_style_image_opa(preview_, recent ? LV_OPA_COVER : LV_OPA_50, 0);
      set_text(secondary_, "");
      lv_obj_set_style_text_color(status_, lv_color_hex(text == "Connecting…" || text.empty() ? 0xFFFFFF : 0xE53935), 0);
      set_text(status_, text);
      return;
    }
    bool demo = selected_ == 3 && bound.empty();
    bool valid = available() || demo;
    std::string unavailable = bound.empty() ? "Not bound" : !connected() ? "HA offline" : "Unavailable";
    if (secondary_) lv_obj_set_style_text_color(secondary_, lv_color_hex(valid ? 0x55667C : 0xE53935), 0);
    if (selected_ == 1 || selected_ == 2) {
      bool dim = valid && dimmable();
      int pct = percent();
      bool active = valid && (dim ? pct > 0 : on());
      update_slider(pct, dim);
      if (active) {
        if (lv_image_get_src(halo_) != extras_[selected_ == 1 ? 0 : 2])
          lv_image_set_src(halo_, extras_[selected_ == 1 ? 0 : 2]);
        lv_obj_remove_flag(art_, LV_OBJ_FLAG_HIDDEN);
      } else {
        if (lv_image_get_src(halo_) != artwork_[selected_][1])
          lv_image_set_src(halo_, artwork_[selected_][1]);
        lv_obj_add_flag(art_, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_rotation(art_, 0);
      }
      set_text(status_, dim ? std::to_string(pct) + "%" : valid ? (active ? "ON" : "OFF") : "--");
      set_text(secondary_, valid ? "" : unavailable);
      set_text(lv_obj_get_child(power_, 0), active ? "ON" : "OFF");
      lv_obj_set_style_bg_color(power_, lv_color_hex(active ? accents_[selected_] : 0x252D39), 0);
      lv_obj_set_style_text_color(lv_obj_get_child(power_, 0), lv_color_hex(active ? 0x000000 : 0xFFFFFF), 0);
    }
    if (selected_ == 3) {
      const auto m = mode();
      bool active = demo ? demo_on_ : on();
      set_text(mode_label_, mode_name(m));
      std::string temp;
      float target = temperature();
      if (m == "fan_only") temp = demo ? std::array<const char *, 3>{"Low", "Med", "High"}[demo_fan_] : value("fan_mode");
      else if (std::isfinite(target)) {
        char display[24];
        snprintf(display, sizeof(display), std::abs(target - std::round(target)) < 0.05f ? "%.0f°C" : "%.1f°C", target);
        temp = display;
      } else temp = "--";
      lv_obj_set_style_text_font(status_, m == "fan_only" ? font_ : big_, 0);
      set_text(status_, valid ? temp : "--");
      set_text(secondary_, !valid ? unavailable : "");
      if (valid && !demo && options("hvac_modes").empty()) { set_text(secondary_, "No modes"); lv_obj_set_style_text_color(secondary_, lv_color_hex(0xE53935), 0); }
      set_text(lv_obj_get_child(power_, 0), active ? "ON" : "OFF");
      lv_obj_set_style_bg_color(power_, lv_color_hex(active ? accents_[3] : 0x252D39), 0);
      set_text(clock_label_, m == "auto" ? "Read only" : "");
      float ratio = 0;
      bool editable = active && valid && m != "auto";
      if (m == "fan_only") {
        auto fans = options("fan_modes");
        int count = demo ? 3 : fans.size();
        int index = demo ? demo_fan_ : std::find(fans.begin(), fans.end(), value("fan_mode")) - fans.begin();
        editable = editable && count > 1 && index < count;
        if (count > 1 && index < count) ratio = 100.0f * index / (count - 1);
      } else {
        float low = number("min_temp", 16), high = number("max_temp", 30);
        if (m == "dry") low = std::max(low, 18.0f);
        editable = editable && std::isfinite(target) && high > low;
        if (high > low && std::isfinite(target)) ratio = (target - low) * 100 / (high - low);
      }
      update_slider(ratio, editable);

    }
    if (selected_ == 4) {
      lv_obj_set_style_text_color(status_, lv_color_hex(valid ? 0xFFFFFF : 0xE53935), 0);
      auto title = valid ? value("media_title") : unavailable;
      set_text(status_, title.empty() ? value() : title);
      set_text(secondary_, value("media_artist"));
    }
  }

  lv_obj_t *settings_viewport_{};
  std::array<lv_obj_t *, 4> setting_rows_{}, setting_icons_{}, setting_labels_{}, setting_values_{};
  float setting_position_{1}, setting_target_{1}, setting_drag_origin_{1};
  float last_setting_position_{-100};
  int last_setting_selected_{-1};
  bool settings_dirty_{true}, settings_edit_{};
  dial_logic::ClickClassifier clicks_;
  uint32_t prefs_due_{};

  void update_settings() {
    if (!(touching_ && dragging_)) {
      setting_position_ += (setting_target_ - setting_position_) * .32f;
      if (std::abs(setting_target_ - setting_position_) < .003f) setting_position_ = setting_target_;
    }
    int selected = std::clamp(int(std::lround(setting_position_)), 0, 3);
    std::array<std::string, 4> values{
      settings_[0] ? std::to_string(settings_[0]) + " min" : "Never",
      std::to_string(settings_[1]) + "%", cities_[settings_[2]], std::to_string(settings_[3]) + " s"};
    bool moved = std::abs(setting_position_ - last_setting_position_) > .002f;
    for (int i = 0; i < 4; ++i) {
      if (moved) {
        float distance = i - setting_position_;
        int x = 0;
        int y = std::lround(48 + distance * 45);
        lv_obj_set_pos(setting_rows_[i], 3 + x, y);
      }
      if (selected != last_setting_selected_ || settings_dirty_) {
        bool active = selected == i;
        lv_obj_set_style_bg_color(setting_rows_[i], lv_color_hex(active ? 0x10151D : 0x000000), 0);
        lv_obj_set_style_text_color(setting_labels_[i], lv_color_hex(active ? 0xFFFFFF : 0x8191A8), 0);
        lv_obj_set_style_text_color(setting_values_[i], lv_color_hex(active ? 0xFFFFFF : 0x8191A8), 0);
        lv_obj_set_style_border_width(setting_rows_[i], active && settings_edit_ ? 1 : 0, 0);
        lv_obj_set_style_border_color(setting_rows_[i], lv_color_hex(accents_[0]), 0);
        lv_obj_set_style_text_color(setting_values_[i], lv_color_hex(active && settings_edit_ ? accents_[0] : active ? 0xFFFFFF : 0x8191A8), 0);
      }
      if (settings_dirty_) set_text(setting_values_[i], values[i]);
    }
    last_setting_position_ = setting_position_;
    last_setting_selected_ = selected;
    settings_dirty_ = false;
  }

  void draw_settings() {
    label("SETTINGS", 50, 28, 140, 0x8191A8);
    settings_viewport_ = shape(15, 55, 210, 132, 0, 0);
    lv_obj_set_style_bg_opa(settings_viewport_, LV_OPA_TRANSP, 0);
    setting_position_ = setting_target_ = setting_row_;
    last_setting_position_ = -100;
    last_setting_selected_ = -1;
    settings_dirty_ = true;
    for (int i = 0; i < 4; ++i) {
      auto *row = shape(18, 103, 204, 37, 18, 0);
      lv_obj_set_parent(row, settings_viewport_);
      setting_rows_[i] = row;
      setting_labels_[i] = label(setting_names_[i], 12, 7, 106, 0xFFFFFF, false, row);
      lv_obj_set_style_text_align(setting_labels_[i], LV_TEXT_ALIGN_LEFT, 0);
      setting_values_[i] = label("", 119, 7, 73, 0x8191A8, false, row);
      lv_label_set_long_mode(setting_values_[i], LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
      lv_obj_set_style_text_align(setting_values_[i], LV_TEXT_ALIGN_RIGHT, 0);
      click(row, 10 + i);
    }
    update_settings();
  }

  bool setup_screen_{false};

  void draw_saver() {
    setup_screen_ = !connected();
    if (setup_screen_) {
      label("HA not connected", 35, 54, 170, 0xFFCF78);
      clock_label_ = label("", 25, 88, 190, 0xFFFFFF);
      label("M5Dial-V1.1", 30, 117, 180, 0xFFFFFF);
      label("No password", 35, 146, 170, 0xBCC6D1);
      secondary_ = label("", 25, 174, 190, 0xBCC6D1);
      update_clock();
      return;
    }
    status_ = label("", 45, 68, 150, 0xAEB7C0);
    clock_label_ = label("--:--:--", 10, 94, 220, 0xFFFFFF, true);
    mode_label_ = label("", 55, 153, 130, 0xAEB7C0);
    lv_obj_set_style_text_font(mode_label_, weekday_font_, 0);
    update_clock();
  }

  lv_obj_t *mode_shade_{};
  std::vector<lv_obj_t *> mode_buttons_;

  void update_mode_overlay() {
    for (size_t i = 0; i < mode_buttons_.size(); ++i)
      lv_obj_set_style_bg_color(mode_buttons_[i], lv_color_hex(i == mode_index_ ? accents_[3] : 0x18212D), 0);
  }
  void create_mode_overlay() {
    mode_shade_ = shape(0, 0, 240, 240, 0, 0x101922);
    lv_obj_set_style_bg_opa(mode_shade_, LV_OPA_40, 0);
    click(mode_shade_, 4);
    mode_buttons_.clear();
    int top = 120 - int(modes_.size()) * 35 / 2;
    for (size_t i = 0; i < modes_.size(); ++i)
      mode_buttons_.push_back(button(mode_name(modes_[i]), 46, top + 35 * i, 148, 31,
          i == mode_index_ ? accents_[3] : 0x18212D, 20 + i));
  }
  void close_mode_overlay() {
    // Delete asynchronously because this can run from a widget's own event.
    for (auto *obj : mode_buttons_) lv_obj_delete_async(obj);
    mode_buttons_.clear();
    if (mode_shade_) lv_obj_delete_async(mode_shade_);
    mode_shade_ = nullptr;
  }

  void render() {
    bool had_camera = preview_;
    mode_popup_ = false;
    mode_shade_ = nullptr;
    mode_buttons_.clear();
    lv_obj_clean(root_);
    status_ = clock_label_ = secondary_ = preview_ = connect_ = toast_ = art_ = arc_ = power_ =
      spinner_ = live_ = mode_label_ = progress_ = slider_ = halo_ = nullptr;
    slider_drag_ = false;
    lv_obj_set_style_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    if (had_camera) {
      dial_camera.stop();
      camera_url_.clear();
    }
    if (sleep_) { draw_saver(); return; }
    if (!detail_) {
      size_index_.fill(-1);
      for (int i = 0; i < 6; ++i) {
        carousel_[i] = picture(artwork_[i][0], 0, 0);
        click(carousel_[i], 100 + i);
        dots_[i] = shape(85 + 14 * i, 216, 6, 6, 3, 0x252D39);
      }
      clock_label_ = label("--:--", 60, 24, 120, 0x8191A8);
      mode_label_ = label("", 40, 157, 160, 0xFFFFFF);
      status_ = label("", 30, 181, 180, 0x8191A8);
      last_carousel_ = -100;
      update_carousel();
    } else if (selected_ == 0) {
      draw_settings();
    } else if (selected_ == 1 || selected_ == 2) {
      halo_ = picture(artwork_[selected_][1], 72, 24);
      art_ = picture(extras_[selected_ == 1 ? 1 : 3], 96, 48);
      lv_image_set_pivot(art_, 24, 24);
      auto *toggle = shape(72, 24, 96, 96, 48, 0);
      lv_obj_set_style_bg_opa(toggle, LV_OPA_TRANSP, 0);
      click(toggle, 1);
      status_ = label("", 40, 115, 160, 0xFFFFFF, true);
      secondary_ = label("", 40, 160, 160, 0xE53935);
      power_ = button("OFF", 89, 181, 62, 27, 0x252D39, 1);
      make_slider(accents_[selected_]);
      last_fan_ = millis();
      fan_angle_ = 0;
    } else if (selected_ == 3) {
      label("AC", 50, 26, 140, 0xFFFFFF);
      auto *mode_button = button("", 50, 56, 140, 34, 0x18212D, 2);
      mode_label_ = lv_obj_get_child(mode_button, 0);
      status_ = label("", 43, 94, 154, 0xFFFFFF, true);
      secondary_ = label("", 43, 145, 154, 0x8191A8);
      power_ = button("OFF", 92, 174, 56, 29, 0x252D39, 3);
      clock_label_ = label("", 55, 199, 130, 0x8191A8);
      make_slider(accents_[3]);
    } else if (selected_ == 4) {
      auto *music_icon = picture(artwork_[4][1], 72, 9);
      (void) music_icon;
      status_ = label("", 30, 105, 180, 0xFFFFFF);
      lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
      secondary_ = label("", 37, 128, 166, 0x8191A8);
      lv_label_set_long_mode(secondary_, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
      const int x[] = {49, 99, 149};
      for (int i = 0; i < 3; ++i) {
        media_controls_[i] = button(nullptr, x[i], 157, 42, 42, i == 1 ? accents_[4] : 0x000000, 30 + i);
        picture(extras_[i == 0 ? 4 : i == 1 ? 6 : 5], -1, -1, media_controls_[i]);
      }
      make_slider(accents_[4]);
      update_music(millis());
    } else {
      preview_ = picture(nullptr, 0, 0);
      // Cover the full panel with a centered, aspect-preserving image.
      lv_obj_set_size(preview_, 240, 240);
      lv_image_set_inner_align(preview_, LV_IMAGE_ALIGN_COVER);
      lv_obj_center(preview_);
      spinner_ = lv_spinner_create(root_);
      lv_obj_set_size(spinner_, 40, 40);
      lv_obj_center(spinner_);
      lv_obj_set_style_arc_color(spinner_, lv_color_hex(0xB47726), LV_PART_INDICATOR);
      status_ = label("", 35, 150, 170, 0xFFFFFF);
      secondary_ = label("", 30, 172, 180, 0xBCC6D1);
      live_ = shape(148, 29, 43, 22, 11, 0xB73748);
      label("LIVE", 0, 0, 43, 0xFFFFFF, false, live_);
      opened_camera_ = millis();
      last_frame_ = 0;
      last_camera_request_ = opened_camera_ - 420;
    }

    toast_ = label("", 34, selected_ == 5 && detail_ ? 209 : 3, 172, 0xE53935);
    lv_obj_set_style_bg_color(toast_, lv_color_hex(selected_ == 5 && detail_ ? 0xFFFFFF : 0x000000), 0);
    lv_obj_set_style_bg_opa(toast_, LV_OPA_TRANSP, 0);
    update_status();

  }
};

static DialUI dial;
