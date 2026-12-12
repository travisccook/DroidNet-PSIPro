// Host stand-in for ESP-IDF's app slots: every call that changes something is written down in g_ota.calls, and a test
// sets what each one answers. Like the real one, esp_ota_end() closes the handle whatever it answers, and the calls
// that go back to the last image do not return when they work (here they do: a test looks at the calls).
// Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

struct esp_partition_t { char label[17]; uint32_t size; };
typedef uint32_t esp_ota_handle_t;
enum esp_ota_img_states_t : uint32_t {
  ESP_OTA_IMG_NEW = 0, ESP_OTA_IMG_PENDING_VERIFY = 1, ESP_OTA_IMG_VALID = 2, ESP_OTA_IMG_INVALID = 3,
  ESP_OTA_IMG_ABORTED = 4, ESP_OTA_IMG_UNDEFINED = 0xFFFFFFFFu
};
#define OTA_WITH_SEQUENTIAL_WRITES 0xfffffffe

inline esp_partition_t g_running_slot = {"app1", 0x1E0000};
inline esp_partition_t g_spare_slot = {"app0", 0x1E0000};
struct OtaFake {
  std::string calls;                                    // "begin write end boot valid ..."; "write" once for a run of them
  std::vector<uint8_t> flash;
  const esp_partition_t* boot = &g_running_slot;        // what the next start runs
  bool open = false, badHandle = false, wholeErase = false;
  esp_err_t begin = ESP_OK, write = ESP_OK, end = ESP_OK, setBoot = ESP_OK, valid = ESP_OK, getState = ESP_OK;
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;   // flashed over USB
  esp_err_t did(const char* what, esp_err_t e) {
    mockMayBlock();
    const std::string w = std::string(what) + " ";
    if (w != "write " || calls.size() < w.size() || calls.compare(calls.size() - w.size(), w.size(), w) != 0) calls += w;
    return e;
  }
  bool use(esp_ota_handle_t h) { if (!open || h != 77) badHandle = true; return open; }
};
inline OtaFake g_ota;

inline const esp_partition_t* esp_ota_get_running_partition() { return &g_running_slot; }
inline const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return &g_spare_slot; }
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) {
  if (g_ota.getState == ESP_OK && p == &g_running_slot) *s = g_ota.state;
  return g_ota.getState;
}
inline esp_err_t esp_ota_begin(const esp_partition_t* p, size_t size, esp_ota_handle_t* h) {
  if (p != &g_spare_slot) return ESP_FAIL;
  if (size != OTA_WITH_SEQUENTIAL_WRITES) g_ota.wholeErase = true;
  if (g_ota.begin == ESP_OK) { *h = 77; g_ota.open = true; g_ota.flash.clear(); }
  return g_ota.did("begin", g_ota.begin);
}
inline esp_err_t esp_ota_write(esp_ota_handle_t h, const void* data, size_t n) {
  g_ota.use(h);
  if (g_ota.write == ESP_OK) g_ota.flash.insert(g_ota.flash.end(), (const uint8_t*)data, (const uint8_t*)data + n);
  return g_ota.did("write", g_ota.write);
}
inline esp_err_t esp_ota_end(esp_ota_handle_t h) { g_ota.use(h); g_ota.open = false; return g_ota.did("end", g_ota.end); }
inline esp_err_t esp_ota_abort(esp_ota_handle_t h) { g_ota.use(h); g_ota.open = false; return g_ota.did("abort", ESP_OK); }
inline esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) {
  if (g_ota.setBoot == ESP_OK) g_ota.boot = p;
  return g_ota.did("boot", g_ota.setBoot);
}
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
  if (g_ota.valid == ESP_OK) g_ota.state = ESP_OTA_IMG_VALID;
  return g_ota.did("valid", g_ota.valid);
}
inline esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() { return g_ota.did("rollback", ESP_FAIL); }
