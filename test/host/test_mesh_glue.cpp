// Host check of the board on the mesh (src/esp32/mesh_glue.h, update_flash.h): the whole firmware as the chip runs it
// (src/main.cpp verbatim, -DPSI_MESH, ARDUINO_ARCH_ESP32) behind the WCB_Client mock and stand-ins for the chip
// (mesh_mocks). It shows the calls the adapters make and when, not a radio and not a flash.
// With -DPSI_ROLLBACK_TEST: the bench image that must go back to the last one by itself.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#define ARDUINO_ARCH_ESP32 1
#include "native_mocks/Arduino.h"
#include "Preferences.h"       // mesh_mocks
#include <stdio.h>
#include <string.h>
#include <string>

struct FakeChip { int restarts = 0; uint32_t atMs = 0; void restart() { restarts++; atMs = g_mock_millis; } };
static FakeChip ESP;

#include "../../src/main.cpp"  // the firmware, verbatim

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
  nodecfg::NodeConfig& cfg = nodeConfig;
  CHECK(has(said(), "mesh: off, it needs a password"));
  CHECK(g_wcb == nullptr && meshSend == nullptr && !meshHeardPeer());
  CHECK(has(typed("mesh pw test-only\r\n"), "OK saved"));
  CHECK(Serial.txTimeoutSeen > 0 && Serial.txTimeoutMs == 0);
  typed("mesh id 5\n"); typed("mesh oct 1A 2B\n"); typed("mesh q 6\n"); typed("mesh ch 6\n"); typed("mesh crc off\n");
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
  CHECK(g_wcb->oct2 == 0x1A && g_wcb->oct3 == 0x2B && g_wcb->quantity == 6 && g_wcb->deviceId == 5);
  CHECK(g_wcb->password == "test-only" && g_wcb->channel == 6 && !g_wcb->checksum);
  CHECK(g_wcb->type == "PSIFront" && g_wcb->fw == "abcdef0" && g_wcb->hwRev == "qtpys3");
  CHECK(g_wcb->rawCb != nullptr);
  CHECK(g_wcb->caps == "droidnet.contract contract.1.4 psi.front");
  CHECK(has(typed("mesh\n"), "mesh: up"));

  // The transmit watchdog is on. Its first level (the library restarted ESP-NOW itself) and a recovery leave the board
  // running; the second (that did not help) restarts it.
  CHECK(g_wcb->txWatchdog && g_wcb->txStallCb != nullptr);
  {
    const int before = ESP.restarts;
    g_wcb->txStall(1, 90000); meshTick();
    g_wcb->txStall(0, 95000); meshTick();
    CHECK(ESP.restarts == before);
    g_wcb->txStall(2, 180000); meshTick();
    CHECK(ESP.restarts == before + 1);
    g_txStall = 0;                                      // the chip would have restarted; carry on as one that did not
    said();
  }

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
  // The board is on 9 already, so this is not a change that waits for a restart.
  g_wcb->deliver(3, "#PSZQ");
  meshLinesTick();
  CHECK(has(g_wcb->sent.back().text, " ch=9 ") && !has(g_wcb->sent.back().text, "waiting"));
  g_prefs_full = true;
  CHECK(g_wcb->channelMoveCb(3) == false && cfg.channel == 9);
  g_prefs_full = false;

  // Modem sleep stays off, also when the core sets the radio up only after begin() has returned.
  CHECK(g_wifi_ps == WIFI_PS_NONE);
  mockStationStarted();
  CHECK(g_wifi_ps == WIFI_PS_NONE);

  // Another node by its heartbeat: not this board's own number, and not one the library keeps no watch on (20, the
  // controller, is one as long as the special peer is off). Once heard stays heard. After a new start: the line above
  // has counted already.
  CHECK(meshHeardPeer());
  delete g_wcb;
  meshBegin(cfg);
  CHECK(!meshHeardPeer());
  g_wcb->heartbeat(5);
  CHECK(!meshHeardPeer());
  typed("mesh id 4\n");                                 // saved for the next start: this one still runs as 5
  CHECK(!meshHeardPeer());
  CHECK(has(typed("mesh\n"), "WAITING for mesh restart. Until then it runs as id=5 name=PSIFront"));
  g_wcb->heartbeat(20); g_wcb->heartbeat(9);
  CHECK(!meshHeardPeer());
  g_wcb->learned[9 - 1] = true;
  g_wcb->heartbeat(9);
  CHECK(meshHeardPeer());
  g_wcb->online[9 - 1] = false;
  CHECK(meshHeardPeer());

  // One typed line a pass, however much is waiting, and no more bytes than had come when the pass began.
  said();
  Serial.rxHead = Serial.rxTail = 0;
  Serial.feed("mesh what\nmesh what\n");
  meshTick();
  const std::string one = said();
  CHECK(one == "ERROR mesh [show|pw|oct|ch|q|crc|id|name|off|restart]\n");
  meshTick();
  CHECK(said() == one);
  meshTick();
  CHECK(said().empty());
}

