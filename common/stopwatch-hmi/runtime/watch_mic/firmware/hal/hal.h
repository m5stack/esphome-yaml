/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "utils/button/Button_Class.hpp"
#include <hal/touch_contacts.h>
#include <hal/wifi_status.h>
#include <apps/common/common.h>
#include <memory>
#include <cstdint>
#include <string>
#include <functional>
#include <i2c_bus.h>
#include <string_view>
#include <array>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <M5GFX.h>
#include <mooncake_ui/render/owned_surface.h>

/**
 * @brief
 *
 */
struct AlarmStorageEntry {
    uint8_t hour     = 0;
    uint8_t minute   = 0;
    uint8_t enabled  = 0;
    uint8_t reserved = 0;

    bool isValid() const
    {
        return hour < 24 && minute < 60 && enabled <= 1;
    }
};

/**
 * @brief
 *
 */
struct AlarmStorageSnapshot {
    static constexpr std::size_t maxAlarmCount = 16;

    uint8_t version                                     = 1;
    uint8_t count                                       = 0;
    uint16_t reserved                                   = 0;
    std::array<AlarmStorageEntry, maxAlarmCount> alarms = {};
};

/**
 * @brief
 *
 */
struct TimeHms {
    uint8_t hour   = 0;
    uint8_t minute = 0;
    uint8_t second = 0;

    bool isValid() const
    {
        return hour < 24 && minute < 60 && second < 60;
    }
};

/**
 * @brief
 *
 */
struct DateYmd {
    uint16_t year = 2026;
    uint8_t month = 1;
    uint8_t day   = 1;

    static bool isLeapYear(uint16_t year)
    {
        return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    }

    static uint8_t daysInMonth(uint16_t year, uint8_t month)
    {
        static constexpr uint8_t month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (month < 1 || month > 12) {
            return 0;
        }
        if (month == 2 && isLeapYear(year)) {
            return 29;
        }
        return month_days[month - 1];
    }

    bool isValid() const
    {
        const uint8_t max_day = daysInMonth(year, month);
        return year >= 2000 && year <= 2099 && max_day != 0 && day >= 1 && day <= max_day;
    }
};

/**
 * @brief
 *
 */
namespace mcui::render {
class IDisplayBackend;
}

class Hal {
public:
    void init();

    /* --------------------------------- System --------------------------------- */
    void delay(std::uint32_t ms);
    std::uint32_t millis();
    void feedTheDog();
    std::array<uint8_t, 6> getFactoryMac();
    std::string getFactoryMacString(std::string divider = "");
    void reboot();
    void factoryReset();

    /* ---------------------------------- Power --------------------------------- */
    void setPowerLed(bool enabled);
    uint8_t getBatteryLevel();
    bool isBatteryCharging(bool strict = false);

    /* --------------------------------- Display -------------------------------- */
    void setBackLightBrightness(int brightness, bool saveToSettings = false);
    int getBackLightBrightness(bool loadFromSettings = false);

    // M5GFX
    LGFX_Device& getDisplay();
    // Bracket a complete direct-drawn frame while automatic display updates are paused.
    void beginDisplayFrame();
    void presentDisplayFrame();
    mcui::render::IDisplayBackend& getMooncakeDisplay();
    void invalidateMooncakeFrame()
    {
        _mooncake_frame_overwritten = true;
    }
    bool takeFrameInvalidation()
    {
        const bool changed = _mooncake_frame_overwritten;
        _mooncake_frame_overwritten = false;
        return changed;
    }
    // The foreground owner uses a consumed invalidation to cancel any pending touch.
    bool refreshMooncakeFrameIfNeeded(mcui::render::Compositor& compositor);

    /* ---------------------------------- Touch --------------------------------- */
    struct TouchPoint {
        int num = 0;
        int x   = -1;
        int y   = -1;
    };
    TouchPoint getTouchPoint();
    input::TouchContacts getTouchContacts();
    bool supportsMultiTouch() const;

    /* ---------------------------------- Audio --------------------------------- */
    void setSpeakerVolume(int volume, bool saveToSettings = false);
    int getSpeakerVolume(bool loadFromSettings = false);
    int getAudioSampleRate();
    void audioRecord(std::vector<int16_t>& data, uint16_t durationMs, float gain = 30.0f);
    // Positive: sent, zero: local effect busy, negative: codec error.
    int audioStream(int16_t* samples, size_t count);
    void playBootSfx();
    void audioPlay(std::vector<int16_t>& data, bool async = true);

