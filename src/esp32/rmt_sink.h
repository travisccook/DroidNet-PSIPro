// The LED strand on the ESP32-S3: LedController's sink (include/led_frame.h) over the RMT peripheral, which sends a
// frame in the background. Included by include/FastLED.h.
// Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#ifndef RMT_SINK_H
#define RMT_SINK_H

#include <Arduino.h>
#include <driver/rmt_encoder.h>
#include <driver/rmt_tx.h>
#include <esp_log.h>
#include <esp_timer.h>
#include "../../include/led_frame.h"

// An RMT error is never fatal: the panel goes dark or keeps its last frame, loop() runs on. The first one is printed,
// and the one that ends the output for good (": off"); the driver's own log would repeat them at every frame.
class RmtSink {
public:
  void begin(int pin) {
    if (m_channel) return;
    // In setup(): the Arduino core sets every tag's level before that, and not again.
    esp_log_level_set("rmt", ESP_LOG_NONE);
    rmt_tx_channel_config_t ch = {};
    ch.gpio_num = (gpio_num_t)pin;
    ch.clk_src = RMT_CLK_SRC_DEFAULT;
    ch.resolution_hz = 10000000;           // a tick is 0.1 us
    ch.mem_block_symbols = kSymbols;
    ch.trans_queue_depth = 1;              // show() waits for the last frame before it sends the next
    ch.flags.with_dma = 1;

    rmt_bytes_encoder_config_t enc = {};
    enc.bit0 = symbol(3, 9);               // 0.3 us high, 0.9 us low
    enc.bit1 = symbol(8, 4);               // 0.8 us high, 0.4 us low
    enc.flags.msb_first = 1;

    m_ready = ok("channel", rmt_new_tx_channel(&ch, &m_channel)) &&
              ok("encoder", rmt_new_bytes_encoder(&enc, &m_encoder)) &&
              ok("enable", rmt_enable(m_channel));
  }

  void waitIdle() {
    report();
    if (!m_ready) return;
    // A frame takes 1.4 ms. One that has not ended in 10 ms is stopped, so that its bytes are free again.
    if (ok("wait", rmt_tx_wait_all_done(m_channel, 10))) return;
    report();
    m_said = false;                        // if it does not come back, that is said too
    m_ready = ok("stop", rmt_disable(m_channel)) && ok("restart", rmt_enable(m_channel));
    m_said = true;
    // LedController counts the low time from the end of a whole frame. This one was cut: without a latch here the LEDs
    // would take the next frame as the rest of it.
    if (m_ready) waitUs(LED_FRAME_LOW_US);
  }

  void send(const uint8_t* bytes, size_t n) {
    if (!m_ready) return;
    rmt_transmit_config_t tx = {};         // once, and the line low after it
    tx.flags.queue_nonblocking = 1;
    ok("send", rmt_transmit(m_channel, m_encoder, bytes, n, &tx));
  }

  uint32_t nowUs() { return (uint32_t)esp_timer_get_time(); }
  void waitUs(uint32_t us) { delayMicroseconds(us); }

private:
  // Room for a whole frame and its end mark (rounded up to a multiple of 64), so that no interrupt has to refill the
  // buffer while the frame is on the wire: one that came late would break the frame.
  static const size_t kSymbols = ((size_t)LED_FRAME_MAX_LEDS * 24 + 1 + 63) / 64 * 64;

  static rmt_symbol_word_t symbol(uint16_t highTicks, uint16_t lowTicks) {
    rmt_symbol_word_t s = {};
    s.level0 = 1; s.duration0 = highTicks;
    s.level1 = 0; s.duration1 = lowTicks;
    return s;
  }

  // Keeps the error, the first time, for report(): it is printed at the next frame, as begin() runs before setup() has
  // opened Serial.
  bool ok(const char* what, esp_err_t e) {
    if (e == ESP_OK) return true;
    if (!m_said) { m_said = true; m_error = e; m_what = what; }
    return false;
  }
  // Never waits: Serial drops what nobody reads (setup() sets no transmit timeout), and all of it before it is open.
  void report() {
    if (m_error == ESP_OK) return;
    Serial.printf("LED output: RMT %s failed (%s)%s\n", m_what, esp_err_to_name(m_error), m_ready ? "" : ": off");
    m_error = ESP_OK;
  }

  rmt_channel_handle_t m_channel = nullptr;
  rmt_encoder_handle_t m_encoder = nullptr;
  bool m_ready = false;
  esp_err_t m_error = ESP_OK;              // not printed yet
  const char* m_what = "";
  bool m_said = false;                     // an error has been kept: later ones are not
};

#endif  // RMT_SINK_H
