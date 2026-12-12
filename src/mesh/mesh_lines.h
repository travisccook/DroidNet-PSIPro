// Commands from the WCB mesh, and the replies to them (the ESP32 build, PSI_MESH). It takes the place of the Pro Micro
// build's serial intake and of its writes to the wired WCB.
//
//   in:  meshPush() copies a line into a queue, on the Wi-Fi task. meshLinesTick() takes one line off it a pass of
//        loop(), offers it to psi_node.h (the #PS commands), and else psiRunLine() runs it: buildCommand(), then
//        parseContract() or parseCommand(), as every build does.
//   out: psiReply() sends a text to one WCB through meshSend, or prints it when the USB console (sender 0) asked.
//
// No ESP32 includes and no WCB_Client here, so the host tests run this file as it is. The spinlock below is the one
// exception: the push and the pop may be on two cores.
// Included by src/main.cpp before contract/ContractPSI.h, whose Q reply goes through psiReply().
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include "line_queue.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <freertos/FreeRTOS.h>
struct MeshLock {
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  void lock()   { portENTER_CRITICAL(&mux); }
  void unlock() { portEXIT_CRITICAL(&mux); }
};
#else
typedef NoLock MeshLock;
#endif

// A whole show sent in one burst fits: M:v=show, 32 sections, V, Q and C.
static const uint8_t MESH_QUEUE_LINES = 48;
static LineQueue<MeshLock, MESH_QUEUE_LINES, CMD_MAX_LENGTH> meshQueue;

static uint16_t meshRepliesLost = 0;   // replies meshSend refused: the "mesh" console command shows the count

// Sends one text to one WCB. Null until the mesh is up: a reply then goes nowhere.
extern bool (*meshSend)(uint8_t target, const char* text);
bool (*meshSend)(uint8_t target, const char* text) = nullptr;

// Safe on the Wi-Fi task. False: the queue was full (counted in meshQueue.dropped()), or the line was empty.
inline bool meshPush(uint8_t sender, const char* line) { return meshQueue.push(sender, line); }

static uint8_t g_lineSender = 0;
// Who sent the line that is running, or ran last: a WCB's number, or 0 for the USB console.
inline uint8_t psiLineSender() { return g_lineSender; }

#ifndef PSI_NO_CONTRACT
inline void parseContract(const char* cmd);   // contract/ContractPSI.h, included after this file
inline void contractReplyTick();
#endif
inline bool psiNodeMeshLine(uint8_t sender, const char* line);   // psi_node.h, included after that

// Runs one command line, on the loop task. `line` has no line end; a longer one than buildCommand() holds is cut there.
inline void psiRunLine(uint8_t sender, const char* line) {
#ifndef PSI_NO_CONTRACT
  contractReplyTick();   // one Q reply can be owed at a time: it goes out before this line can replace it
#endif
  g_lineSender = sender;
  while (*line) buildCommand(*line++, cmdString);
  buildCommand('\r', cmdString);
#ifndef PSI_NO_CONTRACT
  if (cmdString[0] == '!') { parseContract(cmdString); return; }
#endif
  parseCommand(cmdString);
}

// Every pass of loop(): at most one line, so a burst never holds up a frame.
inline void meshLinesTick() {
  char line[CMD_MAX_LENGTH];
  uint8_t sender;
  if (meshQueue.pop(line, &sender) && !psiNodeMeshLine(sender, line)) psiRunLine(sender, line);
}

// `target` is a WCB's number, or 0 for the USB console. Never a broadcast.
inline void psiReply(uint8_t target, const char* text) {
  if (target == 0) Serial.println(text);
  else if (meshSend && !meshSend(target, text) && meshRepliesLost < 65535) meshRepliesLost++;
}
