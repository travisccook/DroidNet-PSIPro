// Host mock of the Arduino-ESP32 Preferences class (NVS), as far as the PSI firmware uses it.
// Mirrors the real API's signatures and failure behaviour:
//   * begin(name, readOnly) opens a namespace; a read-only begin() of a namespace that was never written fails;
//   * a put on an instance opened read-only, or never begun, writes nothing and returns 0;
//   * a get on an instance never begun returns the default;
//   * with g_prefs_full set every put fails, as on a full or worn-out flash;
//   * the store outlives the instances, per namespace (as flash does); g_prefs_reset() is a factory-fresh chip.
// g_prefs_writes counts every write that reached the store (put and remove), so a test can show that a write of
// the value already stored never happens. g_prefs_reads counts the gets, so a test can show that a frame makes none.
// Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <map>
#include <set>
#include <string>

#ifndef PSI_MOCK_STRING
#define PSI_MOCK_STRING
// The few members of Arduino's String that Preferences callers use.
struct String {
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  const char* c_str() const { return s.c_str(); }
  size_t length() const { return s.size(); }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator==(const char* o) const { return s == o; }
  bool operator!=(const char* o) const { return s != o; }
};
#endif

struct PrefsEntry { char type; uint32_t num; std::string str; };   // type: 'u' unsigned, 'b' bool, 's' string
inline std::map<std::string, std::map<std::string, PrefsEntry>> g_prefs_store;
inline std::set<std::string> g_prefs_namespaces;   // namespaces that exist (created by a writable begin)
inline unsigned g_prefs_writes = 0, g_prefs_reads = 0;
inline bool g_prefs_full = false;
inline void g_prefs_reset() { g_prefs_full = false; g_prefs_store.clear(); g_prefs_namespaces.clear(); g_prefs_writes = 0; }

class Preferences {
  std::string ns_;
  bool begun_ = false, ro_ = false;
  const PrefsEntry* find(const char* key, char type) const {
    g_prefs_reads++;
    if (!begun_ || !key) return nullptr;
    auto n = g_prefs_store.find(ns_);
    if (n == g_prefs_store.end()) return nullptr;
    auto e = n->second.find(key);
    return (e == n->second.end() || e->second.type != type) ? nullptr : &e->second;
  }
  size_t put(const char* key, const PrefsEntry& v, size_t ok) {
    if (!begun_ || ro_ || !key || !*key || g_prefs_full) return 0;
    g_prefs_store[ns_][key] = v;
    g_prefs_writes++;
    return ok;
  }
 public:
  bool begin(const char* name, bool readOnly = false, const char* partition = nullptr) {
    (void)partition;
    if (begun_ || !name || !*name) return false;
    if (readOnly && !g_prefs_namespaces.count(name)) return false;   // NVS_NOT_FOUND
    if (!readOnly) g_prefs_namespaces.insert(name);
    ns_ = name; ro_ = readOnly; begun_ = true;
    return true;
  }
  void end() { begun_ = false; }
  bool isKey(const char* key) const {
    if (!begun_ || !key) return false;
    auto n = g_prefs_store.find(ns_);
    return n != g_prefs_store.end() && n->second.count(key);
  }
  uint8_t getUChar(const char* key, uint8_t def = 0) const { const PrefsEntry* e = find(key, 'u'); return e ? (uint8_t)e->num : def; }
  size_t putUChar(const char* key, uint8_t v) { return put(key, PrefsEntry{'u', v, ""}, 1); }
  bool getBool(const char* key, bool def = false) const { const PrefsEntry* e = find(key, 'b'); return e ? e->num != 0 : def; }
  size_t putBool(const char* key, bool v) { return put(key, PrefsEntry{'b', v ? 1u : 0u, ""}, 1); }
  String getString(const char* key, String def = String()) const { const PrefsEntry* e = find(key, 's'); return e ? String(e->str.c_str()) : def; }
  size_t putString(const char* key, const char* v) { return put(key, PrefsEntry{'s', 0, v ? v : ""}, v ? strlen(v) : 0); }
  size_t putString(const char* key, String v) { return putString(key, v.c_str()); }
  bool remove(const char* key) {
    if (!begun_ || ro_ || !isKey(key)) return false;
    g_prefs_store[ns_].erase(key);
    g_prefs_writes++;
    return true;
  }
};
