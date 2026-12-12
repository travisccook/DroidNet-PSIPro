// Host stand-in for FreeRTOS's spinlock: how often it was taken, and whether it is held now. g_on_wifi_task is true
// while the WCB_Client mock runs a callback that the real library runs on the Wi-Fi task.
// Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
inline int g_lock_held = 0;
inline unsigned g_lock_taken = 0;
inline bool g_on_wifi_task = false;
inline void portENTER_CRITICAL(portMUX_TYPE*) { g_lock_held++; g_lock_taken++; }
inline void portEXIT_CRITICAL(portMUX_TYPE*) { g_lock_held--; }
// For what may wait or print: not on the Wi-Fi task, not with the lock held.
inline bool g_wrong_place = false;
inline void mockMayBlock() { if (g_on_wifi_task || g_lock_held) g_wrong_place = true; }
