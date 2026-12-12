// Host stand-in for ESP-IDF's microsecond clock. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
inline int64_t g_esp_timer_us = 0;
inline int64_t esp_timer_get_time() { return g_esp_timer_us; }
