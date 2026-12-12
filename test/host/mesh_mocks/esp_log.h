// Host stand-in for ESP-IDF's error codes and log levels. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <map>
#include <string>
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_INVALID_STATE = 0x103, ESP_ERR_TIMEOUT = 0x107 };
inline const char* esp_err_to_name(esp_err_t e) {
  return e == ESP_ERR_TIMEOUT ? "ESP_ERR_TIMEOUT" : e == ESP_ERR_INVALID_STATE ? "ESP_ERR_INVALID_STATE" : "ESP_FAIL";
}
enum esp_log_level_t { ESP_LOG_NONE, ESP_LOG_ERROR };
inline std::map<std::string, esp_log_level_t> g_log_levels;
inline void esp_log_level_set(const char* tag, esp_log_level_t level) { g_log_levels[tag] = level; }
