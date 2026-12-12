// Host mock of Greg Hulette's WCB_Client (1.20.0), as far as the PSI firmware uses it: the calls are recorded, and a
// test plays the mesh with deliver() and deliverRaw(). Mirrors the real failure behaviour: nothing is sent before
// begin() succeeded, to a target outside 1-20, or with nothing to send.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

typedef void (*WCBCommandCallback)(uint8_t senderID, const char* command);
typedef void (*WCBStatusCallback)(uint8_t wcbID, bool online);
typedef bool (*WCBChannelMoveCallback)(uint8_t channel);
typedef void (*WCBRawPacketCallback)(const uint8_t* mac, const uint8_t* data, int len);

class WCB_Client {
 public:
  struct Sent { uint8_t target; std::string text; bool ensured; };
  struct SentRaw { uint8_t target; std::vector<uint8_t> data; };

  WCB_Client(uint8_t oct2, uint8_t oct3, const char* password, uint8_t quantity, uint8_t deviceId,
             WCBCommandCallback commandCb = nullptr, WCBStatusCallback statusCb = nullptr)
      : oct2(oct2), oct3(oct3), password(password ? password : ""), quantity(quantity), deviceId(deviceId),
        commandCb(commandCb), statusCb(statusCb) {}

  bool begin() { started = beginOk; return started; }
  void update() { updates++; }
  bool send(uint8_t target, const char* command, bool ensured = true) {
    if (!started || target < 1 || target > 20 || !command) return false;
    sent.push_back({target, command, ensured});
    return true;
  }
  bool sendRawPacket(uint8_t target, const uint8_t* data, size_t len) {
    if (!started || target < 1 || target > 20 || !data || !len) return false;
    sentRaw.push_back({target, std::vector<uint8_t>(data, data + len)});
    return true;
  }
  bool isOnline(uint8_t wcb) { return wcb >= 1 && wcb <= 20 && online[wcb - 1]; }
  void setIdentity(const char* t, const char* f, const char* h = nullptr, const char* c = nullptr) {
    type = t ? t : ""; fw = f ? f : ""; hwRev = h ? h : ""; caps = c ? c : "";
  }
  void setMeshChannel(uint8_t ch) { channel = ch; }
  void setChecksum(bool on) { checksum = on; }
  void onChannelMove(WCBChannelMoveCallback cb) { channelMoveCb = cb; }
  void onRawPacket(WCBRawPacketCallback cb) { rawCb = cb; }

  // ---- the test's side
  void deliver(uint8_t sender, const char* command) { if (commandCb) commandCb(sender, command); }
  void deliverRaw(const uint8_t* mac, const uint8_t* data, int len) { if (rawCb) rawCb(mac, data, len); }

  uint8_t oct2, oct3;
  std::string password;
  uint8_t quantity, deviceId;
  WCBCommandCallback commandCb;
  WCBStatusCallback statusCb;
  WCBChannelMoveCallback channelMoveCb = nullptr;
  WCBRawPacketCallback rawCb = nullptr;
  static inline bool nextBeginOk = true;                // what begin() answers on a client made from now on
  bool beginOk = nextBeginOk, started = false, checksum = true;
  uint8_t channel = 1;
  unsigned updates = 0;
  bool online[20] = {};
  std::string type, fw, hwRev, caps;
  std::vector<Sent> sent;
  std::vector<SentRaw> sentRaw;
};
