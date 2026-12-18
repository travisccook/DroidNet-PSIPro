// The ESP32 build's own looks: thirteen animations the Pro Micro has no room for (modes 23 to 35).
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
//
// Standalone modes, started like any other with the T command (0T23, 4T30, 0T27|20, ...). They are not part of the
// Driveable-Animation Contract: a show cannot select them (the contract's allow-list stops at 22 and 92).
//
//   23 plasma      slow flowing waves in the panel's two colours            runs until the next command
//   24 fire        embers rising from the bottom row                        runs until the next command
//   25 heartbeat   a double thump spreading from the centre                 runs until the next command
//   26 breathe     the whole panel fading slowly up and down                runs until the next command
//   27 rain        drops trickling down the columns                         runs until the next command
//   28 glitch      a steady panel with bursts of corruption                 4 s, then the default pattern
//   29 ripple      rings spreading from random points                       runs until the next command
//   30 segments    four pie slices turning around the centre                runs until the next command
//   31 radar       a round radar beam with blips it lights as it passes     runs until the next command
//   32 warp        stars streaking outward, a flash, then fading out        5.5 s, then the default pattern
//   33 stars       twinkling stars and the odd shooting star                runs until the next command
//   34 brownout    flicker, sag, near-dark, recovery                        5 s, then the default pattern
//   35 boot        pixel test, sweep, colour test, then the panel's colour  4.6 s, then the default pattern
//
// The "panel's colours" are primary_color() and secondary_color(): blue and red on a front PSI, green and yellow on a
// rear one. Fire and the boot's colour test keep their own colours on both.
//
// Timing (the |seconds of the T command). A look that runs until the next command takes it as every mode does: the
// global timeout, which a saved "always on" setting overrides. The four events (28, 32, 34, 35) have a length of their
// own and end by themselves, always on or not: |seconds sets that length instead (|256 for ever). Longer than their
// own length, glitch and brownout repeat, warp cruises at speed before it fades, and boot holds the panel's colour.
//
// Every look is drawn from the time since it started, not from a frame count, so it runs at the same speed whatever
// the frame rate. Randomness is random(), so the host harness can replay it (test/host/looks_checks.py,
// run.sh stage [11b]).
//
// The panel is round: 6 rows of 6, 8, 10, 10, 8 and 6 LEDs (ledMatrix, config.h), row 0 at the top. For a circle the
// LEDs sit about 0.6 of a row apart across, so a column is LOOK_XS wide in row units.
//
// Included by src/main.cpp after psi_vm.h, in the PSI_MESH build only.
#pragma once
#ifdef PSI_MESH
#include <math.h>
#include <string.h>

enum : uint8_t {
  LOOK_PLASMA = 23, LOOK_FIRE, LOOK_HEARTBEAT, LOOK_BREATHE, LOOK_RAIN, LOOK_GLITCH, LOOK_RIPPLE, LOOK_SEGMENTS,
  LOOK_RADAR, LOOK_WARP, LOOK_STARS, LOOK_BROWNOUT, LOOK_BOOT,
  LOOK_FIRST = LOOK_PLASMA, LOOK_LAST = LOOK_BOOT
};
static_assert(LOOK_BOOT == 35, "the looks are modes 23 to 35");

inline bool psiIsLook(int mode) { return mode >= LOOK_FIRST && mode <= LOOK_LAST; }

// Each event's own length, in ms.
static const uint32_t LOOK_GLITCH_MS = 4000, LOOK_WARP_MS = 5500, LOOK_BROWNOUT_MS = 5000, LOOK_BOOT_MS = 4600;

// ---- geometry --------------------------------------------------------------------------------------------------------
static const float LOOK_XS = 0.6f;     // a column's width in rows (see above)
static const float LOOK_TAU = 6.2831853f;

struct LookPos { float x, y, r, a, rn; uint8_t col, row; };   // y down; a = atan2(y, x); rn = r / the panel's radius
static LookPos g_lookPos[NUM_LEDS];
static bool g_lookPosReady = false;

static void lookGeometry() {
  if (g_lookPosReady) return;
  float rmax = 0;
  for (uint8_t c = 0; c < COLUMNS; c++)
    for (uint8_t r = 0; r < LEDS_PER_COLUMN; r++) {
      const int8_t i = psiLed(c, r);
      if (i < 0) continue;
      LookPos& p = g_lookPos[i];
      p.col = c; p.row = r;
      p.x = (c - 4.5f) * LOOK_XS;
      p.y = r - 2.5f;
      p.r = sqrtf(p.x * p.x + p.y * p.y);
      p.a = atan2f(p.y, p.x);
      if (p.r > rmax) rmax = p.r;
    }
  for (uint8_t i = 0; i < NUM_LEDS; i++) g_lookPos[i].rn = g_lookPos[i].r / rmax;
  g_lookPosReady = true;
}

