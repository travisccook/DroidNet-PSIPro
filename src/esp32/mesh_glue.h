// The ESP32 under src/mesh/: the radio (Greg Hulette's WCB_Client), the saved settings, a restart, and the USB port as
// the setup console. main.cpp calls meshBegin() at the end of setup() and meshTick() every pass of loop().
//
// Two tasks: WCB_Client calls the command callback on the Wi-Fi task, where a line may only be queued. Everything else
// here is the loop task, the channel callback too (it comes from update()), so it may write the flash.
//
// Included by src/main.cpp after mesh/psi_node.h, in the ESP32 build only.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <WCB_Client.h>
#include <esp_ota_ops.h>
#include "node_store.h"

#ifndef WDP_FW                 // scripts/wdp_fw.py defines it: the commit
#define WDP_FW "unknown"
#endif

static WCB_Client* g_wcb = nullptr;    // null while the mesh is off
static uint8_t g_wcbId = 0;            // the number this start runs as: "mesh id" changes the next one

static void meshOnCommand(uint8_t sender, const char* line) { meshPush(sender, line); }   // Wi-Fi task: nothing else
static bool meshSendText(uint8_t target, const char* text) { return g_wcb->send(target, text); }

// The mesh moves to another channel: the next start begins there. False: the library switches the radio itself.
static bool meshOnChannelMove(uint8_t channel) {
  if (nodecfg::validChannel(channel)) {
    nodecfg::NodeConfig next = *g_node;
    next.channel = channel;
    psiNodeSave(next);
  }
  return false;
}

// The wait lets the USB port send what was printed last. It is the whole wait, computer or not.
static void boardRestart() {
  Serial.flush();
  delay(100);
  ESP.restart();
}
static bool boardOnTrial() { return false; }            // no updates over the mesh yet: no image is on trial

// `c` holds the loaded settings (nodeStoreLoad) and must live as long as the firmware.
inline void meshBegin(nodecfg::NodeConfig& c) {
  const esp_partition_t* slot = esp_ota_get_running_partition();
  const PsiHooks hooks = {nodeStoreSave, boardRestart, boardOnTrial, WDP_FW, slot ? slot->label : "?"};
  psiNodeInit(c, hooks);
  if (const char* blocker = psiMeshBlocker(c)) {
    Serial.printf("mesh: off, it needs %s\n", blocker);
    return;
  }
  g_wcbId = c.id;
  g_wcb = new WCB_Client(c.oct2, c.oct3, c.password, c.floorQ, c.id, meshOnCommand);
  char tags[49];                                        // as many as the library keeps
  psiTags(tags, sizeof tags);
  g_wcb->setIdentity(c.alias, WDP_FW, PSI_BOARD, tags);
  g_wcb->setMeshChannel(c.channel);
  g_wcb->setChecksum(c.checksum);
  g_wcb->onChannelMove(meshOnChannelMove);
  if (g_wcb->begin()) meshSend = meshSendText;          // else the library has printed why, and "mesh" says not started
}

// The USB port keeps 64 bytes for the computer and, with no timeout, drops the rest: most of what "mesh" prints. A line
// that came in means somebody is reading, so the answer may wait a little for room. A port that closes ends the wait.
inline void consoleTick() {
  if (Serial.available() <= 0) return;
  Serial.setTxTimeoutMs(20);
  while (Serial.available() > 0) psiConsoleChar((char)Serial.read());
  Serial.setTxTimeoutMs(0);
}

// Every pass of loop(), outside the frame gate: heartbeats, retries, adverts and channel moves happen in update().
inline void meshTick() {
  if (g_wcb) g_wcb->update();
  consoleTick();
}

// True from the first time any other node of this mesh was heard. The library takes a node as online only from a frame
// with this mesh's password.
inline bool meshHeardPeer() {
  static bool heard = false;
  for (uint8_t n = 1; n <= 20 && g_wcb && !heard; n++) heard = n != g_wcbId && g_wcb->isOnline(n);
  return heard;
}
