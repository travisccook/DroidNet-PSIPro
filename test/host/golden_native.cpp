// Golden-frame capture driver. Compiles Neil Hutchison's src/main.cpp
// UNMODIFIED against the host mocks and records every FastLED.show() frame.
// The golden contract: 1 kHz ideal millis, zero-cost show, cold-boot state,
// one process per capture (no cross-mode state leakage).
#include "native_mocks/Arduino.h"
// (native_mocks/FastLED.h is not included here: main.cpp names the S9 frame gate and then includes
// <FastLED.h> itself. ContractPSI.h refuses to build if the mock was compiled without the gate.)
#ifdef PSI_MESH                     // the ESP32 build: settings in Preferences, lines from the mesh (run.sh stage 11)
#include "Preferences.h"            // mesh_mocks
#else
#include "native_mocks/EEPROM.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../../src/main.cpp"  // the firmware, verbatim

static FILE* g_out = nullptr;
static uint32_t g_frameCount = 0;

static void frameHook(const CRGB* leds_, int n, uint8_t scale) {
  fwrite(&g_mock_millis, sizeof(uint32_t), 1, g_out);
  fputc(scale, g_out);
  fwrite(leds_, sizeof(CRGB), (size_t)n, g_out);
  g_frameCount++;
}

// One command line, as this build receives it.
static void feedLine(const char* line) {
#ifdef PSI_MESH
  if (!meshPush(2, line)) { fprintf(stderr, "the mesh queue refused: %s\n", line); exit(2); }
#else
  Serial1.feed(line); Serial1.feed("\r");
#endif
}

int main(int argc, char** argv) {
  const char* cmd = nullptr;
  const char* outPath = nullptr;
  const char* jumper = "front";
  unsigned long durMs = 10000, seed = 1, atMs = 0;
  int pot = 512;
  unsigned ee0 = 0xFF, ee1 = 0xFF, ee2 = 0xFF;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--cmd")) cmd = argv[++i];
    else if (!strcmp(argv[i], "--ms")) durMs = strtoul(argv[++i], 0, 10);
    else if (!strcmp(argv[i], "--at")) atMs = strtoul(argv[++i], 0, 10);
    else if (!strcmp(argv[i], "--jumper")) jumper = argv[++i];
    else if (!strcmp(argv[i], "--pot")) pot = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--seed")) seed = strtoul(argv[++i], 0, 10);
    else if (!strcmp(argv[i], "--eeprom")) sscanf(argv[++i], "%x,%x,%x", &ee0, &ee1, &ee2);
    else if (!strcmp(argv[i], "--out")) outPath = argv[++i];
    else { fprintf(stderr, "unknown arg %s\n", argv[i]); return 2; }
  }
  if (!cmd || !outPath) { fprintf(stderr, "need --cmd and --out\n"); return 2; }
  if (durMs >= 0x80000000UL) { fprintf(stderr, "duration too long\n"); return 2; }
  if (atMs > durMs) { fprintf(stderr, "--at %lu is past --ms %lu: the command would never fire\n", atMs, durMs); return 2; }

  g_avr_next = (uint32_t)seed;
  g_mock_analog = pot;
  const bool front = strcmp(jumper, "rear") != 0;
  // EEPROM image at the sketch's three config cells (include/config.h:349-352).
  // The placeholders in the task brief (ALWAYS_ON_CONFIG_ADDRESS,
  // INTERNAL_BRIGHTNESS_CONFIG_ADDRESS, GLOBAL_BRIGHTNESS_CONFIG_ADDRESS) do not
  // exist verbatim; config.h declares three plain `int` address variables instead:
  //   alwaysOnAddress = 0, externalPOTAddress = 1, internalBrightnessAddress = 2
  // ee0/ee1/ee2 are mapped by ADDRESS ORDER (0,1,2), matching both their declaration
  // order and the EEPROM.write() call order in main.cpp's P-command handler.
  //
  // Runtime semantics of each cell (setup(), src/main.cpp:407-429) — read these
  // before choosing --eeprom values, the gates are STRICT:
  //   cell 0 (ee0, alwaysOnAddress): ==0x00 -> alwaysOn=false (pattern runs its set
  //     time then returns to default); ==0x01 -> alwaysOn=true. ANY OTHER BYTE
  //     matches neither `if` and silently keeps the COMPILED default
  //     (config.h:21 alwaysOn = true).
  //   cell 1 (ee1, externalPOTAddress): STRICT 0/1 gate. ==0x00 -> POT-driven
  //     brightness (internalBrightness=false); ==0x01 -> FIXED brightness taken
  //     from cell 2 (internalBrightness=true). ANY OTHER BYTE silently keeps the
  //     compiled default false, i.e. behaves like 0x00 (POT path). So
  //     `--eeprom 00,14,14` exercises the POT path — its frame scales RAMP as the
  //     30-slot POT average warms up — NOT the fixed-brightness path.
  //   cell 2 (ee2, internalBrightnessAddress): loaded unconditionally into
  //     globalBrightnessValue, but INERT at render time unless cell 1 == 0x01
  //     (brightness() only returns it when internalBrightness is true).
  // Canonical fixed-brightness capture: `--eeprom 00,01,14` -> every frame's
  // scale byte is exactly 0x14.
