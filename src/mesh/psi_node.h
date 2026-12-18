// The board as a node of the WCB mesh (the ESP32 build, PSI_MESH): its number, name, role and mesh settings, the USB
// console that sets them, and the few #PS commands it takes from the mesh.
//
//   console:  mesh [show|pw|oct|ch|q|crc|id|name|off|restart], psi role front|rear; a line that starts with a digit or
//             '!' is a PSI command. Nothing typed is ever printed back: it may hold the mesh password.
//   mesh:     #PSI and #PSZQ are answered to the WCB that asked (";S0#PS:...": out of its USB port), #PSR restarts.
//             #PSL1 / #PSL0 / #PSL: the trace on, off, or asked (mesh_lines.h); #PSS: the mode, brightness and counts.
//   console:  trace [on|off], the same switch.
//             Number, name, role and mesh settings are USB only: a broadcast would give both PSIs the same number.
//
// The settings and their parsing are the HoloLifter's (esp32/shared/NodeConfig.h, a copy); it also has Wi-Fi profiles
// and a reply setting, which this board does not. Saving and restarting are the adapters' (PsiHooks).
// No ESP32 includes, so the host tests run this file as it is.
// Included by src/main.cpp after contract/ContractPSI.h. Everything here runs on the loop task.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stdio.h>
#include <string.h>
#include "../esp32/shared/NodeConfig.h"

#define PSI_BOARD "qtpys3"     // the hardware name: with the psi.* tag it selects the firmware image

struct PsiHooks {              // all of them set
  bool (*save)(const nodecfg::NodeConfig&);
  void (*restart)();
  bool (*onTrial)();           // the running image is not confirmed yet
  const char* fw; const char* slot;
};

static nodecfg::NodeConfig* g_node = nullptr;   // what is saved. Null until psiNodeInit(): mesh and console lines do nothing
static nodecfg::NodeConfig g_running;           // what this start runs with: a saved change waits for the next one
static bool g_runningFront = true;              // the role in the advert's tags, which wait too
static PsiHooks g_nodeHooks;

// `c` holds the loaded settings and must live as long as the firmware: the console commands change it.
inline void psiNodeInit(nodecfg::NodeConfig& c, const PsiHooks& h) {
  g_node = &c;
  g_nodeHooks = h;
  g_running = c;
  g_runningFront = psiRoleFront();
}

// True while a saved change waits for a restart.
inline bool psiNodeWaits() {
  const nodecfg::NodeConfig &a = *g_node, &b = g_running;
  return a.id != b.id || strcmp(a.alias, b.alias) != 0 || a.floorQ != b.floorQ || a.channel != b.channel ||
         a.oct2 != b.oct2 || a.oct3 != b.oct3 || a.checksum != b.checksum || strcmp(a.password, b.password) != 0 ||
         psiRoleFront() != g_runningFront;
}

inline const char* psiDefaultName(bool front) { return front ? "PSIFront" : "PSIRear"; }

// The mesh stays off while this is not null. It says what is missing, and the command for it.
inline const char* psiMeshBlocker(const nodecfg::NodeConfig& c) {
  if (!c.password[0]) return "a password: mesh pw <password>";
  if (!nodecfg::validId(c.id)) return "a board number: mesh id <1-19>";
  return nullptr;
}

// What the board is, whatever its name: the mesh advert's tags, 40 characters.
inline void psiTags(char* out, size_t n) {
  snprintf(out, n, "droidnet.contract contract." CONTRACT_VERSION " psi.%s", psiRoleFront() ? "front" : "rear");
}

uint8_t brightness();   // main.cpp

// "TRACE on 12 min" or "TRACE off", after `head`.
inline void psiTraceState(char* out, size_t n, const char* head) {
  if (psiTraceOn()) snprintf(out, n, "%sTRACE on %u min", head, psiTraceMinutesLeft());
  else              snprintf(out, n, "%sTRACE off", head);
}

// A restart now would make the bootloader go back to the previous image.
static const char* const PSI_ON_TRIAL = "new firmware is on trial, try again in 30 s";