// ---- colour helpers ----------------------------------------------------------------------------------------------------
static inline float lookClamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline uint8_t lookByte(float v) { return (uint8_t)(lookClamp(v) * 255.0f + 0.5f); }
static inline CRGB lookRGB(float r, float g, float b) { return CRGB(lookByte(r), lookByte(g), lookByte(b)); }
// c at level v (0..1), linear.
static inline CRGB lookScale(const CRGB& c, float v) {
  v = lookClamp(v);
  return CRGB((uint8_t)(c.r * v + 0.5f), (uint8_t)(c.g * v + 0.5f), (uint8_t)(c.b * v + 0.5f));
}
// c at a perceived level v: LEDs look much brighter than their duty at the low end, so fades go through v squared.
static inline CRGB lookDim(const CRGB& c, float v) { v = lookClamp(v); return lookScale(c, v * v); }
static inline CRGB lookMix(const CRGB& a, const CRGB& b, float t) {
  t = lookClamp(t);
  return CRGB((uint8_t)(a.r + (b.r - a.r) * t + 0.5f), (uint8_t)(a.g + (b.g - a.g) * t + 0.5f),
              (uint8_t)(a.b + (b.b - a.b) * t + 0.5f));
}
static inline uint8_t lookSum(uint8_t a, uint8_t b) { const int s = a + b; return (uint8_t)(s > 255 ? 255 : s); }
static inline CRGB lookAdd(const CRGB& a, const CRGB& b) {
  return CRGB(lookSum(a.r, b.r), lookSum(a.g, b.g), lookSum(a.b, b.b));
}
static inline float lookSmooth(float e0, float e1, float x) {   // smoothstep
  const float t = lookClamp((x - e0) / (e1 - e0));
  return t * t * (3 - 2 * t);
}
static inline float lookFrac(float x) { return x - floorf(x); }
static inline float lookWrap(float a) {           // to [0, tau)
  a = fmodf(a, LOOK_TAU);
  return a < 0 ? a + LOOK_TAU : a;
}
static inline float lookRand(float lo, float hi) { return lo + (hi - lo) * (float)random(0, 10001) / 10000.0f; }
static const CRGB LOOK_WHITE = CRGB(255, 255, 255);
static const CRGB LOOK_BLACK = CRGB(0, 0, 0);

// ---- state -------------------------------------------------------------------------------------------------------------
static uint32_t g_lookStart = 0;   // millis() when the look began
static uint32_t g_lookLast = 0;    // the frame before's millis(), for looks that move by dt
static uint32_t g_lookLen = 0;     // an event's length in ms; 0 = for ever

struct LookDrop { float head, speed, tail; };                      // rain, one per column
struct LookRipple { float cx, cy; uint32_t born; bool on, second; };
struct LookBlip { uint8_t led; uint32_t lit; uint8_t sweeps; };
struct LookStreak { float a, rho, k; bool on; };

static struct {
  uint8_t heat[COLUMNS][LEDS_PER_COLUMN];       // fire
  uint32_t fireStepAt;
  LookDrop drop[COLUMNS];                        // rain
  uint32_t glitchBurstAt, glitchBurstEnd, glitchFrameAt;   // glitch
  CRGB glitchFrame[NUM_LEDS];
  LookRipple ripple[4];                          // ripple
  uint32_t rippleNextAt;
  bool rippleSecond;
  LookBlip blip[3];                              // radar
  float radarLastPhi;
  LookStreak streak[16];                         // warp
  float warpSpawn;
  float starW[NUM_LEDS], starPhase[NUM_LEDS];    // stars (w 0: not a star)
  uint8_t starTint[NUM_LEDS];
  uint32_t shootAt; int8_t shootRow;
  uint8_t order[NUM_LEDS];                       // brownout: the order LEDs drop out in
  uint32_t flickAt; float flickLevel; int8_t flickOff[2];
} g_look;

static void lookShuffle(uint8_t* a, uint8_t n) {
  for (uint8_t i = 0; i < n; i++) a[i] = i;
  for (uint8_t i = n - 1; i > 0; i--) {
    const uint8_t j = (uint8_t)random(0, i + 1);
    const uint8_t t = a[i]; a[i] = a[j]; a[j] = t;
  }
}

static bool lookIsEvent(int mode) {
  return mode == LOOK_GLITCH || mode == LOOK_WARP || mode == LOOK_BROWNOUT || mode == LOOK_BOOT;
}
static uint32_t lookNaturalMs(int mode) {
  switch (mode) {
    case LOOK_GLITCH:   return LOOK_GLITCH_MS;
    case LOOK_WARP:     return LOOK_WARP_MS;
    case LOOK_BROWNOUT: return LOOK_BROWNOUT_MS;
    case LOOK_BOOT:     return LOOK_BOOT_MS;
    default:            return 0;
  }
}

