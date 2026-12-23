/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "key_manager.h"
#include <hal/hal.h>

using namespace input;

const KeyEvent& KeyManager::update(bool updateButtonStates)
{
    if (updateButtonStates) {
        GetHAL().updateButtonStates();
    }

    sample(GetHAL().btnA.isPressed(), GetHAL().btnB.isPressed());
    return _event;
}
