// Host check of the mesh command path (src/mesh/mesh_lines.h): the whole firmware (src/main.cpp verbatim, -DPSI_MESH
// -DPSI_SCORE_CAP=32) behind the WCB_Client mock. Lines go in through the library's command callback, one is taken a
// pass, and a Q reply goes to one WCB, or to the USB console when the console asked.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "native_mocks/Arduino.h"
#include "Preferences.h"       // mesh_mocks
#include "WCB_Client.h"        // mesh_mocks
#include <stdio.h>
#include <string.h>
#include <string>

#include "../../src/main.cpp"  // the firmware, verbatim

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

// The wiring the board has: the library's callback pushes, meshSend is the library's send().
static void onCommand(uint8_t sender, const char* line) { meshPush(sender, line); }
static WCB_Client g_wcb(0x11, 0x22, "test-only", 3, 5, onCommand);
static unsigned g_sends = 0, g_broadcasts = 0;
static bool sendByMesh(uint8_t target, const char* text) {
  g_sends++;
  if (target == 0) g_broadcasts++;                      // 0 is every WCB: never
  return g_wcb.send(target, text);
}

static void passes(int n) { while (n-- > 0) { g_mock_millis++; loop(); } }
// Delivers one line and gives the board the passes to run it and answer.
static void line(uint8_t sender, const char* text) { g_wcb.sent.clear(); g_wcb.deliver(sender, text); passes(3); }
static bool starts(const std::string& s, const char* head) { return s.compare(0, strlen(head), head) == 0; }
static bool oneReply(uint8_t target, const char* head) {
  return g_wcb.sent.size() == 1 && g_wcb.sent[0].target == target && starts(g_wcb.sent[0].text, head);
}

