// test/host/test_timeline.cpp — the firmware (src/main.cpp, verbatim) on the golden harness's host
// mocks, driven by a scripted wire timeline, with assertions on the frames it shows.
//
// One scenario per process (the firmware keeps static state): `test_timeline --list` prints the
// names, `test_timeline <name>` runs one and exits 0 (pass) or 1 (fail). run.sh loops over the list.
// The build without the contract layer (-DPSI_NO_CONTRACT) runs its own, short scenario file,
// timeline_nocontract.inc.
// Assertions read only what is observable on the wire and at the LEDs: the frames FastLED.show()
// latched (time, master scale, pixels) and the replies sent (wireLog(): the bytes written to Serial1).
// They do not read contract globals, so they hold across refactors of the layer under test.
//
// With -DPSI_MESH (run.sh stage 11) it is the ESP32 build: settings in Preferences, lines through meshPush(), replies
// from meshSend.
#include "native_mocks/Arduino.h"
// (native_mocks/FastLED.h is not included here: main.cpp names the S9 frame gate and then includes
// <FastLED.h> itself. ContractPSI.h refuses to build if the mock was compiled without the gate.)
#ifdef PSI_MESH
#include "Preferences.h"       // mesh_mocks
#else
#include "native_mocks/EEPROM.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>      // fork: a scenario that needs several fresh firmwares runs each in a child
#include <sys/wait.h>
#include <string>
#include <vector>

#include "../../src/main.cpp"  // the firmware, verbatim

struct Frame {
  uint32_t t;
  uint8_t scale;
  uint8_t lit;          // pixels with any channel on
  CRGB px[NUM_LEDS];
  bool allAre(uint32_t rgb) const {
    for (int i = 0; i < NUM_LEDS; i++)
      if (px[i].r != ((rgb >> 16) & 0xFF) || px[i].g != ((rgb >> 8) & 0xFF) || px[i].b != (rgb & 0xFF)) return false;
    return true;
  }
};
struct Ev { uint32_t t; std::string line; bool i2c; };

static std::vector<Frame> g_frames;
static std::vector<Ev> g_evs;
static uint32_t g_now = 0;
static int g_fails = 0;

