// Host stand-in for ESP-IDF's view of the two app slots. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
struct esp_partition_t { char label[17]; };
inline esp_partition_t g_running_slot = {"app1"};
inline const esp_partition_t* esp_ota_get_running_partition() { return &g_running_slot; }