// ---- updates and the trial ------------------------------------------------------------------------------------------
static uint8_t g_panel = 0;                             // the brightest channel on the LEDs now
static unsigned g_frames = 0;
static void onFrame(const CRGB* l, int n, uint8_t scale) {
  g_frames++;
  g_panel = 0;
  for (int i = 0; i < n * 3; i++) {
    const uint8_t v = (uint8_t)((((const uint8_t*)l)[i] * (scale + 1)) >> 8);
    if (v > g_panel) g_panel = v;
  }
}
static void passes(int n) { while (n-- > 0) { g_mock_millis++; loop(); } }

// A start of the board: its settings are saved, the bootloader's state for the running image is `state`.
static void boot(esp_ota_img_states_t state, bool configured = true) {
  g_ota = OtaFake();
  g_ota.state = state;
  delete g_wcb;
  g_wcb = nullptr;
  meshSend = nullptr;
  ESP = FakeChip();
  g_wrong_place = false;
  nodecfg::setDefaults(nodeConfig, configured ? 5 : 0, "PSIFront");
  if (configured) strcpy(nodeConfig.password, "test-only");
  said();
  meshBegin(nodeConfig);
}

static OtaCtrl ctrl(uint8_t type, uint32_t size = 0) {
  OtaCtrl c;
  memset(&c, 0, sizeof c);
  strcpy(c.pw, "test-only");
  c.type = type; c.target = 5; c.source = 2; c.chip = 1; c.session = 300; c.imageSize = size;
  return c;
}
template <class P> static void fromRelay(const P& p) {
  static const uint8_t mac[6] = {2, 0, 0, 0, 0, 2};
  const unsigned taken = g_lock_taken;
  const std::string calls = g_ota.calls;
  const int printed = Serial.txLen;
  const size_t answers = g_wcb->sentRaw.size();
  g_wcb->deliverRaw(mac, (const uint8_t*)&p, (int)sizeof p);
  CHECK(g_lock_taken == taken + 1 && g_lock_held == 0); // into the queue, under the lock, and nothing else
  CHECK(g_ota.calls == calls && Serial.txLen == printed && g_wcb->sentRaw.size() == answers);
}
// The last answer, when it went to the relay: its status. Else -1.
static int status() {
  if (!g_wcb || g_wcb->sentRaw.empty() || g_wcb->sentRaw.back().target != 2) return -1;
  const std::vector<uint8_t>& d = g_wcb->sentRaw.back().data;
  if (d.size() != sizeof(OtaCtrl)) return -1;
  OtaCtrl a;
  memcpy(&a, d.data(), sizeof a);
  return a.type == 22 && a.session == 300 && a.source == 5 && a.target == 2 ? a.status : -1;
}
static std::vector<uint8_t> image() {
  std::vector<uint8_t> b(3000, 0xE9);
  const uint8_t app[4] = {0x32, 0x54, 0xCD, 0xAB};      // the app descriptor's first bytes
  memcpy(&b[32], app, 4);
  memcpy(&b[1000], "DROIDNET-IMAGE:PSI:qtpys3", 25);
  return b;
}
static void sendImage(const std::vector<uint8_t>& b) {
  for (uint32_t at = 0; at < b.size(); at += 192) {
    OtaData d;
    memset(&d, 0, sizeof d);
    strcpy(d.pw, "test-only");
    d.type = 21; d.target = 5; d.source = 2; d.session = 300; d.offset = at;
    d.len = (uint16_t)(b.size() - at < 192 ? b.size() - at : 192);
    memcpy(d.data, &b[at], d.len);
    fromRelay(d);
    passes(1);
    CHECK(status() == 0);
  }
}