#ifdef PSI_ENABLE_I2C
void receiveEvent(int);
// An I2C line that arrives INSIDE a show() (atI2cInShow): FastLED's show() re-enables interrupts
// while it clocks the pixels out, so the TWI interrupt can run the receive callback in the middle
// of the mode step that is drawing. Taken by the first show() at or after g_isrFrom.
// atI2cInClear: the same inside a FastLED.clear(), so also under a step that never shows.
static std::string g_isrLine; static uint32_t g_isrFrom = 0, g_isrTookAt = 0; static bool g_inIsr = false, g_isrInClear = false;
static void isrTake(bool inClear) {
  if (g_isrFrom && !g_inIsr && inClear == g_isrInClear && g_mock_millis >= g_isrFrom) {
    g_isrFrom = 0; g_isrTookAt = g_mock_millis; g_inIsr = true;
    Wire.feed(g_isrLine.c_str()); receiveEvent((int)g_isrLine.size());
    g_inIsr = false;
  }
}
static void clearHook() { isrTake(true); }
#endif
static void hook(const CRGB* l, int n, uint8_t scale) {
  Frame f; f.t = g_mock_millis; f.scale = scale; f.lit = 0;
  for (int i = 0; i < n && i < NUM_LEDS; i++) { f.px[i] = l[i]; if (l[i].r | l[i].g | l[i].b) f.lit++; }
  g_frames.push_back(f);
#ifdef PSI_ENABLE_I2C
  isrTake(false);
#endif
}
// The replies sent so far, and the one reply to a Q with r=<route>: `body` is the text after ";S0!". On the wire the
// reply is one line with its route in front. On the mesh it is a text to one WCB, logged here as "<WCB> <text>\n";
// r=0 is the WCB that asked.
#ifdef PSI_MESH
static const uint8_t ASKER = 2;                        // the WCB every line comes from
static std::string g_meshLog;
static bool logMeshSend(uint8_t target, const char* text) {
  g_meshLog += std::to_string(target) + " " + text + "\n";
  return true;
}
static const char* wireLog() { return g_meshLog.c_str(); }
static std::string wireReply(int route, const std::string& body) {
  return std::to_string(route ? route : ASKER) + " ;S0!" + body + "\n";
}
#else
static const char* wireLog() { return Serial1.txLog; }
static std::string wireReply(int route, const std::string& body) {
  return (route ? ";W" + std::to_string(route) + "," : std::string()) + ";S0!" + body + "\r";
}
#endif
// Cold boot. ee: alwaysOn, pot-vs-internal, internal brightness (see golden_native.cpp for the gates).
static void boot(uint8_t ee0 = 0x00, uint8_t ee1 = 0x01, uint8_t ee2 = 20, bool front = true, int pot = 512) {
  g_avr_next = 1; g_mock_analog = pot;
#ifdef PSI_MESH
  Preferences prefs;
  prefs.begin("psi", false);
  prefs.putUChar("alwaysOn", ee0); prefs.putUChar("extPot", ee1); prefs.putUChar("intBright", ee2);
  prefs.putBool("front", front);
  prefs.end();
  meshSend = logMeshSend;
#else
  g_mock_pins[JUMP_FRONT_REAR] = front ? 1 : 0;
  EEPROM.mem[alwaysOnAddress] = ee0; EEPROM.mem[externalPOTAddress] = ee1; EEPROM.mem[internalBrightnessAddress] = ee2;
#endif
  g_frame_hook = hook;
#ifdef PSI_ENABLE_I2C
  g_clear_hook = clearHook;
#endif
  setup();
}
static void at(uint32_t t, const char* line) { g_evs.push_back({t, line, false}); }
#ifdef PSI_ENABLE_I2C
// A line from an I2C master at time t. The receive callback runs between two loop passes, as the
// TWI interrupt would run it.
static void atI2c(uint32_t t, const char* line) { g_evs.push_back({t, std::string(line) + "\r", true}); }
// The same line from inside the first show() at or after t.
static void atI2cInShow(uint32_t t, const char* line) { g_isrLine = std::string(line) + "\r"; g_isrFrom = t; g_isrInClear = false; }
// The same line from inside the first FastLED.clear() at or after t.
static void atI2cInClear(uint32_t t, const char* line) { g_isrLine = std::string(line) + "\r"; g_isrFrom = t; g_isrInClear = true; }
#endif
static void runTo(uint32_t t) {
  while (g_now < t) {
    g_now++; g_mock_millis = g_now;
    // The mock's RX buffer is 512 bytes for the life of the process and never rewinds; rewind it
    // whenever the firmware has drained it, or a long timeline silently loses its later lines.
    if (Serial1.rxHead == Serial1.rxTail) Serial1.rxHead = Serial1.rxTail = 0;
    for (const Ev& e : g_evs) if (e.t == g_now) {
#ifdef PSI_ENABLE_I2C
      if (e.i2c) { Wire.feed(e.line.c_str()); receiveEvent((int)e.line.size()); continue; }
#endif
#ifdef PSI_MESH
      // Several lines of one millisecond wait in the queue and run one a pass, here one a millisecond.
      if (!meshPush(ASKER, e.line.c_str())) { printf("  FAIL: the mesh queue refused: %s\n", e.line.c_str()); g_fails++; }
#else
      Serial1.feed(e.line.c_str()); Serial1.feed("\r");
#endif
    }
    loop();
#ifndef PSI_MESH
    serialEventRun();
#endif
  }
}
// The frame on the panel at time t: the last one latched at or before t.
static const Frame& shown(uint32_t t) {
  static Frame none{};
  const Frame* f = &none;
  for (const Frame& x : g_frames) { if (x.t <= t) f = &x; else break; }
  return *f;
}
// Frames latched in [a, b].
static std::vector<Frame> between(uint32_t a, uint32_t b) {
  std::vector<Frame> out;
  for (const Frame& x : g_frames) if (x.t >= a && x.t <= b) out.push_back(x);
  return out;
}
// Times at which the panel BECAME one solid colour (a frame that is all `rgb` after one that is not).
static std::vector<uint32_t> onsets(uint32_t a, uint32_t b, uint32_t rgb) {
  std::vector<uint32_t> out; bool was = false;
  for (const Frame& x : g_frames) {
    if (x.t > b) break;
    const bool is = x.allAre(rgb);
    if (x.t >= a && is && !was) out.push_back(x.t);
    was = is;
  }
  return out;
}
#define CHECK(cond, ...) do { if (!(cond)) { printf("  FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); g_fails++; } } while (0)

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final XOR), as verb V folds it.
static uint16_t crc16(const char* s) {
  uint16_t c = 0xFFFF;
  for (; *s; s++) { c ^= (uint16_t)((uint8_t)*s) << 8; for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1); }
  return c;
}

