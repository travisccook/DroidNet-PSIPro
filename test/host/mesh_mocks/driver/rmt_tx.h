// Host stand-in for the parts of ESP-IDF's RMT driver that src/esp32/rmt_sink.h uses: every call is written down in
// g_rmt.calls, and a test sets what each one answers.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include "../esp_log.h"

typedef int gpio_num_t;
typedef struct rmt_channel_t* rmt_channel_handle_t;
typedef struct rmt_encoder_t* rmt_encoder_handle_t;
enum { RMT_CLK_SRC_DEFAULT = 0 };
struct rmt_tx_channel_config_t {
  gpio_num_t gpio_num; int clk_src; uint32_t resolution_hz; size_t mem_block_symbols; size_t trans_queue_depth;
  struct { uint32_t with_dma : 1; } flags;
};
struct rmt_symbol_word_t { uint16_t duration0 : 15, level0 : 1, duration1 : 15, level1 : 1; };
struct rmt_bytes_encoder_config_t { rmt_symbol_word_t bit0, bit1; struct { uint32_t msb_first : 1; } flags; };
struct rmt_transmit_config_t { int loop_count; struct { uint32_t queue_nonblocking : 1; } flags; };

struct RmtFake {
  std::string calls;                       // "new encoder enable wait ..."
  esp_err_t wait = ESP_OK, disable = ESP_OK, enable = ESP_OK, create = ESP_OK, transmit = ESP_OK;
  esp_err_t did(const char* what, esp_err_t e) { calls += what; calls += ' '; return e; }
};
inline RmtFake g_rmt;

inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t*, rmt_channel_handle_t* c) {
  if (g_rmt.create == ESP_OK) *c = (rmt_channel_handle_t)&g_rmt;
  return g_rmt.did("new", g_rmt.create);
}
inline esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t*, rmt_encoder_handle_t* e) {
  *e = (rmt_encoder_handle_t)&g_rmt;
  return g_rmt.did("encoder", ESP_OK);
}
inline esp_err_t rmt_enable(rmt_channel_handle_t) { return g_rmt.did("enable", g_rmt.enable); }
inline esp_err_t rmt_disable(rmt_channel_handle_t) { return g_rmt.did("disable", g_rmt.disable); }
inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t, int) { return g_rmt.did("wait", g_rmt.wait); }
inline esp_err_t rmt_transmit(rmt_channel_handle_t, rmt_encoder_handle_t, const void*, size_t, const rmt_transmit_config_t*) {
  return g_rmt.did("transmit", g_rmt.transmit);
}