// A phase in radians (rate in radians a second), reduced to one turn in double precision, so a look
// left running for days keeps its smoothness (a float of the milliseconds loses it after about a day).
static float lookPhase(uint32_t t, double perSec) {
  return (float)fmod((double)t * perSec / 1000.0, (double)LOOK_TAU);
}
// A signed "now is at or past then", right across millis() wrapping.
static inline bool lookDue(uint32_t t, uint32_t at) { return (int32_t)(t - at) >= 0; }

// ---- 23 plasma -----------------------------------------------------------------------------------------------------------
static void lookPlasma(uint32_t t) {
  const float a1 = lookPhase(t, 0.8), a2 = lookPhase(t, 0.5), a3 = lookPhase(t, 0.6), a4 = lookPhase(t, 0.9);
  const float a5 = lookPhase(t, 0.7);
  const CRGB p = primary_color(), q = secondary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const LookPos& o = g_lookPos[i];
    // Waves about one panel wide, so neighbours differ a little rather than flip colour.
    const float v = sinf(o.x * 0.9f + a1) + sinf(o.y * 0.7f - a2)
                  + sinf((o.x + o.y) * 0.6f + a3) + sinf(o.r * 1.1f - a4);
    const float u = (v + 4.0f) / 8.0f;                          // 0..1
    const float lvl = 0.35f + 0.65f * (0.5f + 0.5f * sinf(u * LOOK_TAU + a5));
    leds[i] = lookDim(lookMix(p, q, lookSmooth(0.30f, 0.70f, u)), lvl);
  }
}

// ---- 24 fire -------------------------------------------------------------------------------------------------------------
// A heat field per column, sparked on the bottom row and carried upward as it cools.
static CRGB lookHeatColour(uint8_t h) {
  const float v = h / 255.0f;
  if (v < 0.33f) return lookRGB(v / 0.33f * 0.85f, 0, 0);                              // black to deep red
  if (v < 0.66f) return lookRGB(0.85f + (v - 0.33f) / 0.33f * 0.15f, (v - 0.33f) / 0.33f * 0.45f, 0);   // to orange
  return lookRGB(1.0f, 0.45f + (v - 0.66f) / 0.34f * 0.40f, (v - 0.66f) / 0.34f * 0.20f);             // to yellow
}
static void lookFireStep() {
  uint8_t (&h)[COLUMNS][LEDS_PER_COLUMN] = g_look.heat;
  for (uint8_t c = 0; c < COLUMNS; c++)
    for (uint8_t r = 0; r < LEDS_PER_COLUMN; r++) {
      const uint8_t cool = (uint8_t)random(0, 26 + (LEDS_PER_COLUMN - 1 - r) * 16);   // row 0, the top, cools fastest
      h[c][r] = h[c][r] > cool ? h[c][r] - cool : 0;
    }
  for (uint8_t c = 0; c < COLUMNS; c++)                         // heat rises: row r takes from the two below it
    for (uint8_t r = 0; r + 2 < LEDS_PER_COLUMN; r++)
      h[c][r] = (uint8_t)((h[c][r + 1] * 2 + h[c][r + 2]) / 3);
  uint8_t row4[COLUMNS];                                        // a little sideways spread, so flames lean
  for (uint8_t c = 0; c < COLUMNS; c++) row4[c] = h[c][4];
  for (uint8_t c = 1; c + 1 < COLUMNS; c++) h[c][4] = (uint8_t)((row4[c - 1] + row4[c] * 2 + row4[c + 1]) / 4);
  for (uint8_t r = 2; r < 4; r++) {                             // the edge columns have only rows 2 and 3: no row 4
    h[0][r] = (uint8_t)((h[1][r] * 2 + h[0][r]) / 3);          // to heat them from, so they take it from beside
    h[COLUMNS - 1][r] = (uint8_t)((h[COLUMNS - 2][r] * 2 + h[COLUMNS - 1][r]) / 3);
  }
  for (uint8_t n = 0; n < 2; n++)                               // sparks on the bottom two rows, mostly the middle
    if (random(0, 255) < 150) {
      const uint8_t c = (uint8_t)random(2, 8);
      const uint8_t r = (uint8_t)random(4, 6);
      const int hot = h[c][r] + (int)random(140, 256);
      h[c][r] = (uint8_t)(hot > 255 ? 255 : hot);
    }
}
static void lookFire(uint32_t t) {
  while ((int32_t)(t - g_look.fireStepAt) >= 0) {             // 25 steps a second whatever the frame rate
    lookFireStep();
    g_look.fireStepAt += 40;
    if ((int32_t)(t - g_look.fireStepAt) > 400) g_look.fireStepAt = t + 40;   // after a long stall: no catching up
  }
  for (uint8_t i = 0; i < NUM_LEDS; i++) leds[i] = lookHeatColour(g_look.heat[g_lookPos[i].col][g_lookPos[i].row]);
}