#ifdef PSI_MESH
  // The same three cells and the jumper, as this build stores them. It has no pot, so cell 1 must be 1.
  if (ee1 != 1) { fprintf(stderr, "this build has no pot: --eeprom xx,01,xx only\n"); return 2; }
  Preferences prefs;
  prefs.begin("psi", false);
  prefs.putUChar("alwaysOn", (uint8_t)ee0);
  prefs.putUChar("extPot", (uint8_t)ee1);
  prefs.putUChar("intBright", (uint8_t)ee2);
  prefs.putBool("front", front);
  prefs.end();
#else
  g_mock_pins[JUMP_FRONT_REAR] = front ? 1 : 0;
  EEPROM.mem[alwaysOnAddress] = (uint8_t)ee0;
  EEPROM.mem[externalPOTAddress] = (uint8_t)ee1;
  EEPROM.mem[internalBrightnessAddress] = (uint8_t)ee2;
#endif

  g_out = fopen(outPath, "wb");
  if (!g_out) { perror(outPath); return 2; }
  fprintf(g_out, "PSIGOLD1 cmd=%s seed=%lu clock=1ms dur_ms=%lu jumper=%s pot=%d eeprom=%02x,%02x,%02x",
          cmd, seed, durMs, jumper, pot, ee0, ee1, ee2);
  // `at=` is only recorded when nonzero so the at=0 captures (the whole matrix
  // before --at existed) keep their committed headers byte-identical.
  if (atMs) fprintf(g_out, " at=%lu", atMs);
  fprintf(g_out, "\nFRAMES\n");

  g_frame_hook = frameHook;  // capture setup()-time frames too
  setup();
  // --cmd is one line fed at --at, or a script "<ms>@<line>;<ms>@<line>..." (lines hold no ';').
  // An item at 0 ms is fed before the clock starts, as every single-command golden always was.
  struct Ev { unsigned long t; char line[128]; };
  static Ev evs[16];
  int nev = 0;
  if (strchr(cmd, '@')) {
    char buf[512];
    snprintf(buf, sizeof buf, "%s", cmd);
    for (char* tok = strtok(buf, ";"); tok && nev < 16; tok = strtok(nullptr, ";")) {
      char* atp = strchr(tok, '@');
      if (!atp) { fprintf(stderr, "bad script item %s\n", tok); return 2; }
      evs[nev].t = strtoul(tok, 0, 10);
      snprintf(evs[nev].line, sizeof evs[nev].line, "%s", atp + 1);
      nev++;
    }
  } else {
    evs[0].t = atMs;
    snprintf(evs[0].line, sizeof evs[0].line, "%s", cmd);
    nev = 1;
  }
  for (int i = 0; i < nev; i++) if (evs[i].t == 0) feedLine(evs[i].line);
  for (uint32_t t = 1; t <= durMs; t++) {
    g_mock_millis = t;
    for (int i = 0; i < nev; i++) if (evs[i].t == t) feedLine(evs[i].line);
    loop();
#ifdef PSI_MODE_LOG  // looks_checks.py: when the firmware's own mode code changes, on stderr
    { static int lastCode = -999; if (lastPSIeventCode != lastCode) { fprintf(stderr, "MODE %lu %d\n", (unsigned long)t, lastPSIeventCode); lastCode = lastPSIeventCode; } }
#endif
#ifndef PSI_MESH
    serialEventRun();  // the Arduino core calls this after every loop()
#endif
  }
  fclose(g_out);
  fprintf(stderr, "%s: %u frames\n", outPath, g_frameCount);
  return 0;
}
