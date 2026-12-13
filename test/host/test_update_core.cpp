// Host unit tests for src/mesh/update_core.h: an update as a WCB relays it, against a fake flash. Every refusal has to
// leave the running firmware alone, so each one checks what did NOT happen too: nothing written, no switch, no restart.
//   test_update_core                  the tests
//   test_update_core <firmware.bin>   sends that image through the receiver: it must be accepted. This is how a board
//                                     that runs this firmware would judge it.
//   test_update_core <factory.bin> refused     the same, and it must be refused at its first piece
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#include "../../src/mesh/update_core.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fail = 0, g_total = 0;
#define CHECK(cond) do { g_total++; if(!(cond)){ g_fail++; \
  printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);} } while(0)

typedef std::vector<uint8_t> Bytes;
static const char PW[] = "test-only";
static const uint8_t ME = 7, RELAY = 2, RELAY2 = 3;
static const uint32_t SLOT = 0x1E0000;

// ---- the fake flash: writes down every call --------------------------------------------------------------------------
struct Ack { uint8_t to; OtaCtrl c; };
struct FakeFlash {
  std::string calls;                                    // "begin write write finish ack restart ..."
  Bytes slot;
  std::vector<Ack> acks;
  bool open = false, beginOk = true, writeOk = true, finishOk = true;
  const char* blocked = nullptr;                        // why no update may start now
  std::string said;                                     // "reason|reason|"
  uint32_t paused = 0;
  int count(const char* what) const {
    int n = 0;
    for (size_t at = 0; (at = calls.find(std::string(what) + " ", at)) != std::string::npos; at++) n++;
    return n;
  }
};
static FakeFlash F;
static void did(const char* what) { F.calls += what; F.calls += ' '; }
static uint32_t slotSize() { return SLOT; }
static bool doBegin(uint32_t) { did("begin"); if (F.beginOk) { F.open = true; F.slot.clear(); } return F.beginOk; }
static bool doWrite(const uint8_t* p, uint16_t n) {
  did("write");
  CHECK(F.open && n > 0);
  if (F.writeOk) F.slot.insert(F.slot.end(), p, p + n);
  return F.writeOk;
}
static bool doFinish() { did("finish"); CHECK(F.open); F.open = false; return F.finishOk; }
static void doAbort() { did("abort"); CHECK(F.open); F.open = false; }
static void doAck(uint8_t to, const OtaCtrl& c) { did("ack"); F.acks.push_back({to, c}); }
static const char* blocked() { return F.blocked; }
static void say(const char* why) { F.said += why; F.said += '|'; }
static void doPause(uint32_t ms) { did("pause"); F.paused += ms; }
static void doRestart() { did("restart"); }
static const FlashHooks HOOKS = {slotSize, doBegin, doWrite, doFinish, doAbort, doAck, blocked, say, doPause, doRestart};

static UpdateReceiver U;
static uint32_t g_now;
static void fresh(const char* pw = PW) { F = FakeFlash(); g_now = 1000; U.init(pw, ME, HOOKS); }