// ---- 25 heartbeat --------------------------------------------------------------------------------------------------------
static inline float lookBeatEnv(float dt) {   // one thump: 40 ms up, then an exponential fall
  if (dt < 0) return 0;
  if (dt < 40) return dt / 40.0f;
  return expf(-(dt - 40) / 170.0f);
}
static void lookHeartbeat(uint32_t t) {
  const float period = 860.0f;                 // about 70 a minute
  const CRGB q = secondary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const float tp = fmodf((float)(t % 860) - g_lookPos[i].rn * 110.0f + period, period);   // the beat spreads outward
    float b = lookBeatEnv(tp) + 0.6f * lookBeatEnv(tp - 250.0f);
    b += 0.6f * lookBeatEnv(tp + period - 250.0f);              // the second thump of the cycle before
    leds[i] = lookDim(q, 0.10f + 0.90f * lookClamp(b));
  }
}

// ---- 26 breathe ----------------------------------------------------------------------------------------------------------
static void lookBreathe(uint32_t t) {
  const float period = 4500.0f;
  const CRGB p = primary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const float ph = ((float)(t % 4500) - g_lookPos[i].rn * 350.0f) / period;    // the centre leads the rim a little
    const float w = 0.5f - 0.5f * cosf(LOOK_TAU * ph);
    leds[i] = lookDim(p, 0.18f + 0.82f * w);
  }
}

// ---- 27 rain -------------------------------------------------------------------------------------------------------------
static void lookRainDrop(LookDrop& d, bool first) {
  d.speed = lookRand(3.5f, 8.0f);              // rows a second
  d.tail = lookRand(1.5f, 3.5f);
  d.head = first ? lookRand(-6.0f, 5.0f) : -lookRand(0.5f, 4.0f);   // a gap before the next one
}
static void lookRain(uint32_t t, float dt) {
  (void)t;
  for (uint8_t c = 0; c < COLUMNS; c++) {
    LookDrop& d = g_look.drop[c];
    d.head += d.speed * dt;
    if (d.head - d.tail > LEDS_PER_COLUMN) lookRainDrop(d, false);
  }
  const CRGB p = primary_color();
  const CRGB headCol = lookMix(p, LOOK_WHITE, 0.65f);
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const LookDrop& d = g_look.drop[g_lookPos[i].col];
    const float behind = d.head - g_lookPos[i].row;    // how far the head is past this LED
    if (behind < -0.5f) { leds[i] = LOOK_BLACK; continue; }
    if (behind < 0.5f) {                                 // the head: brightest on the LED nearest it
      leds[i] = lookDim(headCol, 1.0f - fabsf(behind) * 0.6f);
      continue;
    }
    leds[i] = lookDim(p, 1.0f - (behind - 0.5f) / d.tail);
  }
}

// ---- 28 glitch (event) ---------------------------------------------------------------------------------------------------
static void lookGlitchFrame() {
  const CRGB p = primary_color(), q = secondary_color();
  const long kind = random(0, 4);
  for (uint8_t i = 0; i < NUM_LEDS; i++) g_look.glitchFrame[i] = lookScale(p, 0.45f);
  if (kind == 0) {                       // tears: one or two rows torn off in another colour, shifted along
    for (uint8_t n = (uint8_t)random(1, 3); n > 0; n--) {
      const uint8_t row = (uint8_t)random(0, LEDS_PER_COLUMN);
      const uint8_t from = (uint8_t)random(0, COLUMNS);
      const CRGB c = random(0, 2) ? q : LOOK_WHITE;
      for (uint8_t i = 0; i < NUM_LEDS; i++)
        if (g_lookPos[i].row == row && g_lookPos[i].col >= from) g_look.glitchFrame[i] = c;
    }
  } else if (kind == 1) {                // noise: a third of the panel scrambled
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
      if (random(0, 3)) continue;
      const long k = random(0, 4);
      g_look.glitchFrame[i] = k == 0 ? LOOK_WHITE : k == 1 ? q : k == 2 ? LOOK_BLACK : p;
    }
  } else if (kind == 2) {                // dropout: the panel goes dark but for a band
    const uint8_t col = (uint8_t)random(0, COLUMNS - 2);
    for (uint8_t i = 0; i < NUM_LEDS; i++)
      g_look.glitchFrame[i] = (g_lookPos[i].col >= col && g_lookPos[i].col < col + 2) ? p : LOOK_BLACK;
  } else {                               // banded: rows of the two colours, full on
    for (uint8_t i = 0; i < NUM_LEDS; i++) g_look.glitchFrame[i] = (g_lookPos[i].row & 1) ? p : q;
  }
}
static void lookGlitch(uint32_t t) {
  if (lookDue(t, g_look.glitchBurstEnd) && lookDue(t, g_look.glitchBurstAt)) {   // the burst is over: plan the next one
    g_look.glitchBurstAt = t + (uint32_t)random(200, 900);
    g_look.glitchBurstEnd = g_look.glitchBurstAt + (uint32_t)random(60, 260);
  }
  const bool burst = lookDue(t, g_look.glitchBurstAt) && !lookDue(t, g_look.glitchBurstEnd);
  if (burst) {
    if (t >= g_look.glitchFrameAt) {     // a new corruption every 40 to 80 ms while it lasts
      lookGlitchFrame();
      g_look.glitchFrameAt = t + (uint32_t)random(40, 80);
    }
    for (uint8_t i = 0; i < NUM_LEDS; i++) leds[i] = g_look.glitchFrame[i];
    return;
  }
  g_look.glitchFrameAt = 0;
  const CRGB p = primary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) leds[i] = lookScale(p, 0.45f);
  if (random(0, 5) == 0) leds[random(0, NUM_LEDS)] = LOOK_WHITE;   // a stray pixel now and then
}