// ---- #PS commands from the mesh ----------------------------------------------------------------------------------
// True: it was a #PS line, handled or refused. False: not ours.
inline bool psiNodeMeshLine(uint8_t sender, const char* line) {
  if (strncmp(line, "#PS", 3) != 0) return false;
  // "#PS:" is an answer, another PSI's or our own coming back: answering it could go on for ever between two boards.
  if (!g_node || line[3] == ':') return true;

  char out[188];                                        // one mesh command is at most 187 characters
  const char* refused = "unknown command";
  if (strcmp(line, "#PSI") == 0) {
    snprintf(out, sizeof out, ";S0#PS:INFO ver=%s board=" PSI_BOARD " slot=%s", g_nodeHooks.fw, g_nodeHooks.slot);
    refused = nullptr;
  } else if (strcmp(line, "#PSR") == 0) {
    if (!g_nodeHooks.onTrial()) { g_nodeHooks.restart(); return true; }
    refused = PSI_ON_TRIAL;
  } else if (line[3] == 'L' && (line[4] == '\0' || ((line[4] == '0' || line[4] == '1') && line[5] == '\0'))) {
    if (line[4]) psiTraceSet(line[4] == '1');
    psiTraceState(out, sizeof out, ";S0#PS:");
    refused = nullptr;
  } else if (line[3] == 'L') {
    refused = "#PSL1, #PSL0 or #PSL";
  } else if (strcmp(line, "#PSS") == 0) {
    const PsiCounts& c = g_psiCounts;
    snprintf(out, sizeof out,
             ";S0#PS:STAT mode=%d bright=%u rx=%lu ran=%lu other=%lu held=%lu no-mode=%lu bad=%lu contract=%lu "
             "dropped=%u lost=%u trace=%s",
             lastPSIeventCode, (unsigned)brightness(), (unsigned long)c.rx, (unsigned long)c.ran, (unsigned long)c.other,
             (unsigned long)c.held, (unsigned long)c.nomode, (unsigned long)c.bad, (unsigned long)c.contract,
             (unsigned)meshQueue.dropped(), (unsigned)meshRepliesLost, psiTraceOn() ? "on" : "off");
    refused = nullptr;
  } else if (line[3] == 'Z') {                          // the HoloLifter's #HLZ family, of which only the query
    char hl[CMD_MAX_LENGTH];
    nodecfg::ZCmd z;
    snprintf(hl, sizeof hl, "#HL%s", line + 3);
    if (nodecfg::parseZ(hl, z) && z.type == nodecfg::ZType::QUERY) {
      // What the board answers to now, not what is saved for the next start.
      snprintf(out, sizeof out, ";S0#PS:NODE id=%u name=%s role=%s ch=%u q=%u%s", (unsigned)g_running.id, g_running.alias,
               psiRoleFront() ? "front" : "rear", (unsigned)g_running.channel, (unsigned)g_running.floorQ,
               psiNodeWaits() ? " waiting=restart" : "");
      refused = nullptr;
    } else {
      refused = "only #PSZQ here, the node settings are USB only";
    }
  }
  if (refused) snprintf(out, sizeof out, ";S0#PS:ERR %s", refused);
  psiReply(sender, out);
  return true;
}

// ---- the USB console ---------------------------------------------------------------------------------------------
inline void psiSay(const char* text) { psiReply(0, text); }
inline void psiSayError(const char* why) {
  char out[128];
  snprintf(out, sizeof out, "ERROR %s", why);
  psiSay(out);
}

// Saves `next`, then makes it the settings in use: a save that fails changes nothing.
inline bool psiNodeSave(const nodecfg::NodeConfig& next) {
  if (!g_nodeHooks.save(next)) { psiSayError("not saved"); return false; }
  *g_node = next;
  return true;
}

inline void psiConsoleShow() {
  const nodecfg::NodeConfig& c = *g_node;
  const char* blocker = psiMeshBlocker(c);
  char out[128];
  if (meshSend)     psiSay("mesh: up");
  else if (blocker) { snprintf(out, sizeof out, "mesh: off, it needs %s", blocker); psiSay(out); }
  else              psiSay("mesh: not started");
  snprintf(out, sizeof out, "  id=%u name=%s role=%s", (unsigned)c.id, c.alias, psiRoleFront() ? "front" : "rear");
  psiSay(out);
  snprintf(out, sizeof out, "  ch=%u q=%u oct=%02X:%02X crc=%s pw=%s", (unsigned)c.channel, (unsigned)c.floorQ,
           (unsigned)c.oct2, (unsigned)c.oct3, c.checksum ? "on" : "off", c.password[0] ? "set" : "none");
  psiSay(out);
  snprintf(out, sizeof out, "  fw=%s board=" PSI_BOARD " slot=%s", g_nodeHooks.fw, g_nodeHooks.slot);
  psiSay(out);
  snprintf(out, sizeof out, "  lost: lines=%u answers=%u", (unsigned)meshQueue.dropped(), (unsigned)meshRepliesLost);
  psiSay(out);
  if (!psiNodeWaits()) {
    psiSay("  (changes to these, except the role, apply after: mesh restart)");
  } else if (meshSend) {
    snprintf(out, sizeof out, "  WAITING for mesh restart. Until then it runs as id=%u name=%s", (unsigned)g_running.id,
             g_running.alias);
    psiSay(out);
  } else {
    psiSay("  WAITING for mesh restart");
  }
}

// True when `word` is one of the space-separated words of `list`.
inline bool psiWordIn(const char* word, size_t len, const char* list) {
  for (const char* p = list; len && (p = strstr(p, word)); p++)
    if ((p == list || p[-1] == ' ') && (p[len] == ' ' || !p[len])) return true;
  return false;
}

