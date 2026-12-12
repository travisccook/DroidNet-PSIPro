// The lock between WCB_Client's Wi-Fi task and loop(), which may be on two cores. Held for a copy, nothing else.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once

#if defined(ARDUINO_ARCH_ESP32)
#include <freertos/FreeRTOS.h>
struct MeshLock {
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  void lock()   { portENTER_CRITICAL(&mux); }
  void unlock() { portEXIT_CRITICAL(&mux); }
};
#else
struct MeshLock { void lock() {} void unlock() {} };   // the host tests have one task
#endif