static void test_update() {
  boot(ESP_OTA_IMG_UNDEFINED);
  g_frame_hook = onFrame;
  const std::vector<uint8_t> b = image();
  g_wcb->deliver(2, "0T16");                            // white, all on
  passes(200);
  CHECK(g_panel > 0);

  // It starts: one black frame, then nothing is drawn, read or run. The mesh goes on.
  said();
  g_frames = 0;
  fromRelay(ctrl(20, 3000));
  g_wcb->deliver(2, "0T18");
  Serial.rxHead = Serial.rxTail = 0;
  Serial.feed("mesh what\n");
  const unsigned updates = g_wcb->updates;
  passes(1);
  CHECK(status() == 0 && g_frames == 1 && g_panel == 0);
  passes(199);
  CHECK(g_frames == 1 && g_wcb->updates == updates + 200 && lastPSIeventCode == 16);
  CHECK(said() == "update: started\n" && Serial.available() == 10);
  CHECK(g_ota.calls == "begin " && !g_ota.wholeErase);  // not the whole slot at once: that takes seconds

  // Stopped by the relay: the panel comes back, then what waited runs.
  fromRelay(ctrl(24));
  passes(1);
  CHECK(status() == 0 && g_frames >= 2 && g_panel > 0 && g_ota.calls == "begin abort ");
  passes(50);
  CHECK(lastPSIeventCode == 18 && has(said(), "ERROR mesh [show"));

  // A contract look goes dark and comes back.
  g_wcb->deliver(2, "!PFA:i=solid,c=00ff00");
  passes(1000);
  CHECK(g_panel > 0);
  fromRelay(ctrl(20, 3000));
  passes(5);
  CHECK(g_panel == 0);
  fromRelay(ctrl(24));
  passes(1000);
  CHECK(g_panel > 0);
  g_wcb->deliver(2, "!PFM:v=idle");
  passes(1000);

  // So does a mode that has ended and draws nothing any more: the lightsaber battle, with "always on".
  g_wcb->deliver(2, "0P1");
  g_wcb->deliver(2, "0T19");
  passes(120000);
  const uint8_t last = g_panel;
  g_frames = 0;
  passes(1000);
  CHECK(last > 0 && g_frames == 0);
  fromRelay(ctrl(20, 3000));
  passes(5);
  CHECK(g_panel == 0);
  fromRelay(ctrl(24));
  passes(1000);
  CHECK(g_panel == last);
  g_wcb->deliver(2, "0P0");
  g_wcb->deliver(2, "0T16");
  passes(100);

  // Silence: 30 s later it is over, by itself.
  fromRelay(ctrl(20, 3000));
  passes(2);
  g_mock_millis += 29990;
  passes(1);
  CHECK(meshUpdating());
  passes(20);
  CHECK(!meshUpdating() && g_panel > 0);

  // While a show is armed there is no update; after it there is.
  g_ota.calls.clear();
  g_wcb->deliver(2, "!PFM:v=show");
  passes(5);
  CHECK(contractShowArmed());
  said();
  fromRelay(ctrl(20, 3000));
  passes(1);
  CHECK(status() == 1 && g_ota.calls.empty() && !meshUpdating());
  CHECK(said() == "update: refused, a show is armed: send M:v=idle first\n");
  g_wcb->deliver(2, "!PFM:v=idle");
  passes(5);

  // An image the chip's own check refuses, and a boot slot that cannot be switched: no restart.
  for (int k = 0; k < 2; k++) {
    g_ota.calls.clear();
    (k ? g_ota.setBoot : g_ota.end) = ESP_FAIL;
    fromRelay(ctrl(20, 3000));
    passes(1);
    sendImage(b);
    fromRelay(ctrl(23));
    passes(1);
    CHECK(status() == 1 && g_ota.calls == (k ? "begin write end boot " : "begin write end "));
    CHECK(g_ota.boot == &g_running_slot && ESP.restarts == 0 && !meshUpdating());
    g_ota.setBoot = g_ota.end = ESP_OK;
  }
  // A flash that does not take a piece, or does not begin.
  g_ota.calls.clear();
  g_ota.write = ESP_FAIL;
  fromRelay(ctrl(20, 3000));
  passes(1);
  {
    OtaData d;
    memset(&d, 0, sizeof d);
    strcpy(d.pw, "test-only");
    d.type = 21; d.target = 5; d.source = 2; d.session = 300; d.len = 192;
    memcpy(d.data, &b[0], 192);
    fromRelay(d);
  }
  passes(1);
  CHECK(status() == 1 && g_ota.calls == "begin write abort " && !meshUpdating());
  g_ota.write = ESP_OK;
  g_ota.begin = ESP_FAIL;
  said();
  fromRelay(ctrl(20, 3000));
  passes(1);
  CHECK(status() == 1 && !meshUpdating() && !g_ota.open);
  CHECK(said() == "update: begin failed (ESP_FAIL)\nupdate: refused, flash error\n");
  g_ota.begin = ESP_OK;
  // Another chip, and a size that does not fit: refused with the reason on the USB port.
  OtaCtrl other = ctrl(20, 3000);
  other.chip = 0;
  fromRelay(other);
  passes(1);
  CHECK(status() == 1 && said() == "update: refused, the image is not for an ESP32-S3\n");
  fromRelay(ctrl(20, g_spare_slot.size + 1));
  passes(1);
  CHECK(status() == 1 && said() == "update: refused, the image is empty or too big for its slot\n");

  // The whole of it: into the spare slot, checked, switched, and answered four times, as one lost answer would read as
  // a failure. The last one has 150 ms to go out.
  g_ota.calls.clear();
  fromRelay(ctrl(20, 3000));
  passes(1);
  sendImage(b);
  CHECK(g_ota.boot == &g_running_slot);
  fromRelay(ctrl(23));
  const uint32_t before = g_mock_millis;
  const size_t answers = g_wcb->sentRaw.size();
  passes(1);
  CHECK(status() == 0 && g_ota.calls == "begin write end boot " && g_ota.flash == b && g_ota.boot == &g_spare_slot);
  CHECK(ESP.restarts == 1 && ESP.atMs >= before + 3 * 80 + 150);
  CHECK(g_wcb->sentRaw.size() == answers + 4);
  for (size_t i = answers + 1; i < g_wcb->sentRaw.size(); i++)
    CHECK(g_wcb->sentRaw[i].target == 2 && g_wcb->sentRaw[i].data == g_wcb->sentRaw[answers].data);

  CHECK(!g_ota.badHandle && !g_wrong_place);
  g_frame_hook = nullptr;
}