// ---- the relay's packets, as WCB_OTA.cpp fills them --------------------------------------------------------------------
static OtaCtrl ctrl(uint8_t type, uint16_t session, uint32_t size = 0, uint8_t relay = RELAY) {
  OtaCtrl c;
  memset(&c, 0, sizeof c);
  strncpy(c.pw, PW, sizeof c.pw - 1);
  c.type = type; c.target = ME; c.source = relay; c.chip = 1; c.session = session; c.imageSize = size;
  return c;
}
static OtaData piece(const Bytes& image, uint32_t offset, uint16_t session, uint8_t relay = RELAY) {
  OtaData d;
  memset(&d, 0, sizeof d);
  strncpy(d.pw, PW, sizeof d.pw - 1);
  d.type = 21; d.target = ME; d.source = relay; d.session = session; d.offset = offset;
  d.len = offset < image.size() ? (uint16_t)(image.size() - offset < 192 ? image.size() - offset : 192) : 0;
  if (d.len) memcpy(d.data, &image[offset], d.len);
  return d;
}
template <class P> static bool push(const P& p) { return U.push((const uint8_t*)&p, (int)sizeof p); }
// Delivers one packet and gives the board a pass. True: it was answered, once; or four times, when a restart follows.
template <class P> static bool sent(const P& p) {
  const size_t before = F.acks.size();
  const int restarts = F.count("restart");
  push(p);
  U.tick(++g_now);
  return F.acks.size() == before + (F.count("restart") > restarts ? 4 : 1);
}
// The last answer is this one, and is addressed as an answer is.
static bool answered(uint8_t status, uint32_t position, uint16_t session, uint8_t relay = RELAY) {
  if (F.acks.empty()) return false;
  const Ack& a = F.acks.back();
  return a.to == relay && a.c.type == 22 && a.c.target == relay && a.c.source == ME && a.c.session == session &&
         a.c.status == status && a.c.acked == position && strcmp(a.c.pw, PW) == 0;
}

// ---- images ----------------------------------------------------------------------------------------------------------
static const std::string MARK = "DROIDNET-IMAGE:PSI:qtpys3";
static Bytes image(size_t size, const std::string& marker = MARK, size_t at = 5000) {
  Bytes b(size);
  for (size_t i = 0; i < size; i++) b[i] = (uint8_t)(i * 31 + i / 256);
  b[0] = 0xE9;
  const uint8_t app[4] = {0x32, 0x54, 0xCD, 0xAB};      // the app descriptor starts with this
  if (size >= 36) memcpy(&b[32], app, 4);
  if (!marker.empty()) memcpy(&b[at], marker.data(), marker.size());
  return b;
}
static void begin(const Bytes& b, uint16_t session) {
  CHECK(sent(ctrl(20, session, (uint32_t)b.size())) && answered(0, 0, session) && U.active());
}
static uint32_t sendFrom(const Bytes& b, uint32_t offset, uint16_t session, uint32_t upTo = 0xFFFFFFFF) {
  for (; offset < b.size() && offset < upTo; offset += 192) {
    const OtaData d = piece(b, offset, session);
    CHECK(sent(d) && answered(0, offset + d.len, session));   // every packet, with the position after it
  }
  return offset;
}
// The board still has its firmware, and nothing is left open.
static bool untouched() { return F.count("restart") == 0 && !F.open && !U.active(); }

// ---- the tests -------------------------------------------------------------------------------------------------------
static void test_layout() {
  CHECK(sizeof(OtaCtrl) == 55 && sizeof(OtaData) == 243);
  // As WCB_OTA.h has them: the fields that are not where a compiler would put them by itself.
  CHECK(offsetof(OtaCtrl, type) == 40 && offsetof(OtaCtrl, session) == 45 && offsetof(OtaCtrl, imageSize) == 47);
  CHECK(offsetof(OtaCtrl, acked) == 51);
  CHECK(offsetof(OtaData, session) == 43 && offsetof(OtaData, len) == 45 && offsetof(OtaData, offset) == 47);
  CHECK(offsetof(OtaData, data) == 51);
}

static void test_whole_image() {
  fresh();
  const Bytes b = image(10000);
  begin(b, 77);
  sendFrom(b, 0, 77);
  CHECK(F.count("finish") == 0);
  CHECK(sent(ctrl(23, 77)) && answered(0, 0, 77));      // the session is over: the position is 0, as a WCB answers
  CHECK(F.slot == b && F.count("begin") == 1 && F.count("finish") == 1 && F.count("abort") == 0);
  // The answer goes out before the restart, and three times more: a lost one would read as a failure.
  const std::string tail = "finish ack pause ack pause ack pause ack restart ";
  CHECK(F.paused == 3 * 80);
  for (size_t i = F.acks.size() - 4; i < F.acks.size(); i++)
    CHECK(F.acks[i].to == RELAY && memcmp(&F.acks[i].c, &F.acks.back().c, sizeof(OtaCtrl)) == 0);
  CHECK(F.calls.size() > tail.size() && F.calls.compare(F.calls.size() - tail.size(), tail.size(), tail) == 0);
  CHECK(!U.active());
  // The answer's other fields are zero, the password's unused bytes too.
  const OtaCtrl& a = F.acks.back().c;
  CHECK(a.chip == 0 && a.imageSize == 0);
  for (size_t i = strlen(PW); i < sizeof a.pw; i++) CHECK(a.pw[i] == 0);
}

