/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <array>

namespace input {

struct TouchContact {
    int x = -1;
    int y = -1;

    bool active() const
    {
        return x >= 0;
    }
    bool operator==(const TouchContact&) const = default;
};

// Indexed by the controller's tracking ID.
using TouchContacts = std::array<TouchContact, 2>;

}  // namespace input
