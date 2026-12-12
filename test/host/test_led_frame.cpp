// Host tests for include/led_frame.h: the bytes of one frame, and the ESP32's LED controller over a recording sink with
// a fake clock. Built twice by run.sh: with the S9 frame gate, and with -DLED_TEST_NO_GATE as a build without the
// contract layer has it. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#ifndef LED_TEST_NO_GATE
#define PSI_FRAME_GATE testGate        // named before FastLED.h, as main.cpp does
#endif
#include "../../include/FastLED.h"
#include "../../include/led_frame.h"
#include <cstdio>
#include <vector>

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

static const uint32_t kBitsPerLed = 24;
static const uint32_t kLowUs = 300;

// The wire: what was sent and when, on a clock that only the sink moves. send() returns at once, as the RMT's does, and
// the transfer then runs for 30 us an LED. The sender's buffer must not change until waitIdle() has returned.
struct Wire {
  uint32_t now = 1000000;
  int pin = -1;
  int lateUs = 0;                      // how long send() takes before the first bit leaves
  bool busy = false;                   // a transfer was started and nobody has waited for it
  const uint8_t* buf = nullptr;
  std::vector<uint8_t> bytes;          // the last frame, as it was when it was sent
  std::vector<uint32_t> starts, ends;
  std::vector<uint32_t> waits;         // every waitUs()
  int sends = 0, idles = 0;
  bool touched = false;                // the buffer changed while the transfer owned it
};
static Wire W;

struct RecordingSink {
  void begin(int pin) { W.pin = pin; }
  void waitIdle() {
    W.idles++;
    if (!W.busy) return;
    if (memcmp(W.buf, W.bytes.data(), W.bytes.size()) != 0) W.touched = true;
    if ((int32_t)(W.ends.back() - W.now) > 0) W.now = W.ends.back();
    W.busy = false;
  }
  void send(const uint8_t* bytes, size_t n) {
    CHECK(!W.busy);
    W.now += (uint32_t)W.lateUs;
    W.buf = bytes;
    W.bytes.assign(bytes, bytes + n);
    W.starts.push_back(W.now);
    W.ends.push_back(W.now + (uint32_t)(n * 8 / kBitsPerLed) * 30);
    W.sends++;
    W.busy = true;
  }
  uint32_t nowUs() { return W.now; }
  void waitUs(uint32_t us) { W.waits.push_back(us); W.now += us; }
};
typedef LedController<RecordingSink> Leds;

#ifndef LED_TEST_NO_GATE
static int g_gate = 0;                 // what the gate answers; kPass: the scale it was asked with
static const int kPass = 1000;
static int g_asked = 0, g_askedN = 0, g_askedScale = 0;
int testGate(const CRGB*, uint8_t n, uint8_t scale) {
  g_asked++; g_askedN = n; g_askedScale = scale;
  return g_gate == kPass ? scale : g_gate;
}
#endif

static void reset() {
  W = Wire();
#ifndef LED_TEST_NO_GATE
  g_gate = kPass; g_asked = 0;
#endif
}

static void test_stage_order_and_bounds() {
  const CRGB led[2] = { CRGB(10, 20, 30), CRGB(1, 2, 3) };
  uint8_t out[7] = { 0, 0, 0, 0, 0, 0, 0xAA };
  ledStageGrb(led, 1, 255, out);
  CHECK(out[0] == 20 && out[1] == 10 && out[2] == 30);
  CHECK(out[3] == 0);                  // one LED is three bytes
  ledStageGrb(led, 2, 255, out);
  CHECK(out[3] == 2 && out[4] == 1 && out[5] == 3 && out[6] == 0xAA);
}

static void test_stage_is_scale8() {
  int bad = 0;
  for (int v = 0; v < 256; v++) for (int s = 0; s < 256; s++) {
    const CRGB led((uint8_t)v, (uint8_t)(255 - v), (uint8_t)(v ^ 0x55));
    uint8_t out[3];
    ledStageGrb(&led, 1, (uint8_t)s, out);
    if (out[0] != scale8(led.g, (uint8_t)s) || out[1] != scale8(led.r, (uint8_t)s) ||
        out[2] != scale8(led.b, (uint8_t)s)) bad++;
  }
  CHECK(bad == 0);
}

static void test_surface() {
  reset();
  static Leds c; CRGB leds[48];
  c.show();                            // before addLeds: nothing to send
  CHECK(W.sends == 0);
  c.addLeds<WS2812, 5, GRB>(leds, 48);
  CHECK(W.pin == 5);
  fill_solid(leds, 48, CRGB(200, 100, 50));
  c.setBrightness(20);
  c.show();                            // the stored brightness
  CHECK(W.sends == 1 && W.bytes.size() == 144);
  CHECK(W.bytes[0] == scale8(100, 20) && W.bytes[1] == scale8(200, 20) && W.bytes[143] == scale8(50, 20));
  c.show(255);                         // this call's only
  CHECK(W.bytes[1] == 200);
  c.show();
  CHECK(W.bytes[1] == scale8(200, 20));
  c.clear();                           // the pixels, not the panel
  CHECK(leds[0].r == 0 && leds[47].b == 0 && W.sends == 3);
  c.show();
  CHECK(W.sends == 4 && W.bytes == std::vector<uint8_t>(144, 0));
}