static void test_lost_and_repeated() {
  fresh();
  const Bytes b = image(10000);
  begin(b, 5);
  sendFrom(b, 0, 5, 2 * 192);
  for (int k = 3; k < 6; k++) CHECK(sent(piece(b, k * 192, 5)) && answered(0, 2 * 192, 5));   // the third was lost
  CHECK(F.count("write") == 2 && F.slot.size() == 2 * 192);
  sendFrom(b, 2 * 192, 5, 4 * 192);
  const int writes = F.count("write");
  CHECK(sent(piece(b, 3 * 192, 5)) && answered(0, 4 * 192, 5));   // its answer was lost: sent again
  CHECK(sent(piece(b, 0, 5)) && answered(0, 4 * 192, 5));
  CHECK(F.count("write") == writes);
  // A piece with nothing in it changes nothing.
  OtaData none = piece(b, 4 * 192, 5);
  none.len = 0;
  CHECK(sent(none) && answered(0, 4 * 192, 5) && F.count("write") == writes);
  sendFrom(b, 4 * 192, 5);
  CHECK(sent(ctrl(23, 5)) && answered(0, 0, 5) && F.slot == b && F.count("restart") == 1);
}

static void test_begin_refused() {
  OtaCtrl esp32 = ctrl(20, 9, 10000);
  esp32.chip = 0;
  // Each says why, once, and not before tick(): push() is the Wi-Fi task.
  for (const OtaCtrl& c : {esp32, ctrl(20, 9, 0), ctrl(20, 9, SLOT + 1), ctrl(20, 9, 0xFFFFFFFF)}) {
    fresh();
    CHECK(push(c) && F.said.empty());
    U.tick(++g_now);
    CHECK(F.acks.size() == 1 && answered(1, 0, 9) && F.count("begin") == 0 && untouched());
    CHECK(F.said == (c.chip ? "the image is empty or too big for its slot|" : "the image is not for an ESP32-S3|"));
  }
  fresh();                                              // a show is armed, or the firmware is on trial
  F.blocked = "not now";
  CHECK(sent(ctrl(20, 9, 10000)) && answered(1, 0, 9) && F.count("begin") == 0 && untouched() && F.said == "not now|");
  fresh();                                              // the flash says no
  F.beginOk = false;
  CHECK(sent(ctrl(20, 9, 10000)) && answered(1, 0, 9) && !U.active() && F.count("abort") == 0);
  CHECK(F.said == "flash error|");
  fresh();                                              // as big as the slot is not too big
  CHECK(sent(ctrl(20, 9, SLOT)) && answered(0, 0, 9) && U.active() && F.said.empty());
}

