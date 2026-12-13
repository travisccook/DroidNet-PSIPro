// New firmware over the mesh: the receiving side of the WCB firmware's own relay protocol (WCB_OTA.h and .cpp, 7.1.2).
// Signal Booster gives the image to a WCB, which sends it here in pieces of 192 bytes; each is written to the spare
// slot and answered with how far this board has got, so the sender can go back after a loss.
//
// push() is for the Wi-Fi task and only copies. tick() does the rest, on the loop task. The flash, the radio and the
// restart are the adapter's (FlashHooks, src/esp32/): no ESP32 includes here, so the host tests run this file as it is.
//
// What ends an update leaves the running firmware in place: only FlashHooks::finish() switches the slot, and it is
// called for a whole image that carries this firmware's marker, and for nothing else.
//
// Where this is stricter than a WCB:
//   - an update belongs to the relay that began it as well as to its number, and only that relay can end or abort it;
//   - a length over 192 ends the update; a WCB cuts it to 192 and writes that;
//   - the first piece has to show an app image (firmware.factory.bin starts with the bootloader and holds the marker
//     too), so it has to be 36 bytes or more; every relay sends 192;
//   - END needs the marker: the chip number alone would let the Flthy's image in;
//   - a packet that names no one who could be answered (a source outside 1-20, or this board) is ignored.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "mesh_lock.h"

static const uint8_t OTA_BEGIN = 20, OTA_DATA = 21, OTA_ACK = 22, OTA_END = 23, OTA_ABORT = 24;
static const uint8_t OTA_CHIP_ESP32S3 = 1;
static const uint32_t APP_DESCRIPTOR = 0xABCD5432;      // an app image has this at offset 32, little endian
static const uint8_t APP_DESCRIPTOR_AT = 32;
static const uint32_t UPDATE_SILENCE_MS = 30000;        // longer than this without a packet ends the update

struct __attribute__((packed)) OtaCtrl {                // BEGIN, END, ABORT, and the answer (ACK)
  char pw[40];                                          // may not be terminated
  uint8_t type, target, source, chip, status;           // status: 0 good, 1 refused or over
  uint16_t session;
  uint32_t imageSize, acked;
};
struct __attribute__((packed)) OtaData {
  char pw[40];
  uint8_t type, target, source;
  uint16_t session, len;
  uint32_t offset;
  uint8_t data[192];
};
static_assert(sizeof(OtaCtrl) == 55 && sizeof(OtaData) == 243, "the layout of WCB_OTA.h");

// What this firmware is. An update has to carry it, so it must be in our own image too: `used` keeps it there, and
// test/host/esp32_checks.sh looks. The scanner reads this same array, so the image holds it once and no second copy
// could stand in for it.
__attribute__((used)) static const char IMAGE_MARKER[] = "DROIDNET-IMAGE:PSI:qtpys3";

// Finds the marker in an image that comes in pieces.
class MarkerScan {
 public:
  void reset() { _n = 0; _found = false; }
  void feed(const uint8_t* p, size_t len) {
    for (; len && !_found; p++, len--) {
      while (_n && *p != (uint8_t)IMAGE_MARKER[_n]) _n = shorter(_n);
      if (*p == (uint8_t)IMAGE_MARKER[_n]) _n++;
      _found = _n == sizeof IMAGE_MARKER - 1;
    }
  }
  bool found() const { return _found; }

 private:
  // The marker's first n bytes were just read. How many of its first bytes are also the last ones of those?
  static uint8_t shorter(uint8_t n) {
    uint8_t k = n - 1;
    while (k && memcmp(IMAGE_MARKER, IMAGE_MARKER + n - k, k) != 0) k--;
    return k;
  }
  uint8_t _n = 0;                                       // bytes of the marker matched so far
  bool _found = false;
};

struct FlashHooks {                                     // all of them set, all called on the loop task
  uint32_t (*slotSize)();
  bool (*begin)(uint32_t size); bool (*write)(const uint8_t*, uint16_t);
  bool (*finish)();                                     // checks the image and switches the boot slot
  void (*abort)();
  void (*ack)(uint8_t relay, const OtaCtrl&);
  const char* (*blocked)();                             // null: an update may start. Else why not
  void (*say)(const char* why);                         // a refusal, for the USB port: its answer has no reason in it
  void (*pause)(uint32_t ms);
  void (*restart)();
};

class UpdateReceiver {
 public:
  // Before the radio starts: push() reads what is set here.
  void init(const char* password, uint8_t myId, const FlashHooks& flash) {
    memset(_pw, 0, sizeof _pw);
    strncpy(_pw, password, sizeof _pw - 1);
    _id = myId;
    _flash = flash;
    _head = _count = 0;
    _active = false;
  }

  // Wi-Fi task. False: not an update packet for this board with this mesh's password, or all 12 slots are full (the
  // sender goes back to the position it was told last).
  bool push(const uint8_t* raw, int len) {
    if (!raw || (len != (int)sizeof(OtaCtrl) && len != (int)sizeof(OtaData))) return false;
    const OtaCtrl& p = *(const OtaCtrl*)raw;            // both packets begin alike, up to the source
    const bool known = len == (int)sizeof(OtaData) ? p.type == OTA_DATA
                                                   : p.type == OTA_BEGIN || p.type == OTA_END || p.type == OTA_ABORT;
    if (!known || p.target != _id || p.source < 1 || p.source > 20 || p.source == _id) return false;
    // All 40 bytes at most; _pw always ends inside them.
    if (!_pw[0] || strncmp(p.pw, _pw, sizeof _pw) != 0) return false;
    _lock.lock();
    const bool room = _count < SLOTS;
    if (room) memcpy(&_queue[(_head + _count++) % SLOTS], raw, (size_t)len);
    _lock.unlock();
    return room;
  }