// ---- 29 ripple -----------------------------------------------------------------------------------------------------------
static const float LOOK_RIPPLE_SPEED = 3.0f;      // rows a second
static const float LOOK_RIPPLE_LIFE = 1800.0f;    // ms
static void lookRippleSpawn(uint32_t t) {
  for (LookRipple& r : g_look.ripple) {
    if (r.on && t - r.born < (uint32_t)LOOK_RIPPLE_LIFE) continue;
    const LookPos& o = g_lookPos[random(0, NUM_LEDS)];
    r.cx = o.x; r.cy = o.y; r.born = t; r.on = true;
    r.second = g_look.rippleSecond;
    g_look.rippleSecond = !g_look.rippleSecond;
    return;
  }
}
static void lookRipple(uint32_t t) {
  if (lookDue(t, g_look.rippleNextAt)) {
    lookRippleSpawn(t);
    g_look.rippleNextAt = t + (uint32_t)random(600, 1500);
  }
  const CRGB p = primary_color(), q = secondary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    CRGB out = lookScale(p, 0.04f);
    for (const LookRipple& r : g_look.ripple) {
      if (!r.on) continue;
      const float age = (float)(t - r.born);
      if (age >= LOOK_RIPPLE_LIFE) continue;
      const float dx = g_lookPos[i].x - r.cx, dy = g_lookPos[i].y - r.cy;
      const float off = (sqrtf(dx * dx + dy * dy) - LOOK_RIPPLE_SPEED * age / 1000.0f) / 0.6f;
      const float fade = 1.0f - age / LOOK_RIPPLE_LIFE;
      const float w = expf(-off * off) * fade * fade;
      out = lookAdd(out, lookScale(r.second ? q : p, w));
    }
    leds[i] = out;
  }
}

// ---- 30 segments ---------------------------------------------------------------------------------------------------------
static void lookSegments(uint32_t t) {
  const float spin = lookPhase(t, LOOK_TAU * 0.4);   // 0.4 turns a second
  const CRGB p = primary_color(), q = secondary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const float k = tanhf(3.0f * cosf(2.0f * (g_lookPos[i].a - spin)));   // four slices, P and S in turn
    leds[i] = lookDim(lookMix(q, p, 0.5f + 0.5f * k), 0.45f + 0.55f * fabsf(k));   // a dark seam between them
  }
}

// ---- 31 radar ------------------------------------------------------------------------------------------------------------
static void lookBlipPlace(LookBlip& b) {
  do b.led = (uint8_t)random(0, NUM_LEDS); while (g_lookPos[b.led].rn < 0.35f);   // out from the centre
  b.lit = 0; b.sweeps = (uint8_t)random(2, 5);
}
static void lookRadar(uint32_t t) {
  const float phi = lookPhase(t, LOOK_TAU * 0.5);   // one turn in 2 s
  const CRGB p = primary_color(), q = secondary_color();
  const bool wrapped = phi < g_look.radarLastPhi;              // the beam went past 0 this frame
  for (LookBlip& b : g_look.blip) {                             // a blip lights as the beam crosses it
    const float a = lookWrap(g_lookPos[b.led].a);
    const bool crossed = wrapped ? (a > g_look.radarLastPhi || a <= phi) : (a > g_look.radarLastPhi && a <= phi);
    if (!crossed) continue;
    if (b.lit && --b.sweeps == 0) lookBlipPlace(b);             // after a few sweeps it moves elsewhere
    else b.lit = t ? t : 1;
  }
  g_look.radarLastPhi = phi;
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const float behind = lookWrap(phi - lookWrap(g_lookPos[i].a));   // how far the beam has gone past
    float lvl = expf(-behind / 1.6f);
    if (behind < 0.25f) lvl = 1.0f;
    leds[i] = lookDim(p, 0.06f + 0.94f * lvl);
  }
  for (const LookBlip& b : g_look.blip)
    if (b.lit) leds[b.led] = lookAdd(leds[b.led], lookDim(q, expf(-(float)(t - b.lit) / 1200.0f)));
}

