/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <hal/hal.h>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

namespace model {

class AlarmClock {
public:
    struct Time24 {
        uint8_t hour   = 0;
        uint8_t minute = 0;

        bool isValid() const;
    };

    class Alarm {
    public:
        Alarm(const Time24& time, bool enabled);

        const Time24& time() const
        {
            return _time;
        }

        bool enabled() const
        {
            return _enabled;
        }

        void setTime(const Time24& time);
        void setEnabled(bool enabled);

    private:
        friend class AlarmClock;

        Time24 _time;
        bool _enabled                = false;
        int _last_triggered_date_key = -1;
    };

    bool init();
    void update();

    int addAlarm(const Time24& time, bool enabled = true);
    bool removeAlarm(int alarmId);
    bool setAlarmEnabled(int alarmId, bool enabled);
    bool setAlarmTime(int alarmId, const Time24& time);

    Alarm* getAlarm(int alarmId);
    void forEachAlarm(const std::function<void(int, Alarm&)>& visitor);

    AlarmStorageSnapshot exportStorage();
    bool importStorage(const AlarmStorageSnapshot& snapshot, bool persistAfterImport = false);

    void setTriggerCallback(std::function<void(const Time24&)> callback)
    {
        _on_triggered = std::move(callback);
    }

private:
    void clearAlarms();
    int insertAlarm(const Time24& time, bool enabled);
    bool persist();

    static constexpr auto Capacity = AlarmStorageSnapshot::maxAlarmCount;
    std::array<std::optional<Alarm>, Capacity> _alarms{};
    std::array<int, Capacity> _free_ids{};
    std::size_t _slot_count = 0;
    std::size_t _free_count = 0;
    std::function<void(const Time24&)> _on_triggered;
    uint32_t _last_update_ms = 0;
};

}  // namespace model