static void test_not_ours() {
  fresh();
  const Bytes b = image(10000);
  OtaCtrl c = ctrl(20, 1, 10000);
  const OtaCtrl good = c;
  c.pw[0] = 'T';                       CHECK(!push(c));
  c = good; c.pw[strlen(PW)] = 'x';    CHECK(!push(c));            // ours is only the start of it
  c = good; c.pw[strlen(PW) - 1] = 0;  CHECK(!push(c));            // and it is only the start of ours
  c = good; memset(c.pw, 0, 40);       CHECK(!push(c));
  c = good; memset(c.pw, 'x', 40);     CHECK(!push(c));            // never ends
  c = good; c.target = ME + 1;         CHECK(!push(c));
  c = good; c.target = 0;              CHECK(!push(c));
  for (int source : {0, (int)ME, 21, 255}) { c = good; c.source = (uint8_t)source; CHECK(!push(c)); }   // no one to answer
  for (int type : {0, 5, 19, 21, 22, 25}) { c = good; c.type = (uint8_t)type; CHECK(!push(c)); }        // 22: an answer
  OtaData d = piece(b, 0, 1);
  d.type = 20;
  CHECK(!push(d));
  uint8_t raw[300] = {0};
  memcpy(raw, &good, sizeof good);
  for (int len : {-1, 0, 1, 40, 54, 56, 226, 242, 244, 252, 300}) CHECK(!U.push(raw, len));
  CHECK(!U.push(nullptr, 55));
  U.tick(++g_now);
  CHECK(F.calls.empty() && !U.active());                // no answer at all

  // In a session, too, such a packet changes nothing.
  begin(b, 1);
  F.calls.clear();
  d = piece(b, 0, 1); d.pw[3] ^= 1;    CHECK(!push(d));
  c = ctrl(24, 1); c.pw[3] ^= 1;       CHECK(!push(c));
  U.tick(++g_now);
  CHECK(F.calls.empty() && U.active());

  // Without a password there is no update, not even for a packet that has none either.
  fresh("");
  c = good; memset(c.pw, 0, 40);       CHECK(!push(c));

  // The longest password a board can have, 39 characters, compared to the end.
  const std::string longest(39, 'p');
  fresh(longest.c_str());
  c = good; memset(c.pw, 0, 40); memcpy(c.pw, longest.data(), 39);
  CHECK(push(c));
  c.pw[39] = 'p';                      CHECK(!push(c));
  c.pw[39] = 0; c.pw[38] = 'q';        CHECK(!push(c));
}

static void test_end_refused() {
  const Bytes b = image(10000);
  fresh();                                              // early
  begin(b, 4);
  sendFrom(b, 0, 4, 9600);
  CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.count("finish") == 0 && F.count("abort") == 1 && untouched());

  fresh();                                              // the image is damaged
  F.finishOk = false;
  begin(b, 4);
  sendFrom(b, 0, 4);
  CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.count("finish") == 1 && F.count("abort") == 0 && untouched());

  // No marker, or another image's. The same chip runs the Flthy's.
  for (const char* other : {"", "DROIDNET-IMAGE:FLTHY:qtpys3", "DROIDNET-IMAGE:PSI:qtpys", "DROIDNET-IMAGE:PSI-qtpys3",
                            "droidnet-image:psi:qtpys3"}) {
    fresh();
    const Bytes wrong = image(10000, other);
    begin(wrong, 4);
    sendFrom(wrong, 0, 4);
    CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.count("finish") == 0 && F.count("abort") == 1 && untouched());
  }

  // A marker seen in the last image says nothing about this one.
  fresh();
  begin(b, 4);
  sendFrom(b, 0, 4);
  const Bytes none = image(10000, "");
  begin(none, 5);
  sendFrom(none, 0, 5);
  CHECK(sent(ctrl(23, 5)) && answered(1, 0, 5) && F.count("finish") == 0 && untouched());

  fresh();                                              // nothing was started
  CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.calls == "ack ");
}

