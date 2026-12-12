// The board's mesh settings (shared/NodeConfig.h) in flash: the Preferences namespace "psimesh", with the HoloLifter's
// keys. The Wi-Fi profiles and the reply setting of that struct are not kept: this board has neither. Loop task only.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <Preferences.h>
#include <string.h>
#include "../mesh/psi_node.h"     // NodeConfig, and the default name of the role

// Anything missing or damaged is the default: no number, no password (so the mesh is off), the role's name.
inline void nodeStoreLoad(nodecfg::NodeConfig& c) {
  nodecfg::setDefaults(c, 0, psiDefaultName(psiRoleFront()));
  Preferences p;
  if (!p.begin("psimesh", true)) return;                // nothing was ever saved
  const uint8_t id = p.getUChar("id", 0), q = p.getUChar("q", c.floorQ), ch = p.getUChar("ch", c.channel);
  if (nodecfg::validId(id)) c.id = id;
  if (q <= 20) c.floorQ = q;
  if (nodecfg::validChannel(ch)) c.channel = ch;
  c.oct2 = p.getUChar("oct2", c.oct2);
  c.oct3 = p.getUChar("oct3", c.oct3);
  c.checksum = p.getBool("crc", c.checksum);
  const String alias = p.getString("alias"), pw = p.getString("pw");
  if (nodecfg::validAlias(alias.c_str())) strcpy(c.alias, alias.c_str());       // at most 24 characters
  if (nodecfg::validPassword(pw.c_str())) strcpy(c.password, pw.c_str());       // at most 39
  p.end();
}

// False when any of it did not reach the flash.
inline bool nodeStoreSave(const nodecfg::NodeConfig& c) {
  Preferences p;
  if (!p.begin("psimesh", false)) return false;
  bool ok = p.putUChar("id", c.id) && p.putUChar("q", c.floorQ) && p.putUChar("ch", c.channel) &&
            p.putUChar("oct2", c.oct2) && p.putUChar("oct3", c.oct3) && p.putBool("crc", c.checksum) &&
            p.putString("alias", c.alias);
  // putString() answers with the length, so an empty password ("mesh off") is read back instead.
  const size_t pw = p.putString("pw", c.password);
  ok = ok && (c.password[0] ? pw > 0 : p.getString("pw", "?").length() == 0);
  p.end();
  return ok;
}