inline void psiConsoleMesh(const char* line) {
  // The word after "mesh" first: the shared parser also knows settings this board does not have, and its hint
  // for an unknown word offers them.
  char word[9];
  const char* p = line + 4;
  while (*p == ' ') p++;
  size_t n = strcspn(p, " ");
  if (n >= sizeof word) n = sizeof word - 1;            // longer than any of them, so still none of them
  memcpy(word, p, n);
  word[n] = '\0';
  if (psiWordIn(word, n, "reply ssid pass clear maint")) { psiSayError("no such setting here"); return; }
  if (n && !psiWordIn(word, n, "show pw oct ch q crc id name off restart")) {
    psiSayError("mesh [show|pw|oct|ch|q|crc|id|name|off|restart]");
    return;
  }
  // These two take nothing after them. The shared parser would let it pass.
  if (p[n] && p[n + strspn(p + n, " ")]) {
    if (strcmp(word, "show") == 0)    { psiSayError("mesh show"); return; }
    if (strcmp(word, "restart") == 0) { psiSayError("mesh restart"); return; }
  }

  nodecfg::UsbCmd u;
  char usage[96];                                       // a fixed text: it never holds what was typed
  if (!nodecfg::parseUsb(line, u, usage, sizeof usage)) { psiSayError(usage); return; }
  if (u.type == nodecfg::UsbType::SHOW) { psiConsoleShow(); return; }
  if (u.type == nodecfg::UsbType::RESTART) {
    if (g_nodeHooks.onTrial()) { psiSayError(PSI_ON_TRIAL); return; }
    psiSay("restarting");
    g_nodeHooks.restart();
    return;
  }
  nodecfg::NodeConfig next = *g_node;
  nodecfg::applyUsb(u, next);
  if (!psiNodeSave(next)) return;
  psiSay(u.type == nodecfg::UsbType::ID || u.type == nodecfg::UsbType::NAME
             ? "OK saved. Name, number and tags apply after: mesh restart"
             : "OK saved. Applies after: mesh restart");
  const char* blocker = psiMeshBlocker(next);
  if (blocker && u.type != nodecfg::UsbType::MESH_OFF) {
    char out[128];
    snprintf(out, sizeof out, "The mesh still needs %s", blocker);
    psiSay(out);
  }
}

// The role applies at once. The default name goes with it; a name of the owner's own stays.
inline void psiConsoleRole(bool front) {
  const bool was = psiRoleFront();
  psiSetRoleFront(front);
  if (psiRoleFront() != front) { psiSayError("not saved"); return; }
  if (strcmp(g_node->alias, psiDefaultName(!front)) == 0) {
    nodecfg::NodeConfig next = *g_node;
    snprintf(next.alias, sizeof next.alias, "%s", psiDefaultName(front));
    if (!psiNodeSave(next)) { psiSetRoleFront(was); return; }
  }
  char out[128];
  snprintf(out, sizeof out, "OK role=%s name=%s. Name, number and tags apply after: mesh restart",
           front ? "front" : "rear", g_node->alias);
  psiSay(out);
}

// `line` has no spaces around it and is not empty.
inline void psiConsoleLine(const char* line) {
  if (!g_node) return;
  if ((line[0] >= '0' && line[0] <= '9') || line[0] == '!') { psiTakeLine(0, line, (uint32_t)millis()); return; }
  const size_t n = strcspn(line, " ");
  if (n == 4 && strncmp(line, "mesh", n) == 0) { psiConsoleMesh(line); return; }
  if (n == 3 && strncmp(line, "psi", n) == 0) {
    if (strcmp(line, "psi role front") == 0)     psiConsoleRole(true);
    else if (strcmp(line, "psi role rear") == 0) psiConsoleRole(false);
    else                                         psiSayError("psi role front|rear");
    return;
  }
  if (n == 5 && strncmp(line, "trace", n) == 0) {
    char out[40];
    if (strcmp(line, "trace on") == 0)       psiTraceSet(true);
    else if (strcmp(line, "trace off") == 0) psiTraceSet(false);
    else if (line[n])                        { psiSayError("trace [on|off]"); return; }
    psiTraceState(out, sizeof out, "");
    for (char* c = out; *c && *c != ' '; c++) *c = (char)(*c - 'A' + 'a');   // "trace on 30 min", as typed
    psiSay(out);
    return;
  }
  psiSay("Commands: mesh, psi role front|rear, trace [on|off], or a PSI command such as 4T5");
}

// One byte from the USB port. CR or LF ends a line; the spaces around it are dropped. A line longer than a PSI command
// may be (CMD_MAX_LENGTH - 1) is refused whole, never run cut.
inline void psiConsoleChar(char ch) {
  static char line[CMD_MAX_LENGTH];
  static uint8_t len = 0;
  static bool tooLong = false;
  if (ch != '\r' && ch != '\n') {
    if (ch == '\0' || (ch == ' ' && len == 0)) return;
    if (len < sizeof line - 1) line[len++] = ch;
    else tooLong = true;
    return;
  }
  while (len && line[len - 1] == ' ') len--;
  line[len] = '\0';
  const bool run = len > 0 && !tooLong, refuse = tooLong;
  len = 0;
  tooLong = false;
  if (refuse) psiSayError("line too long");
  else if (run) psiConsoleLine(line);
}