int main() {
  g_prefs_reset();
  setup();

  // Before the mesh is up there is nowhere to send a reply: it is dropped, and the board runs on.
  CHECK(meshSend == nullptr);
  line(2, "!PFQ:r=0");
  psiReply(3, "text");
  CHECK(g_wcb.sent.empty());

  g_wcb.begin();
  meshSend = sendByMesh;
  passes(3);
  CHECK(g_wcb.sent.empty());                            // the one above is not sent late

  // r=0 is the sender, r=n is WCB n, and the text has no route and no line end of its own.
  static const char* const kHead = ";S0!PFq:ver=1.4,rel=2,cap=32,";
  line(2, "!PFQ:r=0");
  CHECK(oneReply(2, kHead));
  CHECK(psiLineSender() == 2);
  const std::string text = g_wcb.sent.empty() ? "" : g_wcb.sent[0].text;
  CHECK(text == ";S0!PFq:ver=1.4,rel=2,cap=32,n=0,ok=0,bpm=0");
  line(2, "!PFQ:r=3");
  CHECK(oneReply(3, kHead) && g_wcb.sent[0].text == text);
  line(2, "!PFQ:r=20");
  CHECK(oneReply(20, kHead));

  // No route, a route no WCB can have, or a wildcard address: no reply.
  for (const char* q : {"!PFQ:r=21", "!PFQ:r=99", "!PFQ", "!P*Q:r=0", "!**Q:r=0", "!PRQ:r=0"}) {
    const unsigned before = g_sends;
    line(2, q);
    CHECK(g_sends == before);                           // not even tried
  }

  // Two queries in one burst from two WCBs: each gets its own answer.
  g_wcb.sent.clear();
  g_wcb.deliver(2, "!PFQ:r=0"); g_wcb.deliver(7, "!PFQ:r=0");
  passes(4);
  CHECK(g_wcb.sent.size() == 2 && g_wcb.sent[0].target == 2 && g_wcb.sent[1].target == 7);

  // The USB console (sender 0): printed there, not sent.
  g_wcb.sent.clear();
  CHECK(Serial.txLen == 0);
  psiRunLine(0, "!PFQ:r=0");
  CHECK(psiLineSender() == 0);
  passes(2);
  CHECK(g_wcb.sent.empty());
  CHECK(starts(Serial.txLog, kHead));
  // ...and with a route, the console's query is answered over the mesh.
  psiRunLine(0, "!PFQ:r=3");
  passes(2);
  CHECK(oneReply(3, kHead));

  // One line a pass, in order.
  g_wcb.deliver(2, "0T16"); g_wcb.deliver(2, "0T17"); g_wcb.deliver(2, "0T18");
  passes(1); CHECK(lastPSIeventCode == 16);
  passes(1); CHECK(lastPSIeventCode == 17);
  passes(1); CHECK(lastPSIeventCode == 18);

  // The queue holds 48. The 49th is refused and counted, and the 48 all run.
  CHECK(meshQueue.dropped() == 0);
  int accepted = 0;
  for (int i = 0; i < 47; i++) accepted += meshPush(2, "0T16");
  accepted += meshPush(2, "0T17");
  CHECK(accepted == 48);
  CHECK(!meshPush(2, "0T18"));
  CHECK(meshQueue.dropped() == 1);
  passes(47); CHECK(lastPSIeventCode == 16);
  passes(10); CHECK(lastPSIeventCode == 17);

  // A 150-character line is one command of 103 characters: the tail (a whole "0T5" and more) is dropped, not run.
  {
    std::string longLine = "!P*A:i=solid,c=00ff00,x=";
    while (longLine.size() < 103) longLine += 'x';
    const std::string cut = longLine;
    while (longLine.size() < 150) longLine += "0T5";
    g_wcb.deliver(2, longLine.c_str());
    passes(1);
    CHECK(strlen(cmdString) == 103 && cut == cmdString);
    passes(5);
    CHECK(cut == cmdString);                            // nothing ran after it
    CHECK(lastPSIeventCode == 17);
    // The same from the console, whose lines do not come through the queue.
    psiRunLine(0, longLine.c_str());
    CHECK(cut == cmdString);
    line(2, "0T16");                                    // ...and the next line starts clean
    CHECK(!strcmp(cmdString, "0T16") && lastPSIeventCode == 16);
  }

  // A whole 32-section show in one burst, then V: the reply says it is all there.
  {
    uint16_t k = 0;
    bool all = meshPush(2, "!**M:v=show");
    for (int i = 0; i < 32; i++) {
      char a[48];
      snprintf(a, sizeof a, "!P*A:i=solid,c=00%02x00,at=%d", 0x10 + i, i * 2);
      k ^= contractCrc16(a + 1);
      all = meshPush(2, a) && all;
    }
    char v[48];
    snprintf(v, sizeof v, "!PFV:n=32,k=%04x", k);
    all = meshPush(2, v) && meshPush(2, "!PFQ:r=0") && all;
    CHECK(all && meshQueue.dropped() == 1);
    CHECK(!contractShowArmed());
    g_wcb.sent.clear();
    passes(40);
    CHECK(contractShowArmed());
    CHECK(g_wcb.sent.size() == 1 && g_wcb.sent[0].text == ";S0!PFq:ver=1.4,rel=2,cap=32,n=32,ok=1,bpm=0");
    line(2, "!**M:v=idle");
    CHECK(!contractShowArmed());
    passes(1000);                                       // the panel is the native look's again
  }

  // The front board answers to 4 and F, the rear to 5 and R, both to 0.
  line(2, "0T16"); line(2, "5T5"); CHECK(lastPSIeventCode == 16);
  line(2, "4T5"); CHECK(lastPSIeventCode == 5);
  psiSetRoleFront(false);
  line(2, "0T16"); CHECK(lastPSIeventCode == 16);
  line(2, "4T5"); CHECK(lastPSIeventCode == 16);
  line(2, "5T5"); CHECK(lastPSIeventCode == 5);
  line(2, "!PFQ:r=0"); CHECK(g_wcb.sent.empty());
  line(2, "!PRQ:r=0"); CHECK(oneReply(2, ";S0!PRq:ver=1.4,rel=2,cap=32,"));
  line(2, "!PFM:v=show"); CHECK(!contractShowArmed());
  line(2, "!PRM:v=show"); CHECK(contractShowArmed());

  // The trace (#PSL1): every command is answered to its sender with what the board did, and how long it waited.
  // The board's own commands need its settings: psiNodeInit() with stand-in hooks (test_psi_node.cpp has the rest).
  static nodecfg::NodeConfig cfg;
  nodecfg::setDefaults(cfg, 0, "PSIFront");
  psiNodeInit(cfg, PsiHooks{[](const nodecfg::NodeConfig&) { return true; }, [] {}, [] { return false; }, "abcdef0", "app0"});
  psiSetRoleFront(true);
  line(2, "4T5"); CHECK(g_wcb.sent.empty());              // off: no answer
  line(2, "#PSL1"); CHECK(oneReply(2, ";S0#PS:TRACE on 30 min"));
  line(2, "4T5"); CHECK(oneReply(2, ";S0#PS:ACK 4T5 ran q="));
  line(3, "5T5"); CHECK(oneReply(3, ";S0#PS:ACK 5T5 other q="));
  line(2, "0T1"); CHECK(oneReply(2, ";S0#PS:ACK 0T1 ran q="));
  line(2, "4T99"); CHECK(oneReply(2, ";S0#PS:ACK 4T99 no-mode q="));
  CHECK(lastPSIeventCode == 1);
  line(2, "4X"); CHECK(oneReply(2, ";S0#PS:ACK 4X bad q="));
  line(2, "4D"); CHECK(oneReply(2, ";S0#PS:ACK 4D ran q="));
  line(2, "3P0"); CHECK(oneReply(2, ";S0#PS:ACK 3P0 ran q="));
  line(2, "!PFM:v=x"); CHECK(g_wcb.sent.size() >= 1 && g_wcb.sent.back().text.find("#PS:ACK !PFM:v=x contract") != std::string::npos);
  line(2, "#PS:ACK 4T5 ran q=0"); CHECK(g_wcb.sent.empty());   // an answer coming back is never answered
  // #PSS: what it shows, and the counts since the trace was turned on.
  line(2, "#PSS");
  CHECK(oneReply(2, ";S0#PS:STAT mode=1 bright="));
  CHECK(!g_wcb.sent.empty() && g_wcb.sent[0].text.find(" bad=1 ") != std::string::npos &&
        g_wcb.sent[0].text.find(" other=1 ") != std::string::npos && g_wcb.sent[0].text.find(" trace=on") != std::string::npos);
  // q: from the arrival on the radio to the run, across millis()'s wrap.
  g_mock_millis = 0xFFFFFFD0UL; line(2, "#PSL1");         // the clock jumped on: the trace went off, on again
  g_mock_millis = 0xFFFFFFF0UL;
  g_wcb.sent.clear(); g_wcb.deliver(2, "4T3"); g_mock_millis = 0x10; loop();
  CHECK(oneReply(2, ";S0#PS:ACK 4T3 ran q=32"));
  // Cut at 40 characters, and nothing in it the WCB would read as a route.
  line(2, "4T1|12345678901234567890123456789012345678901234567890");
  CHECK(g_wcb.sent.size() == 1 && g_wcb.sent[0].text == ";S0#PS:ACK 4T1|123456789012345678901234567890123456 ran q=1");
  // A whole show in one burst: one answer per line.
  g_wcb.sent.clear();
  for (int i = 0; i < 34; i++) g_wcb.deliver(2, "0T1");
  passes(40);
  CHECK(g_wcb.sent.size() == 34);
  // Off by #PSL0, and by itself after 30 minutes.
  line(2, "#PSL0"); CHECK(oneReply(2, ";S0#PS:TRACE off"));
  line(2, "4T5"); CHECK(g_wcb.sent.empty());
  line(2, "#PSL1"); g_mock_millis += 29UL * 60 * 1000;
  line(2, "#PSL"); CHECK(oneReply(2, ";S0#PS:TRACE on 1 min"));
  g_mock_millis += 60UL * 1000;
  line(2, "#PSL"); CHECK(oneReply(2, ";S0#PS:TRACE off"));
  line(2, "4T5"); CHECK(g_wcb.sent.empty());
  line(2, "#PSL2"); CHECK(oneReply(2, ";S0#PS:ERR"));
  line(2, "#PSS"); CHECK(oneReply(2, ";S0#PS:STAT") && g_wcb.sent[0].text.find(" trace=off") != std::string::npos);

  CHECK(Serial1.txLen == 0 && Serial1.txWrites == 0);   // there is no Serial1 in this build
  CHECK(g_broadcasts == 0);

  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
