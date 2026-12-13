// Host check of the ESP32 build's saved settings (include/psi_settings.h, built with -DPSI_MESH): the Preferences
// mock stands in for NVS. Proves the defaults of a blank chip, the clamp of a damaged brightness, that the role
// survives a restart, that a value already stored is not written again, and, on the whole firmware (src/main.cpp
// verbatim), that every frame goes out at brightness 20, that "1P0" (the pot) changes nothing, and that "2P250"
// is 200 after a restart.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "native_mocks/Arduino.h"
#include "Preferences.h"       // mesh_mocks
#include <stdio.h>
#include <string.h>
#include <vector>

#include "../../src/main.cpp"  // the firmware, verbatim

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

static std::vector<uint8_t> g_scales;
static void hook(const CRGB*, int, uint8_t scale) { g_scales.push_back(scale); }

static void fresh() {   // a blank chip, the way a board comes out of the box
  g_prefs_reset();
  psiPrefs.end(); psiPrefsOpen = false;
}
static void run(uint32_t from, uint32_t to) {
  for (uint32_t t = from; t < to; t++) { g_mock_millis = t; loop(); }
}
static bool allScales(uint8_t v) {
  if (g_scales.empty()) return false;
  for (uint8_t s : g_scales) if (s != v) return false;
  return true;
}

int main() {
  // The mock itself: what the real class does.
  {
    g_prefs_reset();
    Preferences p, q;
    CHECK(!p.begin("never", true));                   // read-only on a namespace never written
    CHECK(p.putUChar("k", 1) == 0 && g_prefs_writes == 0);   // not begun
    CHECK(p.getUChar("k", 9) == 9);
    CHECK(p.begin("ns", false));
    CHECK(p.putUChar("k", 7) == 1 && p.putBool("b", true) == 1 && p.putString("s", "hi") == 2);
    CHECK(g_prefs_writes == 3);
    p.end();
    CHECK(q.begin("ns", true));                       // the store outlives the instance
    CHECK(q.isKey("k") && q.getUChar("k") == 7 && q.getBool("b") && q.getString("s") == "hi");
    CHECK(q.putUChar("k", 8) == 0 && !q.remove("k") && g_prefs_writes == 3 && q.getUChar("k") == 7);   // read-only
    q.end();
    CHECK(q.begin("ns", false) && q.remove("k") && !q.isKey("k") && g_prefs_writes == 4);
    CHECK(!q.begin("ns", false));                     // already begun
    q.end();
  }

  // Blank chip: the PSI Pro defaults, and the front role.
  fresh();
  psiSettingsBegin();
  CHECK(PSI_SETTING_READ(alwaysOnAddress) == 1);
  CHECK(PSI_SETTING_READ(externalPOTAddress) == 1);   // the saved value, never the pot
  CHECK(PSI_SETTING_READ(internalBrightnessAddress) == 20);
  CHECK(psiRoleFront());
  CHECK(g_prefs_writes == 0);                         // reading never writes

  // A damaged brightness (255) reads as the cap.
  fresh();
  psiSettingsBegin();
  psiPrefs.putUChar("intBright", 255);
  CHECK(PSI_SETTING_READ(internalBrightnessAddress) == 200);

  // The role survives a restart.
  fresh();
  psiSettingsBegin();
  psiSetRoleFront(false);
  CHECK(!psiRoleFront());
  psiPrefs.end(); psiPrefsOpen = false;
  psiSettingsBegin();
  CHECK(!psiRoleFront());
  psiSetRoleFront(true);
  psiPrefs.end(); psiPrefsOpen = false;
  psiSettingsBegin();
  CHECK(psiRoleFront());

  // A role that does not reach the flash is not the role: it would be the old one again after a restart.
  g_prefs_full = true;
  psiSetRoleFront(false);
  CHECK(psiRoleFront());
  g_prefs_full = false;
  psiSetRoleFront(false);
  CHECK(!psiRoleFront());
  g_prefs_full = true;
  psiSetRoleFront(true);
  CHECK(!psiRoleFront());
  g_prefs_full = false;

  // A value already stored is not written again (flash wear).
  fresh();
  psiSettingsBegin();
  PSI_SETTING_WRITE(internalBrightnessAddress, 50);
  PSI_SETTING_WRITE(alwaysOnAddress, 0);
  psiSetRoleFront(false);
  const unsigned w = g_prefs_writes;
  CHECK(w == 3);
  PSI_SETTING_WRITE(internalBrightnessAddress, 50);
  PSI_SETTING_WRITE(alwaysOnAddress, 0);
  psiSetRoleFront(false);
  CHECK(g_prefs_writes == w);
  PSI_SETTING_WRITE(internalBrightnessAddress, 51);
  CHECK(g_prefs_writes == w + 1);
  // Writing a blank chip's default still stores it once (the key is not there yet), then never again.
  fresh();
  psiSettingsBegin();
  PSI_SETTING_WRITE(externalPOTAddress, 1);
  PSI_SETTING_WRITE(externalPOTAddress, 1);
  CHECK(g_prefs_writes == 1);

  // The whole firmware. A blank chip, "0T5": every frame goes out at scale 20.
  fresh();
  g_frame_hook = hook;
  g_mock_millis = 0;
  setup();
  CHECK(psiRoleFront());
  CHECK(meshPush(2, "0T5"));
  run(1, 600);
  CHECK(allScales(20));
  CHECK(g_scales.size() > 3);
  CHECK(brightness() == 20);

  // The role is read at the start and kept: the colours ask for it on every frame, and a read is a flash access. A native
  // mode in front and rear colours, and a contract look.
  CHECK(meshPush(2, "0T9"));
  run(600, 700);
  const unsigned reads = g_prefs_reads;
  const size_t frames = g_scales.size();
  run(700, 900);
  CHECK(meshPush(2, "!P*A:i=pulse,c=p"));
  run(900, 1100);
  CHECK(g_scales.size() > frames + 3 && g_prefs_reads == reads);
  CHECK(meshPush(2, "!**M:v=idle"));
  run(1100, 1200);

  // "1P0": the pot is not an option. Still 20, nothing written.
  const unsigned w2 = g_prefs_writes;
  g_mock_analog = 1000;                               // a pot, were there one, turned up
  CHECK(meshPush(2, "1P0"));
  run(1200, 1800);
  CHECK(brightness() == 20);
  CHECK(g_prefs_writes == w2);
  CHECK(PSI_SETTING_READ(externalPOTAddress) == 1);

  // "2P250": 200, saved, and 200 after a restart.
  CHECK(meshPush(2, "2P250"));
  run(1800, 2400);
  CHECK(brightness() == 200);
  psiPrefs.end(); psiPrefsOpen = false;               // the restart: the namespace is closed, the store stays
  g_scales.clear();
  setup();
  CHECK(brightness() == 200);
  CHECK(meshPush(2, "0T5"));
  run(2400, 3000);
  CHECK(allScales(200));

  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
