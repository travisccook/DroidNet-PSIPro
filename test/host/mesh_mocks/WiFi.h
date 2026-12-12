// Host stand-in for the Wi-Fi sleep setting of Arduino-ESP32 3.3: the core sets the radio to what WiFi.setSleep() was
// told (minimum modem sleep when it was told nothing) each time the station starts, on a task of its own.
// Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include "esp_wifi.h"
struct WiFiClass {
  wifi_ps_type_t wanted = WIFI_PS_MIN_MODEM;
  bool setSleep(wifi_ps_type_t t) { wanted = t; return true; }   // before the station runs it is only remembered
  wifi_ps_type_t getSleep() { return wanted; }
};
inline WiFiClass WiFi;
inline void mockStationStarted() { esp_wifi_set_ps(WiFi.getSleep()); }