// ---------------------------------------------------------------------------------------------
// Scenarios. Front PSI, internal brightness 20 (EEPROM 00,01,14) unless a scenario says otherwise:
// the owner's brightness is 20, so native frames latch at scale 20.
// ---------------------------------------------------------------------------------------------

#ifndef PSI_NO_CONTRACT
// Holds today: a pushed score mixes native modes and contract effects (review S8).
static void score_mixes_native_and_contract() {
  boot();
  at(1000, "!**M:v=show"); at(1001, "!P*A:i=native:1,at=0"); at(1002, "!P*A:i=comet,c=00ff00,at=4");
  at(1003, "!P*A:i=native:15,at=8"); at(1004, "!**C:bpm=120,bpb=4,beat=0");
  runTo(6000);
  CHECK(shown(2500).lit == 48, "beats 0-3 should be the swipe (48 lit), saw %u lit", shown(2500).lit);
  const Frame& c = shown(4000);
  CHECK(c.lit > 0 && c.lit < 48 && c.px[20].r == 0 && c.px[20].b == 0, "beats 4-7 should be a green comet");
  unsigned most = 0;
  for (const Frame& f : between(5100, 6000)) if (f.lit > most) most = f.lit;
  CHECK(most > 0 && most <= 6, "beats 8+ should be Knight Rider (one column, <= 6 lit), saw up to %u lit", most);
}
#endif

struct Scenario { const char* name; void (*fn)(); };
// -DTIMELINE_SCENARIOS='"<file>"' runs another scenario file through the same harness.
#ifndef TIMELINE_SCENARIOS
#define TIMELINE_SCENARIOS "timeline_scenarios.inc"
#endif
#include TIMELINE_SCENARIOS
int main(int argc, char** argv) {
  std::vector<Scenario> all;
#ifndef PSI_NO_CONTRACT
  all.push_back({"score_mixes_native_and_contract", score_mixes_native_and_contract});
#endif
  for (const Scenario& s : kScenarios) all.push_back(s);
  if (argc == 2 && !strcmp(argv[1], "--list")) { for (const Scenario& s : all) puts(s.name); return 0; }
  if (argc != 2) { fprintf(stderr, "usage: %s --list | <scenario>\n", argv[0]); return 2; }
  for (const Scenario& s : all) if (!strcmp(s.name, argv[1])) {
    s.fn();
#ifdef PSI_MESH
    if (Serial1.txLen) { printf("  FAIL: this build has no Serial1, but wrote: %s\n", Serial1.txLog); g_fails++; }
#endif
    printf("%s %s\n", g_fails ? "FAIL" : "ok  ", s.name);
    return g_fails ? 1 : 0;
  }
  fprintf(stderr, "no scenario named %s\n", argv[1]);
  return 2;
}
