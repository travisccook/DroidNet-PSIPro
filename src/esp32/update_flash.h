// The flash side of an update (src/mesh/update_core.h): the spare app slot, the switch to it, and the trial a new image
// is on until it is confirmed. Everything here runs on the loop task.
//
// The bootloader starts a new image once. If that image restarts, crashes or loses power before it is confirmed, the
// next start is the previous image again. It is confirmed when the board has heard another node of the mesh, so that
// the next update can reach it too. That holds with no password or number as well: an update only comes over the mesh,
// so the previous image had both, and a new one without them cannot read its settings.
// An image flashed over USB has no such state and is never on trial.
//
// Included by mesh_glue.h. Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <esp_ota_ops.h>
#include "../mesh/update_core.h"
#include "shared/ValidityGate.h"

// The Arduino core confirms a new image before setup() unless this says not to; its own one is a weak symbol.
extern "C" bool verifyRollbackLater() { return true; }

// ---- the spare slot --------------------------------------------------------------------------------------------------
static const esp_partition_t* g_spareSlot = nullptr;    // the one being written
static esp_ota_handle_t g_spareHandle = 0;

static bool flashDid(const char* what, esp_err_t e) {
  if (e != ESP_OK) Serial.printf("update: %s failed (%s)\n", what, esp_err_to_name(e));
  return e == ESP_OK;
}
static uint32_t flashSlotSize() {
  const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
  return slot ? slot->size : 0;
}
// Sequential writes: each 4 KB block is erased when the writing gets there. Erasing the slot here would hold the loop,
// and with it the heartbeats, for seconds.
static bool flashBegin(uint32_t) {
  g_spareSlot = esp_ota_get_next_update_partition(nullptr);
  return flashDid("begin", esp_ota_begin(g_spareSlot, OTA_WITH_SEQUENTIAL_WRITES, &g_spareHandle));
}
static bool flashWrite(const uint8_t* data, uint16_t n) { return flashDid("write", esp_ota_write(g_spareHandle, data, n)); }
// esp_ota_end() checks the image: its header, its checksum and its SHA-256. It closes the handle, good or not.
static bool flashFinish() {
  return flashDid("check", esp_ota_end(g_spareHandle)) && flashDid("switch", esp_ota_set_boot_partition(g_spareSlot));
}
static void flashAbort() { esp_ota_abort(g_spareHandle); }

// ---- the trial -------------------------------------------------------------------------------------------------------
static maint::ValidityGate g_trial;
static bool g_onTrial = false;
static bool boardOnTrial() { return g_onTrial; }
static bool g_proven = false;                           // the mesh was heard in time: it only has to be written down
static bool g_confirmFailed = false;
static uint32_t g_confirmMs = 0;                        // the last try
static const uint32_t CONFIRM_RETRY_MS = 5000;

// In setup().
inline void trialBegin() {
  const esp_partition_t* slot = esp_ota_get_running_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  g_proven = g_confirmFailed = false;
  g_onTrial = slot && esp_ota_get_state_partition(slot, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  g_trial.begin(g_onTrial, true, false, millis());      // the mesh is required, always
  if (g_onTrial) Serial.println("update: new firmware, on trial until another mesh node is heard (30 s)");
}

// Not confirmed in the flash is not confirmed: the next start would be the previous image. A failure is said once.
static void trialConfirm(uint32_t now) {
  const esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
  g_onTrial = e != ESP_OK;
  g_confirmMs = now;
  if (!g_onTrial) {
    Serial.println("update: new firmware confirmed");
  } else if (!g_confirmFailed) {
    g_confirmFailed = true;
    Serial.printf("update: confirm failed (%s), trying again\n", esp_err_to_name(e));
  }
}

// Every pass of loop().
inline void trialTick(bool meshHeard) {
  const uint32_t now = millis();
  if (meshHeard) g_trial.meshUp();
  switch (g_trial.poll(now)) {
    case maint::Verdict::VALID:
      g_proven = true;
      trialConfirm(now);
      break;
    case maint::Verdict::INVALID:
      Serial.println("update: no mesh node heard, going back to the previous firmware");
      delay(100);                                       // for the USB port
      esp_ota_mark_app_invalid_rollback_and_reboot();   // does not return when it works
      ESP.restart();                                    // the bootloader drops an image that was not confirmed
      break;
    case maint::Verdict::NONE:
      if (g_proven && g_onTrial && now - g_confirmMs >= CONFIRM_RETRY_MS) trialConfirm(now);
      break;
  }
}