// The first piece has to show an app image: firmware.factory.bin holds the same marker, after the bootloader.
static void test_not_an_app() {
  Bytes factory = image(10000);
  const Bytes app = factory;
  memset(&factory[32], 0, 4);
  factory[32] = 0x50;                                   // the bootloader's own descriptor
  for (size_t k = 0; k < 5; k++) {                      // that, and each of the four bytes wrong by one bit
    fresh();
    Bytes b = k ? app : factory;
    if (k) b[31 + k] ^= 1;
    begin(b, 4);
    CHECK(sent(piece(b, 0, 4)) && answered(1, 0, 4));
    CHECK(F.count("write") == 0 && F.count("abort") == 1 && untouched());
    CHECK(F.said == "this is not an app image (firmware.factory.bin is for USB)|");
    CHECK(sent(piece(b, 192, 4)) && answered(1, 0, 4));   // it stays over, and END does not help
    CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.count("finish") == 0 && F.count("write") == 0);
  }
  // A first piece that ends before those bytes do cannot show it. No relay sends one: refused too, or the check could be
  // walked around. 36 bytes are enough, and so is a repeated first piece with nothing in it.
  for (uint16_t len : {1, 32, 35, 36}) {
    fresh();
    begin(app, 4);
    OtaData d = piece(app, 0, 4);
    d.len = 0;
    CHECK(sent(d) && answered(0, 0, 4));
    d.len = len;
    memset(d.data + len, 0, sizeof d.data - len);
    if (len < 36) memcpy(d.data + 32, &app[32], 4);     // what is past the length does not count
    CHECK(sent(d) && (len < 36 ? answered(1, 0, 4) && untouched() : answered(0, 36, 4) && U.active()));
    CHECK(F.count("write") == (len < 36 ? 0 : 1));
  }
  // An image that is all in one short piece, with the marker and nothing else.
  fresh();
  const Bytes tiny(MARK.begin(), MARK.end());
  begin(tiny, 4);
  CHECK(sent(piece(tiny, 0, 4)) && answered(1, 0, 4) && untouched());
  // Only the first piece is looked at: the same place in a later one is code.
  fresh();
  Bytes later = app;
  memset(&later[192 + 32], 0, 4);
  begin(later, 4);
  sendFrom(later, 0, 4);
  CHECK(sent(ctrl(23, 4)) && answered(0, 0, 4));
}

static void test_too_much() {
  const Bytes b = image(10000);
  fresh();                                              // the last piece runs past the size BEGIN gave
  CHECK(sent(ctrl(20, 4, 1000)) && answered(0, 0, 4));
  sendFrom(b, 0, 4, 960);
  CHECK(sent(piece(b, 960, 4)) && answered(1, 0, 4));   // this answer already says so
  CHECK(F.slot.size() == 960 && F.count("abort") == 1 && untouched());

  fresh();                                              // more bytes than a packet has room for
  CHECK(sent(ctrl(20, 4, SLOT)) && answered(0, 0, 4));
  for (int len : {193, 65535}) {
    OtaData d = piece(b, 0, 4);
    d.len = (uint16_t)len;
    if (!U.active()) CHECK(sent(ctrl(20, 4, SLOT)));
    CHECK(sent(d) && answered(1, 0, 4) && F.count("write") == 0 && untouched());
  }

  fresh();                                              // offset + length wraps to a place inside the image
  begin(b, 4);
  sendFrom(b, 0, 4, 192);
  OtaData d = piece(b, 192, 4);
  d.offset = 0xFFFFFFFF - 91;
  CHECK(sent(d) && answered(0, 192, 4) && F.count("write") == 1);
  d.offset = 10000;                                     // at the end, and not the piece that is next
  CHECK(sent(d) && answered(0, 192, 4) && F.count("write") == 1);
  // A whole image, and a piece after it.
  sendFrom(b, 192, 4);
  d.offset = 10000; d.len = 1;
  CHECK(sent(d) && answered(1, 0, 4) && F.slot == b && F.count("abort") == 1 && untouched());
}

static void test_write_fails() {
  fresh();
  const Bytes b = image(10000);
  begin(b, 4);
  sendFrom(b, 0, 4, 384);
  F.writeOk = false;
  CHECK(sent(piece(b, 384, 4)) && answered(1, 0, 4) && F.count("abort") == 1 && untouched());
  F.writeOk = true;
  CHECK(sent(piece(b, 384, 4)) && answered(1, 0, 4) && F.count("write") == 3);   // it stays over
  CHECK(sent(ctrl(23, 4)) && answered(1, 0, 4) && F.count("finish") == 0 && untouched());
}

