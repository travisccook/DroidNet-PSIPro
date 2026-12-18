// Host check of the board's own settings and commands (src/mesh/psi_node.h): the whole firmware (src/main.cpp verbatim,
// -DPSI_MESH) with fake hooks. Setup typed on the USB console, the #PS commands from the mesh, who gets each answer,
// what is refused, and that the mesh password is never in anything the board says.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "native_mocks/Arduino.h"
#include "Preferences.h"       // mesh_mocks
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "../../src/main.cpp"  // the firmware, verbatim
#include "../../src/esp32/node_store.h"

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

// ---- the fakes
struct Sent { uint8_t target; std::string text; };
static std::vector<Sent> g_sent;
static std::string g_said;                              // everything printed or sent since the start of the test
static bool sendByMesh(uint8_t target, const char* text) { g_sent.push_back({target, text}); g_said += text; return true; }

static nodecfg::NodeConfig g_cfg, g_stored;
static int g_saves = 0, g_restarts = 0;
static bool g_saveOk = true, g_trial = false;
static bool save(const nodecfg::NodeConfig& c) { if (!g_saveOk) return false; g_stored = c; g_saves++; return true; }
static void restart() { g_restarts++; }
static bool onTrial() { return g_trial; }
static const PsiHooks kHooks = {save, restart, onTrial, "abcdef0-dirty", "app1"};

static void fresh() {                                   // a board out of the box, the mesh up for the answers
  psiSetRoleFront(true);
  nodecfg::setDefaults(g_cfg, 0, psiDefaultName(true));
  g_stored = g_cfg;
  g_saves = g_restarts = 0; g_saveOk = true; g_trial = false;
  g_sent.clear();
  psiNodeInit(g_cfg, kHooks);
}
static void chars(const char* s) { while (*s) psiConsoleChar(*s++); }
// Types a line on the console and returns what the board printed.
static std::string type(const char* text) {
  Serial.txLen = 0; Serial.txLog[0] = 0;
  chars(text); chars("\r\n");
  g_said += Serial.txLog;
  return Serial.txLog;
}
static std::string mesh(uint8_t sender, const char* text) {   // the one answer, or "" for none
  g_sent.clear();
  CHECK(psiNodeMeshLine(sender, text));
  CHECK(g_sent.size() <= 1);
  if (g_sent.empty()) return "";
  CHECK(g_sent[0].target == sender);
  return g_sent[0].text;
}
static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static bool starts(const std::string& s, const char* head) { return s.compare(0, strlen(head), head) == 0; }
static void passes(int n) { while (n-- > 0) { g_mock_millis++; loop(); } }

