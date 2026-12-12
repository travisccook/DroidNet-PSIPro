// One WS2812 frame as bytes, and the ESP32's LED controller: the names and the behaviour of the Pro Micro's CFastLED
// (include/FastLED.h) over a sink that sends the bytes in the background. No ESP32 includes: the sink on the board is
// src/esp32/rmt_sink.h, and test/host/test_led_frame.cpp runs this file with a recording one.
// Included by FastLED.h, after the colour types it needs.
// Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#ifndef LED_FRAME_H
#define LED_FRAME_H

#ifndef DROIDNET_FASTLED_H
#error "include FastLED.h before led_frame.h: it has CRGB, scale8 and the addLeds tags"
#endif
#include <stddef.h>

#ifdef PSI_FRAME_GATE
#define PSI_FRAME_GATE_WIRED 1             // ContractPSI.h refuses to build without it
int PSI_FRAME_GATE(const CRGB* leds, uint8_t n, uint8_t scale);       // src/contract/ContractPSI.h
#endif

static const int LED_FRAME_MAX_LEDS = 48;             // == NUM_LEDS (config.h is included after this header)
static const uint32_t LED_FRAME_US_PER_LED = 30;      // 24 bits of at most 1.25 us
static const uint32_t LED_FRAME_LOW_US = 300;         // the latch: later WS2812B revisions need 280 us of low

// n LEDs into 3 * n wire bytes: green, red, blue, each channel scale8()d, as the Pro Micro's show() stages them.
inline void ledStageGrb(const CRGB* leds, int n, uint8_t scale, uint8_t* out) {
  for (int i = 0; i < n; ++i) {
    *out++ = scale8(leds[i].g, scale);
    *out++ = scale8(leds[i].r, scale);
    *out++ = scale8(leds[i].b, scale);
  }
}

// Sink:
//   void begin(int pin)                          the data pin, driven low
//   void waitIdle()                              returns when the last frame has gone out: its bytes are free again
//   void send(const uint8_t* bytes, size_t n)    starts a frame and returns; the bytes stay as they are until waitIdle()
//   uint32_t nowUs()                             a microsecond clock that may wrap
//   void waitUs(uint32_t us)
template <class Sink>
class LedController {
public:
  template <typename CHIPSET, uint8_t DATA_PIN, EOrder ORDER>
  LedController& addLeds(CRGB* data, int nLeds) {
    static_assert(ORDER == GRB, "ledStageGrb writes GRB wire order only");
    m_leds = data;
    m_n = (nLeds > LED_FRAME_MAX_LEDS) ? LED_FRAME_MAX_LEDS : nLeds;
    m_sink.begin(DATA_PIN);
    m_sentUs = m_sink.nowUs();             // the line is low from here on
    m_frameUs = 0;
    return *this;
  }

  void setBrightness(uint8_t s) { m_scale = s; }

  // Zeroes the CRGB array; does not latch.
  void clear() {
    if (m_leds && m_n > 0) memset((void*)m_leds, 0, (size_t)m_n * sizeof(CRGB));
  }

  void show() { show(m_scale); }

  // Waits for the previous frame and its low time, if they are not over, then starts this one and returns.
  void show(uint8_t scale) {
    if (!m_leds || m_n <= 0) return;
#ifdef PSI_FRAME_GATE
    // The one place every frame leaves the board, as on the Pro Micro: the gate may lower the scale, or hold the
    // frame (negative), and then nothing is sent and the panel keeps what it shows.
    {
      const int gated = PSI_FRAME_GATE(m_leds, (uint8_t)m_n, scale);
      if (gated < 0) return;
      scale = (uint8_t)gated;
    }
#endif
    m_sink.waitIdle();                     // m_wire is the sink's until then
    ledStageGrb(m_leds, m_n, scale, m_wire);
    const uint32_t need = m_frameUs + LED_FRAME_LOW_US;
    const uint32_t since = m_sink.nowUs() - m_sentUs;                 // right across the clock's wrap
    if (since < need) m_sink.waitUs(need - since);
    m_sink.send(m_wire, (size_t)m_n * 3);
    // Read after send(): the first bit left no later than this, however long send() was held up.
    m_sentUs = m_sink.nowUs();
    m_frameUs = (uint32_t)m_n * LED_FRAME_US_PER_LED;
  }

private:
  Sink m_sink;
  CRGB* m_leds = nullptr;
  int m_n = 0;
  uint8_t m_scale = 255;
  uint32_t m_sentUs = 0;                   // when the last frame started
  uint32_t m_frameUs = 0;                  // and how long it takes on the wire
  uint8_t m_wire[LED_FRAME_MAX_LEDS * 3];
};

#endif  // LED_FRAME_H