static void test_other_sessions() {
  fresh();
  const Bytes b = image(10000);
  CHECK(sent(piece(b, 0, 6)) && answered(1, 0, 6) && F.count("write") == 0);    // none is running
  begin(b, 4);
  sendFrom(b, 0, 4, 384);
  F.calls.clear();
  CHECK(sent(piece(b, 384, 6)) && answered(1, 384, 6));                         // another number
  CHECK(sent(piece(b, 384, 4, RELAY2)) && answered(1, 384, 4, RELAY2));         // the same number, another relay
  CHECK(sent(ctrl(23, 6)) && answered(1, 384, 6));
  CHECK(sent(ctrl(23, 4, 0, RELAY2)) && answered(1, 384, 4, RELAY2));
  CHECK(sent(ctrl(24, 6)) && answered(0, 0, 6));                                // that one is not running: done
  CHECK(sent(ctrl(24, 4, 0, RELAY2)) && answered(0, 0, 4, RELAY2));
  CHECK(F.calls == "ack ack ack ack ack ack " && U.active());                   // ours goes on
  sendFrom(b, 384, 4);
  CHECK(sent(ctrl(23, 4)) && answered(0, 0, 4) && F.slot == b);
}

static void test_abort() {
  fresh();
  const Bytes b = image(10000);
  begin(b, 4);
  sendFrom(b, 0, 4, 384);
  CHECK(sent(ctrl(24, 4)) && answered(0, 0, 4) && F.count("abort") == 1 && untouched());
  CHECK(sent(ctrl(24, 4)) && answered(0, 0, 4) && F.count("abort") == 1);       // its answer was lost: sent again
}

static void test_time_limit() {
  fresh();
  const Bytes b = image(10000);
  begin(b, 4);
  sendFrom(b, 0, 4, 384);
  const uint32_t last = g_now;
  U.tick(last + 30000);
  CHECK(U.active() && F.count("abort") == 0);
  U.tick(last + 30001);
  CHECK(F.count("abort") == 1 && untouched());
  U.tick(last + 90000);
  CHECK(F.count("abort") == 1);
  g_now = last + 90000;
  begin(b, 5);                                          // the second try starts at 0, and works
  sendFrom(b, 0, 5);
  CHECK(sent(ctrl(23, 5)) && answered(0, 0, 5) && F.slot == b);

  // A repeated packet is a sender that is still there. Another session's is not. The clock may wrap.
  fresh();
  g_now = 0xFFFFFFFF - 20000;
  begin(b, 4);
  sendFrom(b, 0, 4, 192);
  g_now += 29000;
  CHECK(sent(piece(b, 0, 4)) && answered(0, 192, 4));
  g_now += 29000;
  CHECK(sent(piece(b, 0, 9)) && answered(1, 192, 9) && U.active());
  U.tick(g_now + 1100);
  CHECK(!U.active() && F.count("abort") == 1);

  // A packet that waited while the loop was busy counts before the limit does.
  fresh();
  begin(b, 4);
  CHECK(push(piece(b, 0, 4)));
  U.tick(g_now + 40000);
  CHECK(U.active() && answered(0, 192, 4));
}

static void test_begin_again() {
  fresh();
  const Bytes b = image(10000), c = image(7000, MARK, 100);
  begin(b, 4);
  sendFrom(b, 0, 4, 5760);
  begin(c, 5);
  CHECK(F.count("abort") == 1 && F.count("begin") == 2);
  CHECK(sent(piece(b, 5760, 4)) && answered(1, 0, 4));  // the old one is over
  sendFrom(c, 0, 5);
  CHECK(sent(ctrl(23, 5)) && answered(0, 0, 5) && F.slot == c);
  // Refused, it still ends the old one, as on a WCB: the sender has given that up.
  fresh();
  begin(b, 4);
  CHECK(sent(ctrl(20, 5, 0)) && answered(1, 0, 5) && F.count("abort") == 1 && untouched());
}