int main() {
  g_prefs_reset();

  // Before psiNodeInit(): a #PS line is taken and dropped, the console does nothing, other lines are not ours.
  CHECK(psiNodeMeshLine(2, "#PSI") && psiNodeMeshLine(2, "#PSR") && psiNodeMeshLine(2, "#PSZQ"));
  CHECK(!psiNodeMeshLine(2, "4T5"));
  CHECK(type("mesh").empty() && type("psi role rear").empty() && type("mesh restart").empty());
  setup();
  meshSend = sendByMesh;
  CHECK(psiRoleFront());

  // What is missing, in the order it is asked for.
  fresh();
  CHECK(psiMeshBlocker(g_cfg) && has(psiMeshBlocker(g_cfg), "password"));
  strcpy(g_cfg.password, "x");
  CHECK(psiMeshBlocker(g_cfg) && has(psiMeshBlocker(g_cfg), "mesh id"));
  g_cfg.id = 20;
  CHECK(psiMeshBlocker(g_cfg) != nullptr);
  g_cfg.id = 7;
  CHECK(psiMeshBlocker(g_cfg) == nullptr);

  // Setup from the box, one command at a time: saved, and the console says what is still missing.
  fresh();
  CHECK(has(type("mesh pw my long word"), "mesh id"));  // spaces are part of a password
  CHECK(!strcmp(g_stored.password, "my long word"));
  CHECK(!has(type("mesh id 7"), "needs"));
  CHECK(g_stored.id == 7 && g_cfg.id == 7 && g_saves == 2);
  type("mesh oct 1A 2b"); CHECK(g_stored.oct2 == 0x1A && g_stored.oct3 == 0x2B);
  type("mesh q 5");       CHECK(g_stored.floorQ == 5);
  type("mesh ch 6");      CHECK(g_stored.channel == 6);
  type("mesh crc off");   CHECK(!g_stored.checksum);
  CHECK(has(type("mesh name Dome-PSI"), "mesh restart"));
  CHECK(!strcmp(g_stored.alias, "Dome-PSI") && g_saves == 7);
  type("  mesh   pw secret9  ");                        // the spaces around a line are not part of it
  CHECK(!strcmp(g_stored.password, "secret9"));
  CHECK(has(type("mesh"), "pw=set"));
  type("mesh off");
  CHECK(!g_stored.password[0] && psiMeshBlocker(g_cfg));
  CHECK(has(type("mesh"), "pw=none"));

  // Bad values: refused with the usage, nothing saved or changed.
  fresh();
  for (const char* bad : {"mesh id 20", "mesh id 0", "mesh id", "mesh name 2fast", "mesh name a b", "mesh ch 12",
                          "mesh restart now", "mesh show all", "mesh off now",
                          "mesh q 21", "mesh oct 1 2", "mesh pw", "mesh pw a,b", "mesh crc maybe", "mesh bogus",
                          "mesh pw 1234567890123456789012345678901234567890", "psi role", "psi role side", "psi"}) {
    const std::string out = type(bad);
    CHECK(starts(out, "ERROR "));
    CHECK(out.find('\n') == out.size() - 1);            // one line
  }
  CHECK(g_restarts == 0);
  CHECK(g_saves == 0 && g_cfg.id == 0 && !strcmp(g_cfg.alias, "PSIFront") && !g_cfg.password[0] && psiRoleFront());

  // Settings the HoloLifter has and this board does not.
  for (const char* none : {"mesh reply on", "mesh ssid 1 x", "mesh pass 1 x", "mesh maint 1", "mesh clear 1"})
    CHECK(has(type(none), "no such setting here"));
  CHECK(g_saves == 0);
  // ...and none of them is offered by a hint or by "mesh".
  for (const char* q : {"mesh bogus", "mesh", "hello"})
    for (const char* w : {"reply", "ssid", "pass ", "maint", "clear", "wifi"}) CHECK(!has(type(q), w));

  // A save that fails is said so, and the settings in use stay what is stored.
  g_saveOk = false;
  CHECK(starts(type("mesh id 9"), "ERROR ") && g_cfg.id == 0);
  CHECK(starts(type("psi role rear"), "ERROR ") && psiRoleFront() && !strcmp(g_cfg.alias, "PSIFront"));
  g_saveOk = true;
  // The same when it is the role that is not saved: the name does not go ahead without it.
  g_prefs_full = true;
  CHECK(type("psi role rear") == "ERROR not saved\n");
  g_prefs_full = false;
  CHECK(psiRoleFront() && g_saves == 0 && !strcmp(g_cfg.alias, "PSIFront"));

  // The role: at once, with the default name behind it. A name of the owner's own stays.
  CHECK(has(type("psi role rear"), "mesh restart"));
  CHECK(!psiRoleFront() && !strcmp(g_stored.alias, "PSIRear") && !strcmp(g_cfg.alias, "PSIRear"));
  type("psi role front");
  CHECK(psiRoleFront() && !strcmp(g_stored.alias, "PSIFront"));
  type("mesh name Bob");
  type("psi role rear");
  CHECK(!psiRoleFront() && !strcmp(g_stored.alias, "Bob"));
  type("mesh name psifront");                           // not exactly the default: the owner's
  type("psi role front"); type("psi role rear");
  CHECK(!strcmp(g_stored.alias, "psifront"));

  // "mesh" counts what was lost: lines the full queue refused, and answers the mesh did not take.
  CHECK(has(type("mesh"), "lost: lines=0 answers=0\n"));
  for (int i = 0; i < MESH_QUEUE_LINES + 2; i++) meshPush(2, "4T16");
  meshSend = [](uint8_t, const char*) { return false; };
  psiReply(3, "x"); psiReply(3, "x"); psiReply(3, "x");
  psiReply(0, "x");                                     // the console is not the mesh
  meshSend = sendByMesh;
  psiReply(3, "x");
  CHECK(has(type("mesh"), "lost: lines=2 answers=3\n"));
  passes(MESH_QUEUE_LINES + 1);

  // Tags: by role, whatever the name.
  {
    char tags[49];
    psiTags(tags, sizeof tags);
    CHECK(!strcmp(tags, "droidnet.contract contract.1.4 psi.rear"));
    psiSetRoleFront(true);
    psiTags(tags, sizeof tags);
    CHECK(!strcmp(tags, "droidnet.contract contract.1.4 psi.front"));
    CHECK(strlen(tags) <= 48);
  }

  // ---- the mesh: two questions and a restart, answered to whoever asked
  fresh();
  CHECK(mesh(3, "#PSI") == ";S0#PS:INFO ver=abcdef0-dirty board=qtpys3 slot=app1");
  g_cfg.id = 5; g_cfg.channel = 6; g_cfg.floorQ = 4;
  psiNodeInit(g_cfg, kHooks);
  CHECK(mesh(9, "#PSZQ") == ";S0#PS:NODE id=5 name=PSIFront role=front ch=6 q=4");
  psiSetRoleFront(false);
  g_cfg.id = 19; g_cfg.channel = 11; g_cfg.floorQ = 20; strcpy(g_cfg.alias, "ABCDEFGHIJKLMNOPQRSTUVWX");
  psiNodeInit(g_cfg, kHooks);
  CHECK(mesh(2, "#PSZQ") == ";S0#PS:NODE id=19 name=ABCDEFGHIJKLMNOPQRSTUVWX role=rear ch=11 q=20");
  type("mesh id 18");                                   // the longest there is: with a change that waits
  CHECK(has(mesh(2, "#PSZQ"), " waiting=restart") && g_sent[0].text.size() <= 187);
  type("mesh id 19");
  g_saves = 0;

  // A change that waits for a restart: #PSZQ has what the board runs with, "mesh" what is saved, and both say so.
  {
    static const char* const kNode = ";S0#PS:NODE id=5 name=PSIFront role=front ch=1 q=3";
    const std::string waits = std::string(kNode) + " waiting=restart";
    static const char* const kRuns = "  WAITING for mesh restart. Until then it runs as id=5 name=PSIFront\n";
    fresh();
    strcpy(g_cfg.password, "test-only"); g_cfg.id = 5;
    psiNodeInit(g_cfg, kHooks);
    CHECK(mesh(9, "#PSZQ") == kNode && !has(type("mesh"), "WAITING") && has(type("mesh"), "apply after: mesh restart"));
    // Each setting by itself, there and back.
    static const char* const kEach[][2] = {
        {"mesh id 7", "mesh id 5"}, {"mesh name Bob", "mesh name PSIFront"}, {"mesh q 6", "mesh q 3"},
        {"mesh ch 6", "mesh ch 1"}, {"mesh oct 01 00", "mesh oct 00 00"}, {"mesh oct 00 01", "mesh oct 00 00"},
        {"mesh crc off", "mesh crc on"}, {"mesh pw other", "mesh pw test-only"}, {"mesh off", "mesh pw test-only"}};
    for (const auto& e : kEach) {
      type(e[0]);
      CHECK(mesh(9, "#PSZQ") == waits && has(type("mesh"), kRuns));
      type(e[1]);
      CHECK(mesh(9, "#PSZQ") == kNode && !has(type("mesh"), "WAITING"));
    }
    type("mesh id 7");
    CHECK(has(type("mesh"), "  id=7 name=PSIFront"));   // what is saved is shown too
    type("mesh id 5");
    // The role applies at once; the name and the tags of the advert wait, with a name of the owner's own the tags alone.
    type("psi role rear");
    CHECK(mesh(9, "#PSZQ") == ";S0#PS:NODE id=5 name=PSIFront role=rear ch=1 q=3 waiting=restart");
    type("mesh name PSIFront");
    CHECK(has(mesh(9, "#PSZQ"), " waiting=restart") && has(type("mesh"), kRuns));
    type("psi role front");
    CHECK(mesh(9, "#PSZQ") == kNode);
    // Off the mesh it runs as nobody.
    meshSend = nullptr;
    type("mesh id 7");
    CHECK(has(type("mesh"), "mesh: not started\n") && has(type("mesh"), "  WAITING for mesh restart\n"));
    meshSend = sendByMesh;
  }
  fresh();
  g_cfg.id = 19; g_cfg.channel = 11;

  // Everything else with the prefix is refused: no setting changes over the mesh.
  for (const char* bad : {"#PSZI5", "#PSZNfoo", "#PSZP1", "#PSZKS1=x", "#PSZKP1=secret123", "#PSZX1", "#PSZ", "#PSZQ1",
                          "#PS", "#PSX", "#PSRx", "#PSIx", "#PSpw secret123"}) {
    const std::string out = mesh(4, bad);
    CHECK(starts(out, ";S0#PS:ERR ") && out.size() > strlen(";S0#PS:ERR "));
    CHECK(!has(out, "secret123"));
  }
  CHECK(g_saves == 0 && g_restarts == 0 && g_cfg.id == 19 && g_cfg.channel == 11);

  // An answer, another PSI's or our own coming back, gets no answer: two boards would never stop.
  for (const char* a : {"#PS:ERR unknown command", "#PS:INFO ver=1 board=qtpys3 slot=app0", "#PS:NODE id=1", "#PS:"})
    CHECK(mesh(4, a).empty());
  // Not ours.
  for (const char* o : {"4T5", "!PFQ:r=0", "#HLZQ", "#P", "", "x#PSI"}) CHECK(!psiNodeMeshLine(2, o));

  // Restart: refused while the running image is on trial, or the bootloader would throw it away.
  g_trial = true;
  CHECK(starts(mesh(2, "#PSR"), ";S0#PS:ERR ") && g_restarts == 0);
  CHECK(starts(type("mesh restart"), "ERROR ") && g_restarts == 0);
  g_trial = false;
  CHECK(mesh(2, "#PSR").empty() && g_restarts == 1);
  type("mesh restart");
  CHECK(g_restarts == 2);

  // In the firmware: loop() offers a mesh line here first, and no #PS line reaches the PSI's own parser.
  fresh();
  psiRunLine(2, "0T16");
  CHECK(meshPush(6, "#PSI") && meshPush(6, "4T17"));
  passes(1);
  CHECK(g_sent.size() == 1 && g_sent[0].target == 6 && starts(g_sent[0].text, ";S0#PS:INFO "));
  CHECK(!strcmp(cmdString, "0T16") && lastPSIeventCode == 16);
  passes(1);
  CHECK(lastPSIeventCode == 17);

  // ---- PSI commands on the console
  CHECK(type("4T5").empty() && lastPSIeventCode == 5 && psiLineSender() == 0);
  chars("4T16\r"); CHECK(lastPSIeventCode == 16);       // CR, LF or both
  chars("4T17\n"); CHECK(lastPSIeventCode == 17);
  type("!PFQ:r=0");
  CHECK(psiLineSender() == 0);
  g_sent.clear();
  passes(1);
  CHECK(g_sent.empty() && has(Serial.txLog, ";S0!PFq:"));
  {
    const std::string hint = type("hello");
    CHECK(!hint.empty() && hint.find('\n') == hint.size() - 1 && !has(hint, "hello"));
    CHECK(lastPSIeventCode == 17);
    CHECK(type("").empty() && type("   ").empty());
    CHECK(type("meshpw x") == hint && type("#PSR") == hint && g_restarts == 0);
  }

  // One Q reply is owed at a time. A line that comes before it is sent does not replace it: either order, or twice.
  g_sent.clear();
  psiRunLine(8, "!PFQ:r=0");
  type("!PFQ:r=0");
  CHECK(g_sent.size() == 1 && g_sent[0].target == 8);
  psiRunLine(9, "!PFQ:r=0");                            // the console's is printed, then 9 is owed one
  CHECK(has(Serial.txLog, ";S0!PFq:") && g_sent.size() == 1);
  passes(1);
  CHECK(g_sent.size() == 2 && g_sent[1].target == 9);

  // The longest line is 103 characters. A longer one is refused whole: not its head, not its tail.
  {
    std::string fits = "!P*A:i=solid,c=00ff00,x=";
    while (fits.size() < 103) fits += 'x';
    CHECK(type(fits.c_str()).empty() && fits == cmdString);
    psiRunLine(2, "0T16");
    std::string tooLong = "4T17";
    while (tooLong.size() < 104) tooLong += ' ';
    CHECK(starts(type(tooLong.c_str()), "ERROR ") && lastPSIeventCode == 16);
    tooLong = "mesh pw ";
    while (tooLong.size() < 3000) tooLong += "0T5";
    CHECK(starts(type(tooLong.c_str()), "ERROR ") && lastPSIeventCode == 16 && g_saves == 0);
    CHECK(!strcmp(cmdString, "0T16"));
    type("4T17"); CHECK(lastPSIeventCode == 17);        // the next line starts clean
  }

  // src/esp32/node_store.h: a blank chip, everything back as it was saved, a damaged value, a save that fails.
  {
    nodecfg::NodeConfig c, d;
    psiSetRoleFront(false);
    nodeStoreLoad(c);
    CHECK(c.id == 0 && !strcmp(c.alias, "PSIRear") && !c.password[0] && c.channel == 1 && c.floorQ == 3 && c.checksum);
    CHECK(psiMeshBlocker(c) != nullptr);
    psiSetRoleFront(true);
    nodeStoreLoad(c);
    CHECK(!strcmp(c.alias, "PSIFront"));
    c.id = 19; strcpy(c.alias, "ABCDEFGHIJKLMNOPQRSTUVWX"); c.floorQ = 20; c.channel = 11; c.oct2 = 0xAB; c.oct3 = 0xCD;
    strcpy(c.password, "123456789012345678901234567890123456789"); c.checksum = false;
    CHECK(nodeStoreSave(c));
    nodeStoreLoad(d);
    CHECK(d.id == 19 && !strcmp(d.alias, c.alias) && d.floorQ == 20 && d.channel == 11 && d.oct2 == 0xAB &&
          d.oct3 == 0xCD && !strcmp(d.password, c.password) && !d.checksum);
    c.password[0] = '\0';                               // "mesh off" is a save too
    CHECK(nodeStoreSave(c));
    nodeStoreLoad(d);
    CHECK(!d.password[0] && d.id == 19);
    g_prefs_full = true;
    CHECK(!nodeStoreSave(c));
    g_prefs_full = false;
    Preferences p;
    p.begin("psimesh", false);
    p.putUChar("id", 77); p.putUChar("ch", 14); p.putUChar("q", 99); p.putString("alias", "2 bad"); p.putString("pw", "a,b");
    p.end();
    nodeStoreLoad(d);
    CHECK(d.id == 0 && d.channel == 1 && d.floorQ == 3 && !strcmp(d.alias, "PSIFront") && !d.password[0]);
  }

  // The mesh password, in no answer and on no console line, whatever is typed around it.
  {
    static const char* const kSecret = "Zq7-hunter2";
    fresh();
    g_said.clear();
    type("mesh pw Zq7-hunter2");
    CHECK(!strcmp(g_stored.password, kSecret));
    for (const char* l : {"mesh", "mesh show", "mesh pw Zq7-hunter2,", "mesh pw Zq7-hunter2Zq7-hunter2Zq7-hunter2Zq7-hunter2",
                          "mesh Zq7-hunter2", "mesh oct Zq7-hunter2", "mesh ch Zq7-hunter2", "mesh q Zq7-hunter2",
                          "mesh crc Zq7-hunter2", "mesh id Zq7-hunter2", "mesh name Zq7-hunter2 x", "mesh pass 1 Zq7-hunter2",
                          "mesh ssid 1 Zq7-hunter2", "mesh reply Zq7-hunter2", "mesh maint Zq7-hunter2",
                          "mesh clear Zq7-hunter2", "mesh off Zq7-hunter2", "meshpw Zq7-hunter2", "MESH PW Zq7-hunter2",
                          "psi role Zq7-hunter2", "psi Zq7-hunter2", "Zq7-hunter2", "4T5 Zq7-hunter2", "!PFQ:r=0,Zq7-hunter2",
                          "mesh id 5", "mesh ch 2", "mesh q 2", "mesh oct 01 02", "mesh crc on", "mesh name Bob",
                          "psi role rear", "psi role front", "mesh", "mesh restart"}) type(l);
    g_saveOk = false; type("mesh pw Zq7-hunter2x"); g_saveOk = true;
    g_trial = true; type("mesh restart"); g_trial = false;
    for (const char* l : {"#PSI", "#PSZQ", "#PSR", "#PSZKP1=Zq7-hunter2", "#PSZ Zq7-hunter2", "#PSZq7-hunter2", "#PS Zq7-hunter2"})
      psiNodeMeshLine(2, l);
    passes(3);
    g_said += Serial.txLog;
    CHECK(!strcmp(g_stored.password, kSecret));
    CHECK(g_said.size() > 1000);
    CHECK(!has(g_said, "hunter2"));
    type("mesh off");
    CHECK(!has(g_said, "hunter2"));
  }

  // The trace on the USB console: the answer is printed, q=0, and only the command, never what follows it.
  {
    CHECK(has(type("trace"), "trace off"));
    CHECK(has(type("trace on"), "trace on 30 min"));
    CHECK(has(type("0T5"), "#PS:ACK 0T5 ran q=0"));
    const std::string out = type("0T5 Zq7-hunter2");
    CHECK(has(out, "#PS:ACK 0T5 bad") && !has(out, "hunter2"));
    CHECK(has(type("trace off"), "trace off"));
    CHECK(!has(type("0T5"), "ACK"));
    CHECK(has(type("trace sideways"), "ERROR trace [on|off]"));
  }

  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
