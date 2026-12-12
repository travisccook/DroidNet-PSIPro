// Host check of the board on the mesh (src/esp32/mesh_glue.h): the firmware (src/main.cpp verbatim, -DPSI_MESH) behind
// the WCB_Client mock and stand-ins for the chip (mesh_mocks). It shows the calls the adapter makes, not a radio.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "native_mocks/Arduino.h"
#include "Preferences.h"       // mesh_mocks
#include <stdio.h>
#include <string.h>
#include <string>

struct FakeChip { int restarts = 0; void restart() { restarts++; } };
static FakeChip ESP;

#include "../../src/main.cpp"  // the firmware, verbatim
#include "../../src/esp32/mesh_glue.h"

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static std::string said() { std::string s(Serial.txLog, (size_t)Serial.txLen); Serial.txLen = 0; Serial.txLog[0] = 0; return s; }
static std::string typed(const char* line) {            // a line typed on the USB port, then one pass
  said();
  Serial.rxHead = Serial.rxTail = 0;
  Serial.feed(line);
  meshTick();
  return said();
}

static void test_mesh() {
  g_prefs_reset();
  setup();
  CHECK(Serial.txTimeoutMs == 0);                       // output nobody reads is dropped, not waited for

  // Out of the box: no radio, it says what is missing, and the console works.
  static nodecfg::NodeConfig cfg;
  nodeStoreLoad(cfg);
  meshBegin(cfg);
  CHECK(has(said(), "mesh: off, it needs a password"));
  CHECK(g_wcb == nullptr && meshSend == nullptr && !meshHeardPeer());
  CHECK(has(typed("mesh pw test-only\r\n"), "OK saved"));
  CHECK(Serial.txTimeoutSeen > 0 && Serial.txTimeoutMs == 0);
  typed("mesh id 5\n"); typed("mesh oct 1A 2B\n"); typed("mesh q 4\n"); typed("mesh ch 6\n"); typed("mesh crc off\n");
  CHECK(has(typed("mesh\n"), "slot=app1") && g_wcb == nullptr);
  CHECK(typed("mesh restart\n") == "restarting\n" && ESP.restarts == 1 && Serial.flushes == 1);

  // A radio that does not start: no mesh, and the board runs on.
  WCB_Client::nextBeginOk = false;
  meshBegin(cfg);
  CHECK(g_wcb && !g_wcb->started && meshSend == nullptr);
  CHECK(has(typed("mesh\n"), "mesh: not started") && !meshHeardPeer());
  WCB_Client::nextBeginOk = true;
  delete g_wcb;

  // The next start: what was saved is what the library gets, all of it before begin().
  nodecfg::NodeConfig again;
  nodeStoreLoad(again);
  cfg = again;
  meshBegin(cfg);
  CHECK(g_wcb && g_wcb->started && meshSend);
  if (!g_wcb) return;
  CHECK(g_wcb->oct2 == 0x1A && g_wcb->oct3 == 0x2B && g_wcb->quantity == 4 && g_wcb->deviceId == 5);
  CHECK(g_wcb->password == "test-only" && g_wcb->channel == 6 && !g_wcb->checksum);
  CHECK(g_wcb->type == "PSIFront" && g_wcb->fw == "abcdef0" && g_wcb->hwRev == "qtpys3");
  CHECK(g_wcb->caps == "droidnet.contract contract.1.4 psi.front");
  CHECK(has(typed("mesh\n"), "mesh: up"));

  // A line from the mesh is queued by the callback and nothing else; its answer goes back by the library.
  const unsigned updates = g_wcb->updates;
  g_wcb->deliver(3, "#PSI");
  CHECK(g_wcb->sent.empty());
  meshTick();
  CHECK(g_wcb->updates == updates + 1 && g_wcb->sent.empty());
  meshLinesTick();
  CHECK(g_wcb->sent.size() == 1 && g_wcb->sent[0].target == 3 && has(g_wcb->sent[0].text, "ver=abcdef0 board=qtpys3 slot=app1"));

  // The mesh moves to another channel: saved, and the library is left to switch the radio.
  CHECK(g_wcb->channelMoveCb && g_wcb->channelMoveCb(9) == false);
  nodeStoreLoad(again);
  CHECK(again.channel == 9 && cfg.channel == 9 && again.id == 5);
  g_prefs_full = true;
  CHECK(g_wcb->channelMoveCb(3) == false && cfg.channel == 9);
  g_prefs_full = false;

  // Another node: not this board's own number, 20 counts, and once heard stays heard.
  CHECK(!meshHeardPeer());
  g_wcb->online[5 - 1] = true;
  CHECK(!meshHeardPeer());
  typed("mesh id 7\n");                                 // saved for the next start: this one still runs as 5
  CHECK(!meshHeardPeer());
  g_wcb->online[20 - 1] = true;
  CHECK(meshHeardPeer());
  g_wcb->online[20 - 1] = false;
  CHECK(meshHeardPeer());
}

int main() {
  test_mesh();
  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