static void test_led_count_is_capped() {
  reset();
  static Leds c; static CRGB leds[60];
  fill_solid(leds, 60, CRGB(1, 2, 3));
  c.addLeds<WS2812, 5, GRB>(leds, 60);
  c.show(255);
  CHECK(W.bytes.size() == 144);
}

static void test_gap_between_frames() {
  reset();
  static Leds c; CRGB leds[48];
  fill_solid(leds, 48, CRGB(1, 2, 3));
  c.addLeds<WS2812, 5, GRB>(leds, 48);
  c.show(255);
  const uint32_t before = W.now;
  CHECK(before - W.starts[0] == 0);    // show() did not wait for its own frame
  c.show(255);
  CHECK(W.ends[0] - W.starts[0] == 1440);
  CHECK(W.starts[1] - W.ends[0] >= kLowUs);
  CHECK(W.starts[1] - before <= 1740); // and no longer than it has to
  W.lateUs = 900;                      // something held send() up before the first bit
  c.show(255);
  W.lateUs = 0;
  c.show(255);
  CHECK(W.starts[3] - W.ends[2] >= kLowUs);
  W.now += 26000;                      // a frame gate later: nothing to wait for
  const size_t waits = W.waits.size();
  const uint32_t t = W.now;
  c.show(255);
  CHECK(W.waits.size() == waits && W.starts[4] == t);
}

static void test_gap_follows_the_led_count() {
  reset();
  static Leds c; CRGB leds[10];
  fill_solid(leds, 10, CRGB(1, 2, 3));
  c.addLeds<WS2812, 5, GRB>(leds, 10);
  c.show(255); c.show(255);
  CHECK(W.ends[0] - W.starts[0] == 300);
  CHECK(W.starts[1] - W.starts[0] == 300 + kLowUs);
}

static void test_buffer_is_left_alone_until_idle() {
  reset();
  static Leds c; CRGB leds[48];
  c.addLeds<WS2812, 5, GRB>(leds, 48);
  for (int i = 0; i < 20; i++) {
    fill_solid(leds, 48, CRGB((uint8_t)(i * 11 + 1), (uint8_t)(i * 7), (uint8_t)(255 - i)));
    const int idles = W.idles;
    c.show((uint8_t)(255 - i));        // each frame differs from the one on the wire
    CHECK(W.idles == idles + 1);
  }
  CHECK(W.sends == 20 && !W.touched);
}

static void test_clock_wrap() {
  // The second frame comes d us after the first, with the 32-bit microsecond clock wrapping in between (or just not).
  const uint32_t ds[] = { 0, 1, 500, 1439, 1440, 1739, 1740, 1741, 26000, 0x7FFFFFFFu, 0x80000000u, 0xFFFFF000u };
  for (uint32_t d : ds) for (uint32_t back = 0; back <= 2000; back += 100) {
    reset();
    Leds c; CRGB leds[48];
    fill_solid(leds, 48, CRGB(1, 2, 3));
    W.now = 0u - back;
    c.addLeds<WS2812, 5, GRB>(leds, 48);
    c.show(255);
    W.now = W.starts[0] + d;
    if (d >= 1440) W.busy = false;     // it ended long ago
    W.waits.clear();
    const uint32_t t = W.now;
    c.show(255);
    uint32_t waited = 0;
    for (uint32_t w : W.waits) waited += w;
    CHECK(waited <= 1740);
    CHECK(W.starts[1] - t <= 1740);
    CHECK(W.starts[1] - W.starts[0] >= 1740);
  }
}

#ifndef LED_TEST_NO_GATE
static void test_gate() {
  reset();
  static Leds c; CRGB leds[48];
  fill_solid(leds, 48, CRGB(200, 100, 50));
  c.addLeds<WS2812, 5, GRB>(leds, 48);
  c.show(255);
  CHECK(g_asked == 1 && g_askedN == 48 && g_askedScale == 255);
  const std::vector<uint8_t> first = W.bytes;
  const uint32_t t = W.now;
  fill_solid(leds, 48, CRGB(9, 9, 9));
  g_gate = -1;                         // held: the panel keeps the previous frame, and nothing is waited for
  c.show(255);
  CHECK(g_asked == 2 && W.sends == 1 && W.bytes == first && W.now == t);
  CHECK(memcmp(W.buf, first.data(), first.size()) == 0);
  fill_solid(leds, 48, CRGB(200, 100, 50));
  g_gate = 7;                          // dimmed
  c.show(255);
  CHECK(W.sends == 2);
  CHECK(W.bytes[0] == scale8(100, 7) && W.bytes[1] == scale8(200, 7) && W.bytes[2] == scale8(50, 7));
  g_gate = 0;                          // dark is a frame, not a hold
  c.show(255);
  CHECK(W.sends == 3 && W.bytes == std::vector<uint8_t>(144, 0));
}
#endif

int main() {
  test_stage_order_and_bounds();
  test_stage_is_scale8();
  test_surface();
  test_led_count_is_capped();
  test_gap_between_frames();
  test_gap_follows_the_led_count();
  test_buffer_is_left_alone_until_idle();
  test_clock_wrap();
#ifndef LED_TEST_NO_GATE
  test_gate();
  const char* build = "with the frame gate";
#else
  const char* build = "without it";
#endif
  if (g_fail) { printf("%d/%d checks FAILED (%s)\n", g_fail, g_total, build); return 1; }
  printf("OK  led frame and controller, %s: %d checks\n", build, g_total);
  return 0;
}
