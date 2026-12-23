/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#ifndef WATCH_HOST
#include <hal/hal.h>
#endif


namespace input {

enum class KeyEvent {
    None,
    GoHome,
    GoPrevious,
    GoNext,
};

class KeyManager {
public:
    const KeyEvent& update(bool updateButtonStates = true);
    // A chord owns both releases. A single key never acts until released.
    KeyEvent sample(bool a, bool b)
    {
        const int mask = int(a) | (int(b) << 1);
        _event = KeyEvent::None;
        if (mask == 3 && !_go_home_latched) {
            _event = KeyEvent::GoHome;
            _go_home_latched = true;
        } else if (!_go_home_latched && _previous && !(_previous & mask)) {
            _event = _previous == 1 ? KeyEvent::GoPrevious : KeyEvent::GoNext;
        }
        if (!mask) _go_home_latched = false;
        _previous = mask;
        return _event;
    }
    const KeyEvent& getEvent() const
    {
        return _event;
    }

private:
    KeyEvent _event       = KeyEvent::None;
    int _previous = 0;
    bool _go_home_latched = false;
};

}  // namespace input