// ---- 32 warp (event) -----------------------------------------------------------------------------------------------------
// Stars streak outward faster and faster, the panel flashes white at the jump, and the streaks fade out. Given a length
// longer than its own, it cruises at full speed after the flash, and fades out in its last 1.6 s.
static const float LOOK_WARP_JUMP = 3600.0f, LOOK_WARP_FLASH = 300.0f, LOOK_WARP_FADE = 1600.0f;
static void lookWarp(uint32_t t, float dt) {
  const float tf = (float)t;
  const float len = g_lookLen ? (float)g_lookLen : 1e9f;
  const float fadeFrom = len - LOOK_WARP_FADE;
  float speed;                                         // rows a second
  if (tf < LOOK_WARP_JUMP) speed = 0.5f + 8.5f * powf(tf / LOOK_WARP_JUMP, 2.2f);
  else speed = 9.0f;
  float spawnRate = 3.0f + speed * 2.0f;               // streaks a second
  g_look.warpSpawn += spawnRate * dt;
  while (g_look.warpSpawn >= 1.0f) {
    g_look.warpSpawn -= 1.0f;
    for (LookStreak& s : g_look.streak)
      if (!s.on) { s.on = true; s.a = lookRand(0, LOOK_TAU); s.rho = lookRand(0.1f, 0.6f); s.k = lookRand(0.7f, 1.3f); break; }
  }
  for (LookStreak& s : g_look.streak)
    if (s.on && (s.rho += speed * s.k * dt) > 3.6f) s.on = false;
  const float trail = 0.25f + speed * 0.12f;
  const CRGB col = lookMix(primary_color(), LOOK_WHITE, 0.7f);
  float fade = 1.0f;
  if (tf >= fadeFrom) fade = lookClamp(1.0f - (tf - fadeFrom) / LOOK_WARP_FADE);
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    const LookPos& o = g_lookPos[i];
    float lvl = 0;
    for (const LookStreak& s : g_look.streak) {
      if (!s.on) continue;
      const float along = s.rho - o.r;                  // the streak's head is s.rho out; its trail runs inward
      if (along < -0.4f || along > trail) continue;
      const float lat = o.r * sinf(o.a - s.a);
      if (cosf(o.a - s.a) < 0) continue;                // the other side of the centre
      const float w = expf(-(lat * lat) / 0.35f) * (along < 0 ? 1.0f + along / 0.4f : 1.0f - along / trail);
      if (w > lvl) lvl = w;
    }
    leds[i] = lookDim(col, lvl * fade);
  }
  if (tf >= LOOK_WARP_JUMP && tf < LOOK_WARP_JUMP + LOOK_WARP_FLASH && len > LOOK_WARP_JUMP) {   // the jump
    const float f = 1.0f - (tf - LOOK_WARP_JUMP) / LOOK_WARP_FLASH;
    for (uint8_t i = 0; i < NUM_LEDS; i++) leds[i] = lookMix(leds[i], LOOK_WHITE, f);
  }
}

