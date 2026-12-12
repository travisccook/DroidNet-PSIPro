// Host stand-in for ESP-IDF's modem sleep. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include "esp_log.h"
enum wifi_ps_type_t { WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM };
inline wifi_ps_type_t g_wifi_ps = WIFI_PS_MIN_MODEM;
inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t t) { g_wifi_ps = t; return ESP_OK; }