static void test_queue() {
  fresh();
  const Bytes b = image(10000);
  CHECK(push(ctrl(20, 4, 10000)));
  for (int k = 0; k < 11; k++) CHECK(push(piece(b, k * 192, 4)));
  CHECK(!push(piece(b, 11 * 192, 4)));                  // the 13th
  CHECK(F.calls.empty());                               // the Wi-Fi task only copies
  U.tick(++g_now);
  CHECK(F.acks.size() == 12 && answered(0, 11 * 192, 4) && F.slot.size() == 11 * 192);
  sendFrom(b, 11 * 192, 4);                             // and the slots are free again, in order
  CHECK(sent(ctrl(23, 4)) && answered(0, 0, 4) && F.slot == b);
}

static bool scan(const std::string& s, size_t cut = 0) {
  MarkerScan m;
  m.reset();
  m.feed((const uint8_t*)s.data(), cut);
  m.feed((const uint8_t*)s.data() + cut, s.size() - cut);
  return m.found();
}
static void test_marker() {
  for (size_t cut = 0; cut <= MARK.size(); cut++) CHECK(scan(MARK, cut));
  for (size_t n = 0; n < MARK.size(); n++) CHECK(!scan(MARK.substr(0, n)) && !scan(MARK.substr(n + 1)));
  // After the start of another one, cut at every place: the first attempt must not swallow the second.
  for (size_t n = 1; n < MARK.size(); n++)
    for (size_t cut = 0; cut <= n + MARK.size(); cut++) CHECK(scan(MARK.substr(0, n) + MARK, cut));
  CHECK(scan("DROIDNET-IMADROIDNET-IMAGE:PSI:qtpys3"));
  CHECK(scan("DROIDROIDNET-IMAGE:PSI:qtpys3"));         // the D in the middle starts it
  CHECK(!scan("DROIDNET-IMAGE:FLTHY:qtpys3") && !scan("DROIDNET-IMAGE:PSI:qtpys4") && !scan(""));
  CHECK(scan("DROIDNET-IMAGE:FLTHY:qtpys3 DROIDNET-IMAGE:PSI:qtpys3"));
  // Once found it stays found, until reset() (test_end_refused).
  MarkerScan m;
  m.reset();
  m.feed((const uint8_t*)MARK.data(), MARK.size());
  m.feed((const uint8_t*)"DROID", 5);
  CHECK(m.found());
  m.reset();
  CHECK(!m.found());

  // Across two packets of an update, at every place.
  for (size_t k = 0; k <= MARK.size(); k++) {
    fresh();
    const Bytes b = image(1000, MARK, 384 - k);
    begin(b, 4);
    sendFrom(b, 0, 4);
    CHECK(sent(ctrl(23, 4)) && answered(0, 0, 4) && F.count("finish") == 1);
  }
}

static int sendFile(const char* path, bool take) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("FAIL: cannot read %s\n", path); return 1; }
  Bytes b;
  uint8_t buf[4096];
  for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
  fclose(f);
  fresh();
  begin(b, 1);
  if (!take) {
    CHECK(sent(piece(b, 0, 1)) && answered(1, 0, 1) && F.count("write") == 0 && untouched());
    printf(g_fail ? "FAIL: the update receiver does not refuse %s\n" : "      and refuses %s\n", path);
    return g_fail ? 1 : 0;
  }
  sendFrom(b, 0, 1);
  CHECK(sent(ctrl(23, 1)) && answered(0, 0, 1) && F.slot == b && F.count("restart") == 1);
  if (g_fail) printf("FAIL: the update receiver refuses %s\n", path);
  else printf("      the update receiver takes it: %u bytes in %d pieces\n", (unsigned)b.size(), F.count("write"));
  return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
  if (argc > 1) return sendFile(argv[1], argc < 3);
  test_layout();
  test_whole_image();
  test_lost_and_repeated();
  test_begin_refused();
  test_not_ours();
  test_end_refused();
  test_not_an_app();
  test_too_much();
  test_write_fails();
  test_other_sessions();
  test_abort();
  test_time_limit();
  test_begin_again();
  test_queue();
  test_marker();
  printf("%s  %d/%d checks passed\n", g_fail ? "FAILURES" : "OK", g_total - g_fail, g_total);
  return g_fail ? 1 : 0;
}
