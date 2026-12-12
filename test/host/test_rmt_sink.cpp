// Host check of what the ESP32's LED sink (src/esp32/rmt_sink.h) does when the RMT driver reports an error, over a
// stand-in for the driver (mesh_mocks/driver). The waveform and the timing are the board's to show.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "native_mocks/Arduino.h"
#include "../../include/FastLED.h"
#include "../../src/esp32/rmt_sink.h"
#include <stdio.h>
#include <string>

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

static std::string said() { std::string s(Serial.txLog, (size_t)Serial.txLen); Serial.txLen = 0; Serial.txLog[0] = 0; return s; }

int main() {
  static const char* const kOk = "new encoder enable ";
  {                                                     // nothing wrong, nothing said; the driver's own log is off
    g_rmt = RmtFake();
    RmtSink s;
    s.begin(5);
    CHECK(g_rmt.calls == kOk && g_log_levels.count("rmt") && g_log_levels["rmt"] == ESP_LOG_NONE);
    s.waitIdle();
    CHECK(said().empty());
  }
  g_rmt = RmtFake();
  RmtSink s;
  s.begin(5);
  g_rmt.calls.clear();
  g_mock_waited_us = 0;
  s.waitIdle();
  CHECK(g_rmt.calls == "wait " && g_mock_waited_us == 0);

  // A frame that did not end: stopped, and the line then low long enough for the LEDs to latch.
  g_rmt.calls.clear();
  g_rmt.wait = ESP_ERR_TIMEOUT;
  s.waitIdle();
  CHECK(g_rmt.calls == "wait disable enable " && g_mock_waited_us >= LED_FRAME_LOW_US);
  s.waitIdle(); s.waitIdle();                           // said once, however often it happens
  CHECK(said() == "LED output: RMT wait failed (ESP_ERR_TIMEOUT)\n");

  // Then the channel does not come back: said as well, once, and no more calls.
  g_rmt.enable = ESP_ERR_INVALID_STATE;
  s.waitIdle();
  g_rmt.calls.clear();
  const uint8_t bytes[3] = {0, 0, 0};
  for (int i = 0; i < 3; i++) { s.waitIdle(); s.send(bytes, 3); }
  CHECK(g_rmt.calls.empty());
  CHECK(said() == "LED output: RMT restart failed (ESP_ERR_INVALID_STATE): off\n");

  // No channel from the start.
  g_rmt = RmtFake();
  g_rmt.create = ESP_FAIL;
  RmtSink none;
  none.begin(5);
  CHECK(said().empty());                                // begin() runs before Serial is open
  none.waitIdle(); none.waitIdle();
  CHECK(said() == "LED output: RMT channel failed (ESP_FAIL): off\n" && g_rmt.calls == "new ");

  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