  // loop(), every pass.
  void tick(uint32_t now) {
    Packet p;
    for (uint8_t n = 0; n < SLOTS && pop(p); n++) handle(p, now);
    if (_active && now - _heardMs > UPDATE_SILENCE_MS) stop();
  }

  bool active() const { return _active; }               // loop task

 private:
  static const uint8_t SLOTS = 12;                      // as many as a WCB has: more than a sender has on its way
  union Packet { OtaCtrl ctrl; OtaData data; };

  bool pop(Packet& out) {
    _lock.lock();
    const bool any = _count > 0;
    if (any) {
      memcpy(&out, &_queue[_head], sizeof out);
      _head = (uint8_t)((_head + 1) % SLOTS);
      _count--;
    }
    _lock.unlock();
    return any;
  }

  void handle(const Packet& p, uint32_t now) {
    const uint8_t relay = p.ctrl.source;
    if (p.ctrl.type == OTA_DATA) {
      const uint16_t session = p.data.session;
      const bool ours = isOurs(relay, session);
      if (ours) { _heardMs = now; take(p.data); }
      answer(relay, session, ours && _active);          // after the write: one that failed has ended the update
      return;
    }
    const uint16_t session = p.ctrl.session;
    if (p.ctrl.type == OTA_BEGIN) {
      if (_active) stop();                              // the sender starts again
      const uint32_t size = p.ctrl.imageSize;
      const char* why = refusal(p.ctrl);
      _active = !why;
      if (why) {
        _flash.say(why);
      } else {
        _relay = relay; _session = session; _size = size;
        _written = 0; _heardMs = now;
        _marker.reset();
      }
      answer(relay, session, _active);
    } else if (p.ctrl.type == OTA_END) {
      const bool good = isOurs(relay, session) && end();
      answer(relay, session, good);
      if (good) {
        // After the restart nobody can ask for the answer again: END gets a refusal then. The relay passes each one on
        // as the same line, and a sender takes the first.
        for (uint8_t n = 0; n < 3; n++) { _flash.pause(80); answer(relay, session, true); }
        _flash.restart();
      }
    } else {                                            // ABORT of one that is not running: done already
      if (isOurs(relay, session)) stop();
      answer(relay, session, true, 0);
    }
  }

  bool isOurs(uint8_t relay, uint16_t session) const { return _active && relay == _relay && session == _session; }

  // Why this BEGIN is refused. Null: it is not, and the flash is open.
  const char* refusal(const OtaCtrl& c) {
    if (c.chip != OTA_CHIP_ESP32S3) return "the image is not for an ESP32-S3";
    if (c.imageSize == 0 || c.imageSize > _flash.slotSize()) return "the image is empty or too big for its slot";
    if (const char* why = _flash.blocked()) return why;
    return _flash.begin(c.imageSize) ? nullptr : "flash error";
  }

  static bool startsAnApp(const OtaData& d) {
    if (d.len < APP_DESCRIPTOR_AT + 4) return false;
    uint32_t found = 0;
    for (uint8_t i = 0; i < 4; i++) found |= (uint32_t)d.data[APP_DESCRIPTOR_AT + i] << (8 * i);
    return found == APP_DESCRIPTOR;
  }

  // Writes the piece that is next. Any other is a repeat, or one after a loss: the answer says where to go on.
  void take(const OtaData& d) {
    if (d.len > sizeof d.data) { stop(); return; }
    if (d.offset != _written || d.len == 0) return;
    if (_written == 0 && !startsAnApp(d)) {
      _flash.say("this is not an app image (firmware.factory.bin is for USB)");
      stop();
      return;
    }
    if (d.len > _size - _written || !_flash.write(d.data, d.len)) { stop(); return; }
    _marker.feed(d.data, d.len);
    _written += d.len;
  }

  // True: the new image starts at the next restart. The update is over either way.
  bool end() {
    if (_written != _size || !_marker.found()) { stop(); return false; }
    _active = false;
    return _flash.finish();
  }

  void stop() { _active = false; _flash.abort(); }

  void answer(uint8_t relay, uint16_t session, bool good) { answer(relay, session, good, _active ? _written : 0); }
  void answer(uint8_t relay, uint16_t session, bool good, uint32_t position) {
    OtaCtrl a;
    memset(&a, 0, sizeof a);
    memcpy(a.pw, _pw, sizeof a.pw);
    a.type = OTA_ACK;
    a.target = relay;
    a.source = _id;
    a.status = good ? 0 : 1;
    a.session = session;
    a.acked = position;
    _flash.ack(relay, a);
  }

  char _pw[40] = {0};
  uint8_t _id = 0;
  FlashHooks _flash = {};

  MeshLock _lock;                                       // for the three below
  Packet _queue[SLOTS];
  uint8_t _head = 0, _count = 0;

  bool _active = false;                                 // from here on: loop task only
  uint8_t _relay = 0;
  uint16_t _session = 0;
  uint32_t _size = 0, _written = 0, _heardMs = 0;
  MarkerScan _marker;
};
