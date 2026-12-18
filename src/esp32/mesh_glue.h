// The ESP32 under src/mesh/: the radio (Greg Hulette's WCB_Client), the saved settings, a restart, and the USB port as
// the setup console. main.cpp calls meshBegin() at the end of setup() and meshTick() every pass of loop(). New firmware
// comes in here too (mesh/update_core.h), and goes to update_flash.h.
//
// Two tasks: WCB_Client calls the command callback and the raw-packet callback on the Wi-Fi task, where a line or a
// packet may only be queued. Everything else here is the loop task, the channel callback too (it comes from update()),
// so it may write the flash.
//
// Included by src/main.cpp after mesh/psi_node.h, in the ESP32 build only.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <WCB_Client.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "node_store.h"
#include "update_flash.h"

#ifndef WDP_FW                 // scripts/wdp_fw.py defines it: the commit
#define WDP_FW "unknown"
#endif

static WCB_Client* g_wcb = nullptr;    // null while the mesh is off

static void meshOnCommand(uint8_t sender, const char* line) { meshPush(sender, line); }   // Wi-Fi task: nothing else
static bool meshSendText(uint8_t target, const char* text) { return g_wcb->send(target, text); }

// The mesh moves to another channel: the next start begins there. False: the library switches the radio itself.
static bool meshOnChannelMove(uint8_t channel) {
  if (nodecfg::validChannel(channel)) {
    g_running.channel = channel;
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

// ---- updates ---------------------------------------------------------------------------------------------------------
static UpdateReceiver g_update;
// Another program's packets on the mesh, as they came: any length, from any board with this mesh's MAC. Wi-Fi task.
static void meshOnRaw(const uint8_t*, const uint8_t* data, int len) { g_update.push(data, len); }
// One that is lost, or that the radio has no room for, is made good by the next packet's answer.
static void updateAnswer(uint8_t relay, const OtaCtrl& a) { g_wcb->sendRawPacket(relay, (const uint8_t*)&a, sizeof a); }
static const char* updateBlocked() {
  return boardOnTrial() ? PSI_ON_TRIAL : contractShowArmed() ? "a show is armed: send M:v=idle first" : nullptr;
}
static void updateRefused(const char* why) { Serial.printf("update: refused, %s\n", why); }
static void updatePause(uint32_t ms) { delay(ms); }
static void updateRestart() {
  Serial.println("update: complete, restarting");
  delay(150);                                           // the last answer is still on its way out
  ESP.restart();
}
// True while new firmware comes in: the panel is dark, and loop() draws nothing and runs no command.
inline bool meshUpdating() { return g_update.active(); }

static bool g_meshHeard = false;

// Transmit watchdog (WCB_Client): a radio can wedge so that it says every frame went out and sends none. The library
// asks the mesh every 30 s whether it still hears this node and restarts ESP-NOW by itself when three asks go
// unanswered. Level 2 means that restart did not help: the node restarts at its next pass outside an update.
static volatile uint8_t g_txStall = 0;
static void meshOnTxStall(uint8_t level, uint32_t stalledMs) {   // loop task, from update()
  g_txStall = level;
  Serial.printf("mesh: transmit watchdog level %u, %lu ms unheard\n", (unsigned)level, (unsigned long)stalledMs);
}

// `c` holds the loaded settings (nodeStoreLoad) and must live as long as the firmware.
inline void meshBegin(nodecfg::NodeConfig& c) {
  const esp_partition_t* slot = esp_ota_get_running_partition();
  const PsiHooks hooks = {nodeStoreSave, boardRestart, boardOnTrial, WDP_FW, slot ? slot->label : "?"};
  psiNodeInit(c, hooks);
  g_meshHeard = false;
  g_linesFrom = 0;
  trialBegin();
#ifdef PSI_ROLLBACK_TEST
  // Bench only, [env:PSIPro-qtpys3-rollbacktest]: never on the mesh, so after an update it has to go back by itself.
  Serial.println("mesh: ROLLBACK TEST IMAGE, never started");
  return;
#endif
  if (const char* blocker = psiMeshBlocker(c)) {
    Serial.printf("mesh: off, it needs %s\n", blocker);
    return;
  }
  g_wcb = new WCB_Client(c.oct2, c.oct3, c.password, c.floorQ, c.id, meshOnCommand);
  char tags[49];                                        // as many as the library keeps
  psiTags(tags, sizeof tags);
  g_wcb->setIdentity(c.alias, WDP_FW, PSI_BOARD, tags);
  g_wcb->setMeshChannel(c.channel);
  g_wcb->setChecksum(c.checksum);
  g_wcb->onChannelMove(meshOnChannelMove);
  const FlashHooks flash = {flashSlotSize, flashBegin, flashWrite, flashFinish, flashAbort,
                            updateAnswer, updateBlocked, updateRefused, updatePause, updateRestart};
  g_update.init(c.password, c.id, flash);               // before begin(): packets may come from then on
  g_wcb->onRawPacket(meshOnRaw);
  g_wcb->setTxWatchdog(true);
  g_wcb->onTxStall(meshOnTxStall);
  // No modem sleep: a sleeping radio misses ESP-NOW frames. The core sets it again when the station has started, on its
  // own task and maybe only after begin(), to what it was told here.
  WiFi.setSleep(WIFI_PS_NONE);
  if (!g_wcb->begin()) return;                          // the library has printed why, and "mesh" says not started
  esp_wifi_set_ps(WIFI_PS_NONE);
  meshSend = meshSendText;
}

// The USB port keeps 64 bytes for the computer and, with no timeout, drops the rest: most of what "mesh" prints. A line
// that came in means somebody is reading, so the answer may wait a little for room. A port that closes ends the wait.
// One line a pass, and no more than had come when the pass began: a computer that types and does not read, or types
// without an end, cannot hold the loop.
inline void consoleTick() {
  int n = Serial.available();
  if (n <= 0) return;
  Serial.setTxTimeoutMs(20);
  while (n-- > 0) {
    const char ch = (char)Serial.read();
    psiConsoleChar(ch);
    if (ch == '\r' || ch == '\n') break;
  }
  Serial.setTxTimeoutMs(0);
}

// True from the first time any other node of this mesh was heard: a line from it was taken from the queue
// (mesh_lines.h), or the library has it as online. That needs a heartbeat or a start-up announcement with this mesh's
// password, and a node the library keeps watch on: a number up to "mesh q", or one it has learned. A controller at 20 is
// neither, so only its lines count (enableSpecialPeer() would add it, but then a mesh without a controller has a member
// missing for ever, and the library may leave the channel to look for it). The packets of an update never count.
inline bool meshHeardPeer() {
  if (!g_wcb || g_meshHeard) return g_meshHeard;
  const uint8_t me = g_running.id;                      // "mesh id" changes the next start
  g_meshHeard = meshLineFromOther(me);
  for (uint8_t n = 1; n <= 20 && !g_meshHeard; n++) g_meshHeard = n != me && g_wcb->isOnline(n);
  return g_meshHeard;
}

// Every pass of loop(), outside the frame gate: heartbeats, retries, adverts and channel moves happen in update().
inline void meshTick() {
  if (g_wcb) g_wcb->update();
  if (g_txStall >= 2 && !meshUpdating()) {
    Serial.println("mesh: the radio still sends nothing after an ESP-NOW restart: restarting");
    boardRestart();
  }
  const bool was = meshUpdating();
  g_update.tick(millis());
  if (meshUpdating() != was) {
    Serial.println(was ? "update: over" : "update: started");
    // One black frame, and after an update that came to nothing the frame that was up: leds[] still has it, and not
    // every mode draws again by itself.
    FastLED.show(was ? brightness() : 0);
  }
  trialTick(meshHeardPeer());
  if (!meshUpdating()) consoleTick();                   // a typed line waits as the queued ones do
}