static void test_trial() {
  // A new image: on trial until another node is heard, and until then no restart and no update.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  CHECK(boardOnTrial() && has(said(), "on trial"));
  passes(10);
  CHECK(g_ota.calls.empty());
  CHECK(has(typed("mesh restart\n"), "on trial") && ESP.restarts == 0);
  said();
  fromRelay(ctrl(20, 3000));
  passes(1);
  CHECK(status() == 1 && g_ota.calls.empty() && boardOnTrial());
  CHECK(said() == "update: refused, new firmware is on trial, try again in 30 s\n");
  g_wcb->heartbeat(5);                                  // its own number
  passes(1);
  CHECK(boardOnTrial());
  g_wcb->heartbeat(3);
  passes(1);
  CHECK(!boardOnTrial() && g_ota.calls == "valid ");
  passes(40000);
  CHECK(g_ota.calls == "valid " && ESP.restarts == 0);
  fromRelay(ctrl(20, 3000));
  passes(1);
  CHECK(status() == 0);

  // Or until a line comes from another number: the library has checked its password and where it came from. A sender that
  // is not 1-20, this board's own number, a line typed on USB and the packets of an update do not count.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  for (uint8_t sender : {0, 5, 21, 32, 33, 34, 255}) g_wcb->deliver(sender, "4T5");
  typed("4T5\n"); typed("!PFQ:r=0\n"); typed("mesh\n");
  fromRelay(ctrl(20, 3000)); fromRelay(ctrl(23)); fromRelay(ctrl(24));
  passes(50);
  CHECK(boardOnTrial() && g_ota.calls.empty() && !meshHeardPeer());
  typed("mesh id 4\n");                                 // for the next start: it still runs as 5
  g_wcb->deliver(5, "4T5");
  passes(2);
  CHECK(boardOnTrial());
  g_wcb->deliver(20, "!PRM:v=idle");                    // a controller, and a line this board does nothing with
  CHECK(!meshHeardPeer() && !(g_linesFrom >> 20 & 1));        // the Wi-Fi task only queues it
  passes(2);
  CHECK(!boardOnTrial() && g_ota.calls == "valid " && !g_wcb->isOnline(20));
  // #PSR as the first line heard is still refused, and the trial is over with it: the next one restarts the board.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  g_wcb->deliver(2, "#PSR");
  passes(1);
  CHECK(ESP.restarts == 0 && g_wcb->sent.size() == 1 && has(g_wcb->sent[0].text, "on trial"));
  passes(1);
  CHECK(!boardOnTrial());
  g_wcb->deliver(2, "#PSR");
  passes(1);
  CHECK(ESP.restarts == 1);

  // Nobody heard for 30 s: back to the last image. The call does not return when it works; if it does, a restart does
  // the same, as the bootloader drops an image that was not confirmed.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  passes(29999);
  CHECK(g_ota.calls.empty() && boardOnTrial());
  passes(1);
  CHECK(g_ota.calls == "rollback " && ESP.restarts == 1);

  // No password and no number: an update only comes over the mesh, so the last image had both, and this one cannot read
  // them. It must not confirm itself.
  boot(ESP_OTA_IMG_PENDING_VERIFY, false);
  CHECK(g_wcb == nullptr && boardOnTrial());
  passes(29999);
  CHECK(g_ota.calls.empty() && boardOnTrial() && ESP.restarts == 0);
  passes(1);
  CHECK(g_ota.calls == "rollback ");
  // Not on trial, a board with nothing set up stays as it is.
  boot(ESP_OTA_IMG_UNDEFINED, false);
  passes(31000);
  CHECK(g_wcb == nullptr && !boardOnTrial() && g_ota.calls.empty() && ESP.restarts == 0);

  // A radio that does not start, with a password and a number: that is what the trial is for.
  WCB_Client::nextBeginOk = false;
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  WCB_Client::nextBeginOk = true;
  passes(30000);
  CHECK(g_ota.calls == "rollback ");

  // Confirming did not reach the flash: the next start would go back, so it is still on trial. It tries again every 5 s,
  // and says once that it failed.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  g_ota.valid = ESP_FAIL;
  g_wcb->heartbeat(3);
  said();
  passes(1);
  CHECK(g_ota.calls == "valid " && boardOnTrial() && said() == "update: confirm failed (ESP_FAIL), trying again\n");
  passes(4999);
  CHECK(g_ota.calls == "valid ");
  passes(1);
  CHECK(g_ota.calls == "valid valid " && boardOnTrial());
  passes(35000);                                        // far past the 30 s: it was heard, so it does not go back
  CHECK(g_ota.calls == "valid valid valid valid valid valid valid valid valid " && said().empty());
  g_wcb->deliver(2, "#PSR");
  passes(1);
  CHECK(ESP.restarts == 0 && boardOnTrial());
  g_ota.calls.clear();
  g_ota.valid = ESP_OK;
  passes(5000);
  CHECK(g_ota.calls == "valid " && !boardOnTrial() && said() == "update: new firmware confirmed\n");
  passes(20000);
  CHECK(g_ota.calls == "valid ");
  // The next failure is said again: one trial, one line.
  boot(ESP_OTA_IMG_PENDING_VERIFY);
  g_ota.valid = ESP_FAIL;
  g_wcb->heartbeat(3);
  said();
  passes(6000);
  CHECK(said() == "update: confirm failed (ESP_FAIL), trying again\n" && g_ota.calls == "valid valid ");

  // Not a new image: flashed over USB, confirmed before, or no state at all.
  for (int k = 0; k < 3; k++) {
    boot(k ? ESP_OTA_IMG_VALID : ESP_OTA_IMG_UNDEFINED);
    if (k == 2) {                                       // a second start, as boot() makes it: the old client goes first
      g_ota.state = ESP_OTA_IMG_PENDING_VERIFY; g_ota.getState = ESP_FAIL;
      delete g_wcb;
      g_wcb = nullptr;
      meshBegin(nodeConfig);
    }
    CHECK(!boardOnTrial());
    passes(31000);
    CHECK(g_ota.calls.empty() && ESP.restarts == 0);
  }
  CHECK(verifyRollbackLater());                         // else the core confirms every image before setup()
}

// With PSI_ROLLBACK_TEST. It never joins, and goes back, also with nothing set up. Flashed over USB it just runs.
static void test_rollback_image() {
  g_prefs_reset();
  setup();
  for (bool configured : {true, false}) {
    boot(ESP_OTA_IMG_PENDING_VERIFY, configured);
    CHECK(g_wcb == nullptr && has(said(), "ROLLBACK TEST"));
    passes(29999);
    CHECK(g_ota.calls.empty() && boardOnTrial());
    passes(1);
    CHECK(g_ota.calls == "rollback ");
  }
  for (bool configured : {true, false}) {
    boot(ESP_OTA_IMG_UNDEFINED, configured);
    passes(31000);
    CHECK(g_wcb == nullptr && g_ota.calls.empty() && ESP.restarts == 0);
  }
}

#ifdef PSI_ROLLBACK_TEST
static const bool ROLLBACK_IMAGE = true;
#else
static const bool ROLLBACK_IMAGE = false;
#endif

int main() {
  if (ROLLBACK_IMAGE) {
    test_rollback_image();
  } else {
    test_mesh();
    test_update();
    test_trial();
  }
  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