// ---- 33 stars ------------------------------------------------------------------------------------------------------------
static void lookStarsBegin() {
  uint8_t order[NUM_LEDS];
  lookShuffle(order, NUM_LEDS);
  for (uint8_t i = 0; i < NUM_LEDS; i++) { g_look.starW[i] = 0; g_look.starTint[i] = 0; }
  for (uint8_t n = 0; n < 20; n++) {                    // 20 of the 48 are stars
    const uint8_t i = order[n];
    g_look.starW[i] = lookRand(0.6f, 2.2f);             // radians a second
    g_look.starPhase[i] = lookRand(0, LOOK_TAU);
    const long k = random(0, 8);
    g_look.starTint[i] = k < 2 ? 1 : k == 2 ? 2 : 0;    // a quarter in the panel's colour, an eighth in its second
  }
  g_look.shootAt = (uint32_t)random(2000, 5000);
  g_look.shootRow = -1;
}
static void lookStars(uint32_t t) {
  const CRGB p = primary_color(), q = secondary_color();
  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    if (g_look.starW[i] == 0) { leds[i] = LOOK_BLACK; continue; }
    const float w = 0.5f + 0.5f * sinf(lookPhase(t, g_look.starW[i]) + g_look.starPhase[i]);
    const CRGB c = g_look.starTint[i] == 1 ? lookMix(p, LOOK_WHITE, 0.3f) : g_look.starTint[i] == 2 ? q : LOOK_WHITE;
    leds[i] = lookDim(c, 0.08f + 0.92f * powf(w, 4.0f));   // mostly faint, with short bright twinkles
  }
  // A shooting star: across one row, left to right, at 15 columns a second, every 4 to 9 s.
  if (g_look.shootRow < 0 && lookDue(t, g_look.shootAt)) {
    g_look.shootRow = (int8_t)random(1, 5);
    g_look.shootAt = t;
  }
  if (g_look.shootRow >= 0) {
    const float head = (float)(t - g_look.shootAt) * 15.0f / 1000.0f - 1.0f;   // in columns
    if (head - 3.0f > COLUMNS) {
      g_look.shootRow = -1;
      g_look.shootAt = t + (uint32_t)random(4000, 9000);
    } else {
      for (uint8_t i = 0; i < NUM_LEDS; i++) {
        if (g_lookPos[i].row != (uint8_t)g_look.shootRow) continue;
        const float behind = head - g_lookPos[i].col;
        if (behind < -0.5f || behind > 3.0f) continue;
        const float lvl = behind < 0.5f ? 1.0f - fabsf(behind) : 1.0f - (behind - 0.5f) / 2.5f;
        leds[i] = lookAdd(leds[i], lookDim(LOOK_WHITE, lvl));
      }
    }
  }
}

// ---- 34 brownout (event) -------------------------------------------------------------------------------------------------
// One 5 s cycle: normal, flicker, a sag into a dim amber with LEDs dropping out, near-dark with two stutters, a halting
// recovery, an overshoot, normal again. Longer lengths repeat the cycle.
static void lookBrownout(uint32_t t) {
  const float c = (float)(t % LOOK_BROWNOUT_MS);
  const CRGB p = primary_color();
  const CRGB amber = CRGB(255, 90, 10);
  float level = 1.0f, warm = 0.0f, gone = 0.0f, over = 0.0f;   // gone: the share of LEDs out
  bool flicker = false;
  if (c < 700) {
  } else if (c < 1700) {
    flicker = true;
  } else if (c < 2900) {
    const float k = lookSmooth(1700, 2900, c);
    level = 0.85f - 0.73f * k; warm = 0.7f * k; gone = 0.4f * k;
  } else if (c < 3500) {
    level = 0.06f; warm = 0.7f; gone = 0.4f;
    if ((c >= 3100 && c < 3150) || (c >= 3300 && c < 3340)) level = 0.4f;   // two stutters
  } else if (c < 4300) {
    const float k = lookSmooth(3500, 4300, c);
    level = 0.1f + 0.9f * k; warm = 0.7f * (1 - k); gone = 0.4f * (1 - k);
    if (c >= 3900 && c < 3980) level = 0.3f;                               // a hiccup on the way up
  } else if (c < 4450) {
    over = 1.0f - (c - 4300) / 150.0f;                                     // the overshoot
  }
  if (flicker) {
    if (lookDue(t, g_look.flickAt)) {               // a new flicker level every 50 to 90 ms, held in between
      g_look.flickAt = t + (uint32_t)random(50, 90);
      g_look.flickLevel = random(0, 3) ? lookRand(0.3f, 0.9f) : 1.0f;
      g_look.flickOff[0] = random(0, 2) ? (int8_t)random(0, NUM_LEDS) : -1;
      g_look.flickOff[1] = random(0, 3) ? -1 : (int8_t)random(0, NUM_LEDS);
    }
    level = g_look.flickLevel;
  } else {
    g_look.flickOff[0] = g_look.flickOff[1] = -1;
  }
  const uint8_t out = (uint8_t)(gone * NUM_LEDS + 0.5f);
  const CRGB base = lookMix(lookMix(p, amber, warm), LOOK_WHITE, 0.5f * over);
  for (uint8_t i = 0; i < NUM_LEDS; i++) leds[i] = lookDim(base, level);
  for (uint8_t n = 0; n < out; n++) leds[g_look.order[n]] = LOOK_BLACK;
  for (int8_t i : g_look.flickOff) if (i >= 0) leds[i] = LOOK_BLACK;
}

