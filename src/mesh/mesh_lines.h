// Commands from the WCB mesh, and the replies to them (the ESP32 build, PSI_MESH). It takes the place of the Pro Micro
// build's serial intake and of its writes to the wired WCB.
//
//   in:  meshPush() copies a line into a queue, on the Wi-Fi task. meshLinesTick() takes one line off it a pass of
//        loop(), offers it to psi_node.h (the #PS commands), and else psiRunLine() runs it: buildCommand(), then
//        parseContract() or parseCommand(), as every build does.
//   out: psiReply() sends a text to one WCB through meshSend, or prints it when the USB console (sender 0) asked.
//   trace: what the parser did with each line (PSI_OUTCOME in main.cpp) is counted, and while the trace is on (#PSL1,
//        "trace on"; never saved, off after 30 minutes) answered to its sender: "#PS:ACK <line> <outcome> q=<ms>".
//
// No ESP32 includes and no WCB_Client here, so the host tests run this file as it is. The spinlock is the one exception
// (mesh_lock.h): the push and the pop may be on two cores.
// Included by src/main.cpp before contract/ContractPSI.h, whose Q reply goes through psiReply().
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include "line_queue.h"
#include "mesh_lock.h"

// A whole show sent in one burst fits: M:v=show, 32 sections, V, Q and C.
static const uint8_t MESH_QUEUE_LINES = 48;
static LineQueue<MeshLock, MESH_QUEUE_LINES, CMD_MAX_LENGTH> meshQueue;

static uint16_t meshRepliesLost = 0;   // replies meshSend refused: the "mesh" console command shows the count

// Sends one text to one WCB. Null until the mesh is up: a reply then goes nowhere.
extern bool (*meshSend)(uint8_t target, const char* text);
bool (*meshSend)(uint8_t target, const char* text) = nullptr;

// Safe on the Wi-Fi task. False: the queue was full (counted in meshQueue.dropped()), or the line was empty.
inline bool meshPush(uint8_t sender, const char* line) { return meshQueue.push(sender, line, (uint32_t)millis()); }

// ---- what the parser did with a line, and the trace ---------------------------------------------------------------
// Set by PSI_OUTCOME() in main.cpp's parser while a line runs.
enum PsiOutcome : uint8_t { PSI_OUT_NONE, PSI_OUT_RAN, PSI_OUT_OTHER, PSI_OUT_HELD, PSI_OUT_NOMODE, PSI_OUT_BAD,
                            PSI_OUT_CONTRACT };
static PsiOutcome g_psiOutcome = PSI_OUT_NONE;
inline const char* psiOutcomeName(PsiOutcome o) {
  switch (o) {
    case PSI_OUT_RAN:      return "ran";        // run, or a setting taken
    case PSI_OUT_OTHER:    return "other";      // a T for the other PSI
    case PSI_OUT_HELD:     return "held";       // a D the contract layer kept off its show
    case PSI_OUT_NOMODE:   return "no-mode";    // a T for a mode this build does not have
    case PSI_OUT_BAD:      return "bad";        // the parser refused it
    case PSI_OUT_CONTRACT: return "contract";   // a '!' line: the contract layer's, which answers for itself
    default:               return "none";
  }
}
// Since the start, or since the trace was last turned on.
struct PsiCounts { uint32_t rx, ran, other, held, nomode, bad, contract; };
static PsiCounts g_psiCounts = {};

static const uint32_t PSI_TRACE_MS = 30UL * 60UL * 1000UL;
static bool g_psiTrace = false;
static uint32_t g_psiTraceSince = 0;
// On, and not yet 30 minutes old: it goes off by itself, when it is next looked at.
inline bool psiTraceOn() {
  if (g_psiTrace && (uint32_t)millis() - g_psiTraceSince >= PSI_TRACE_MS) g_psiTrace = false;
  return g_psiTrace;
}
inline void psiTraceSet(bool on) {
  g_psiTrace = on;
  g_psiTraceSince = (uint32_t)millis();
  if (on) g_psiCounts = PsiCounts{};
}
// Whole minutes left, rounded up.
inline unsigned psiTraceMinutesLeft() {
  if (!psiTraceOn()) return 0;
  const uint32_t left = PSI_TRACE_MS - ((uint32_t)millis() - g_psiTraceSince);
  return (unsigned)((left + 59999UL) / 60000UL);
}