    struct AudioSpectrumFrame {
        static constexpr std::size_t bandCount = 20;
        std::array<float, bandCount> bands     = {};
        float peakFrequencyHz                  = 0.0f;
    };
    void updateAudioSpectrum();
    const AudioSpectrumFrame& getAudioSpectrum() const
    {
        return _audio_spectrum;
    }


    /* ----------------------------- Vibrator Motor ----------------------------- */
    void vibrate(uint16_t durationMs, uint8_t strength = 100);
    void stopVibrate();

    /* ----------------------------------- IMU ---------------------------------- */
    struct ImuData {
        float accelX = 0.0f;
        float accelY = 0.0f;
        float accelZ = 0.0f;
        float gyroX  = 0.0f;
        float gyroY  = 0.0f;
        float gyroZ  = 0.0f;
    };
    void updateImuData();
    ImuData getImuData() const;

    /* ---------------------------------- Time ---------------------------------- */
    void syncRtcTimeToSystem();
    void syncSystemTimeToRtc();
    DateYmd getDateYmd();
    bool setDateYmd(const DateYmd& date);
    TimeHms getTimeHms(uint16_t* milliseconds = nullptr);
    bool setTimeHms(const TimeHms& time);
    void setTimezone(std::string_view tz);
    std::string getTimezone();
    bool loadAlarmStorage(AlarmStorageSnapshot& snapshot);
    bool saveAlarmStorage(const AlarmStorageSnapshot& snapshot);
    void startAlarm();
    void stopAlarm();

    /* --------------------------------- Button --------------------------------- */
    m5::Button_Class btnA;
    m5::Button_Class btnB;
    m5::Button_Class btnPwr;

    struct ButtonConfig {
        bool sfxEnabled     = true;
        bool vibrateEnabled = true;
    };

    void updateButtonStates();
    void setButtonConfig(ButtonConfig config, bool saveToSettings = false);
    const ButtonConfig& getButtonConfig(bool loadFromSettings = false);

    /* ---------------------------------- Wi-Fi --------------------------------- */
    using WifiMode   = stopwatch::WifiMode;
    using WifiStatus = stopwatch::WifiStatus;
    void setWifiEnabled(bool enabled, bool saveToSettings = true);
    bool isWifiEnabled(bool loadFromSettings = false);
    WifiStatus getWifiStatus();

    /* ---------------------------------- Badge --------------------------------- */
    bool loadBadgeImage(mcui::render::OwnedSurface& image, mcui::render::PixelFormat format, int direction);
    void startBadgeEditModeViaAp(std::function<void(std::string_view)> onLog);

    /* ---------------------------------- Guide --------------------------------- */
    bool shouldShowGuide();

private:
    bool _mooncake_frame_overwritten             = false;
    static constexpr std::string_view SettingsNs = "system";

    struct TouchSample {
        TouchPoint point;
        input::TouchContacts contacts;
        uint32_t sampled_at = 0;
        bool valid          = false;
    };

    i2c_bus_handle_t _i2c_bus        = nullptr;
    mutable portMUX_TYPE _input_lock = portMUX_INITIALIZER_UNLOCKED;
    TouchSample _touch_sample;
    ImuData _imu_data;
    std::atomic_bool _imu_requested{false};
    std::atomic_bool _input_fallback{false};
    ButtonConfig _btn_config;
    AudioSpectrumFrame _audio_spectrum;
    int _bl_brightness = 80;
    friend class AudioCodec;

    void i2c_init();
    void i2c_detect();
    void pmic_init();
    bool pmic_get_pwr_btn_state();
    void ioe_init();
    void ioe_tp_reset();
    void ioe_speaker_enable(bool enable);
    void display_init();
    void touchpad_init();
    bool sample_touch(TouchSample& sample);
    void input_sampler_init();
    void input_sampler_loop();
    TouchSample touch_snapshot();
    TouchSample current_touch_sample();
    void audio_init();
    void imu_init();
    void sample_imu();
    void rtc_init();
    void button_init();
    void fs_init();
    void wifi_init();
    void wifi_tick();
    void wifi_enter_badge_ap();
    void wifi_exit_badge_ap();
};

Hal& GetHAL();