// ---- 35 boot (event) -----------------------------------------------------------------------------------------------------
// Dark; each LED lit in wiring order (a power-on test); a white bar swept down; red, green and blue; a blink; then the
// panel's colour fades in, and the default pattern takes over from there. Longer lengths hold that colour.
static void lookBoot(uint32_t t) {
  const CRGB p = primary_color();
  const CRGB dimWhite = CRGB(60, 60, 60);
  if (t < 300) {
    fill_solid(leds, NUM_LEDS, LOOK_BLACK);
  } else if (t < 300 + NUM_LEDS * 30) {                   // the pixel test: 30 ms each, a flash that settles
    const uint32_t k = t - 300;
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
      const uint32_t on = (uint32_t)i * 30;
      if (k < on) leds[i] = LOOK_BLACK;
      else leds[i] = lookMix(LOOK_WHITE, dimWhite, (float)(k - on) / 90.0f);
    }
  } else if (t < 2340) {                                  // a white bar down the panel in 600 ms
    const float bar = (float)(t - 1740) / 600.0f * (LEDS_PER_COLUMN + 1) - 1.0f;
    for (uint8_t i = 0; i < NUM_LEDS; i++) {
      const float d = fabsf(g_lookPos[i].row - bar);
      leds[i] = d < 1.0f ? lookMix(LOOK_WHITE, dimWhite, d) : dimWhite;
    }
  } else if (t < 2790) {                                  // red, green, blue: 150 ms each
    const uint32_t k = (t - 2340) / 150;
    fill_solid(leds, NUM_LEDS, k == 0 ? CRGB(255, 0, 0) : k == 1 ? CRGB(0, 255, 0) : CRGB(0, 0, 255));
  } else if (t < 3090) {
    fill_solid(leds, NUM_LEDS, LOOK_BLACK);
  } else {                                                // the panel's colour, in over 800 ms
    fill_solid(leds, NUM_LEDS, lookDim(p, (float)(t - 3090) / 800.0f));
  }
}

// ---- the mode entry point ------------------------------------------------------------------------------------------------
static void lookBegin(int mode) {
  lookGeometry();
  const uint32_t now = millis();
  g_lookStart = now;
  g_lookLast = now;
  memset((void*)&g_look, 0, sizeof g_look);   // plain data throughout (CRGB is three bytes): all zero is a clean start
  g_lookLen = 0;
  if (lookIsEvent(mode)) {
    if (!timingReceived) g_lookLen = lookNaturalMs(mode);
    else if (commandTiming > 0 && commandTiming < 256) g_lookLen = commandTiming * 1000UL;
    else if (commandTiming <= 0) g_lookLen = lookNaturalMs(mode);   // nonsense: the look's own length
    // 256 (or more): for ever, as set_global_timeout has it
  } else if (timingReceived) {
    set_global_timeout(commandTiming);
  }
  switch (mode) {
    case LOOK_FIRE:
      for (uint8_t n = 0; n < 30; n++) lookFireStep();   // start already burning
      break;
    case LOOK_RAIN:
      for (LookDrop& d : g_look.drop) lookRainDrop(d, true);
      break;
    case LOOK_RADAR:
      for (LookBlip& b : g_look.blip) lookBlipPlace(b);
      break;
    case LOOK_STARS:
      lookStarsBegin();
      break;
    case LOOK_BROWNOUT:
      lookShuffle(g_look.order, NUM_LEDS);
      g_look.flickOff[0] = g_look.flickOff[1] = -1;
      break;
    default:
      break;
  }
}

static void lookEnd() {
  globalPatternLoops = 0;
  lastPSIeventCode = defaultPattern;
  patternRunning = false;
}

// From runPattern(), once a frame (every 25 ms or so) while mode is one of the looks.
static void psiLook(int mode) {
  if (firstTime) {
    firstTime = false;
    patternRunning = true;
    lookBegin(mode);
  }
  const uint32_t now = millis();
  const uint32_t t = now - g_lookStart;
  float dt = (now - g_lookLast) / 1000.0f;
  if (dt > 0.1f) dt = 0.1f;                    // a stalled loop moves things on by 100 ms at most
  g_lookLast = now;
  switch (mode) {
    case LOOK_PLASMA:    lookPlasma(t); break;
    case LOOK_FIRE:      lookFire(t); break;
    case LOOK_HEARTBEAT: lookHeartbeat(t); break;
    case LOOK_BREATHE:   lookBreathe(t); break;
    case LOOK_RAIN:      lookRain(t, dt); break;
    case LOOK_GLITCH:    lookGlitch(t); break;
    case LOOK_RIPPLE:    lookRipple(t); break;
    case LOOK_SEGMENTS:  lookSegments(t); break;
    case LOOK_RADAR:     lookRadar(t); break;
    case LOOK_WARP:      lookWarp(t, dt); break;
    case LOOK_STARS:     lookStars(t); break;
    case LOOK_BROWNOUT:  lookBrownout(t); break;
    case LOOK_BOOT:      lookBoot(t); break;
    default:             return;
  }
  FastLED.show(brightness());
  if (lookIsEvent(mode)) {
    if (g_lookLen && t >= g_lookLen) lookEnd();
  } else if (timingReceived) {
    globalTimerDonedoRestoreDefault();
  }
}

#endif  // PSI_MESH