static uint8_t g_lineSender = 0;
// Who sent the line that is running, or ran last: a WCB's number, or 0 for the USB console.
inline uint8_t psiLineSender() { return g_lineSender; }

#ifndef PSI_NO_CONTRACT
inline void parseContract(const char* cmd);   // contract/ContractPSI.h, included after this file
inline void contractReplyTick();
#endif
inline bool psiNodeMeshLine(uint8_t sender, const char* line);   // psi_node.h, included after that

inline void psiReply(uint8_t target, const char* text);

// Runs one command line, on the loop task. `line` has no line end; a longer one than buildCommand() holds is cut there.
inline void psiRunLine(uint8_t sender, const char* line) {
#ifndef PSI_NO_CONTRACT
  contractReplyTick();   // one Q reply can be owed at a time: it goes out before this line can replace it
#endif
  g_lineSender = sender;
  g_psiOutcome = PSI_OUT_NONE;
  while (*line) buildCommand(*line++, cmdString);
  buildCommand('\r', cmdString);
#ifndef PSI_NO_CONTRACT
  if (cmdString[0] == '!') { g_psiOutcome = PSI_OUT_CONTRACT; parseContract(cmdString); return; }
#endif
  parseCommand(cmdString);
}

// Runs a line, counts what came of it, and with the trace on answers the sender. `arrived`: millis() at its arrival.
inline void psiTakeLine(uint8_t sender, const char* line, uint32_t arrived) {
  psiRunLine(sender, line);
  PsiCounts& c = g_psiCounts;
  c.rx++;
  switch (g_psiOutcome) {
    case PSI_OUT_RAN:      c.ran++; break;
    case PSI_OUT_OTHER:    c.other++; break;
    case PSI_OUT_HELD:     c.held++; break;
    case PSI_OUT_NOMODE:   c.nomode++; break;
    case PSI_OUT_CONTRACT: c.contract++; break;
    default:               c.bad++; break;
  }
  if (!psiTraceOn()) return;
  // The command up to its first space (what follows one is never a command, and may be anything typed), 40 characters
  // at most, and nothing in it the WCB would read as a route or a line end.
  char cmd[41];
  size_t n = 0;
  while (n < sizeof cmd - 1 && line[n] && line[n] != ' ') {
    const char ch = line[n];
    cmd[n++] = (ch < 0x21 || ch > 0x7E || ch == ';') ? '?' : ch;
  }
  cmd[n] = '\0';
  char out[96];
  snprintf(out, sizeof out, ";S0#PS:ACK %s %s q=%lu", cmd, psiOutcomeName(g_psiOutcome),
           (unsigned long)((uint32_t)millis() - arrived));
  psiReply(sender, sender == 0 ? out + 3 : out);   // the console gets it without the WCB's route
}

// Whose lines were taken from the queue: bit n for number n, 1-20. Loop task only. WCB_Client hands a line over only
// with this mesh's password and from a MAC of this mesh, so one is proof of another board, as a heartbeat is (the trial
// of a new image, src/esp32/mesh_glue.h). It does not check a sender outside 1-20. A line typed on USB never comes here.
static uint32_t g_linesFrom = 0;
// True when one came from another number than `me` (1-19).
inline bool meshLineFromOther(uint8_t me) { return (g_linesFrom & ~(1UL << me)) != 0; }

// Every pass of loop(): at most one line, so a burst never holds up a frame.
inline void meshLinesTick() {
  char line[CMD_MAX_LENGTH];
  uint8_t sender;
  uint32_t arrived;
  if (!meshQueue.pop(line, &sender, &arrived)) return;
  if (sender >= 1 && sender <= 20) g_linesFrom |= 1UL << sender;
  if (!psiNodeMeshLine(sender, line)) psiTakeLine(sender, line, arrived);
}

// `target` is a WCB's number, or 0 for the USB console. Never a broadcast.
inline void psiReply(uint8_t target, const char* text) {
  if (target == 0) Serial.println(text);
  else if (meshSend && !meshSend(target, text) && meshRepliesLost < 65535) meshRepliesLost++;
}
