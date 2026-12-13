// The PSI's three saved settings (always-on, pot-vs-internal, internal brightness) and, on the ESP32, the front/rear
// role. The Pro Micro keeps them in EEPROM cells and reads the role off a jumper on pin 14: there those are the exact
// EEPROM.read / EEPROM.write calls main.cpp always made, and this header adds nothing to the image.
// The ESP32 build (PSI_MESH) has no EEPROM, no jumper and no pot: the settings live in the Preferences namespace "psi",
// the role is a saved setting, and brightness is always the saved internal value (default 20, never above 200).
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#ifndef PSI_SETTINGS_H
#define PSI_SETTINGS_H

#ifndef PSI_MESH

#include <EEPROM.h>
#define PSI_SETTING_READ(cell)         EEPROM.read(cell)
#define PSI_SETTING_WRITE(cell, value) EEPROM.write(cell, value)

#else  // PSI_MESH

#include <Preferences.h>
#include <stdint.h>

// The cells are the numbers config.h gives alwaysOnAddress, externalPOTAddress and internalBrightnessAddress.
#define PSI_SETTING_READ(cell)         psiSettingRead(cell)
#define PSI_SETTING_WRITE(cell, value) psiSettingWrite(cell, value)

static Preferences psiPrefs;          // opened writable by psiSettingsBegin() and kept open
static bool psiPrefsOpen = false;
static bool psiFront = true;          // the role in the flash, read once: the colours ask for it on every frame

static const char* psiSettingKey(int cell) {
  return cell == 0 ? "alwaysOn" : cell == 1 ? "extPot" : "intBright";
}

static void psiReadRole() { psiFront = psiPrefs.getBool("front", true); }

// Opens the namespace (creating it on a blank chip) and reads the role. Safe to call again.
inline void psiSettingsBegin() {
  if (!psiPrefsOpen) psiPrefsOpen = psiPrefs.begin("psi", false);
  psiReadRole();
}

// A blank chip reads what the Pro Micro's PSI Pro defaults give: always on, the internal brightness, 20. A damaged
// brightness (above the 200 cap) reads as the cap.
inline uint8_t psiSettingRead(int cell) {
  const uint8_t def = cell == 2 ? 20 : 1;
  const uint8_t v = psiPrefs.getUChar(psiSettingKey(cell), def);
  return (cell == 2 && v > 200) ? 200 : v;
}

// A value already stored is not written again: flash wear.
inline void psiSettingWrite(int cell, uint8_t value) {
  if (psiPrefs.isKey(psiSettingKey(cell)) && psiPrefs.getUChar(psiSettingKey(cell)) == value) return;
  psiPrefs.putUChar(psiSettingKey(cell), value);
}

inline bool psiRoleFront() { return psiFront; }
// What is read back counts, not what was asked for: psiRoleFront() stays the old role when the write fails.
inline void psiSetRoleFront(bool front) {
  if (!psiPrefs.isKey("front") || psiPrefs.getBool("front", true) != front) psiPrefs.putBool("front", front);
  psiReadRole();
}

#endif  // PSI_MESH
#endif  // PSI_SETTINGS_H
