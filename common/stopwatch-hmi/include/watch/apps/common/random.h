/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <mutex>
#include <random>
#ifdef ESP_PLATFORM
#include <esp_random.h>
#endif

namespace app {

class Random {
public:
    static Random& instance()
    {
        static Random random;
        return random;
    }

    int integer(int min, int max)
    {
        std::lock_guard lock(_mutex);
        return std::uniform_int_distribution<int>(min, max)(_engine);
    }

    float real(float min, float max)
    {
        std::lock_guard lock(_mutex);
        return std::uniform_real_distribution<float>(min, max)(_engine);
    }

private:
    static std::mt19937::result_type seed()
    {
#ifdef ESP_PLATFORM
        return esp_random();
#else
        return std::random_device{}();
#endif
    }

    Random() : _engine(seed())
    {
    }

    std::mt19937 _engine;
    std::mutex _mutex;
};

}  // namespace app
