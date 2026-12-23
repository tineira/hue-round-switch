#pragma once

#include <map>
#include <string>
#include <vector>
#include "Arduino.h"

// In-memory NVS: namespace -> key -> value, shared by every Preferences object like the real one.
// Values are byte strings (strings, numbers in decimal, blobs as raw bytes).
//
// For the Wi-Fi list tests: writeLog() records every write in order ("put:<key>", "del:<key>",
// "clear"), and powerCutAfter(n) lets n more writes through, then fails every write (returns 0
// or false and changes nothing) until powerCutAfter(-1), like a power cut mid-sequence.
// roomFor(n) makes a string write fail when it does not fit in n bytes beside everything stored,
// the old value of the same key included, as in the real NVS; roomFor(0) is no limit.
class Preferences {
 public:
  static std::map<std::string, std::map<std::string, std::string>> &store() {
    static std::map<std::string, std::map<std::string, std::string>> s;
    return s;
  }
  static std::vector<std::string> &writeLog() {
    static std::vector<std::string> l;
    return l;
  }
  static long &writesLeft() {
    static long n = -1;
    return n;
  }
  static void powerCutAfter(long n) { writesLeft() = n; }

  static size_t &room() {
    static size_t n = 0;
    return n;
  }
  static void roomFor(size_t n) { room() = n; }

  bool begin(const char *name, bool readOnly = false) {
    ns_ = name ? name : "";
    ro_ = readOnly;
    open_ = true;
    return true;
  }
  void end() { open_ = false; }
  bool clear() {
    if (!write("clear")) {
      return false;
    }
    store()[ns_].clear();
    return true;
  }
  bool isKey(const char *key) { return find(key) != nullptr; }
  bool remove(const char *key) {
    if (!find(key) || !write(std::string("del:") + key)) {
      return false;
    }
    store()[ns_].erase(key);
    return true;
  }

  size_t putString(const char *key, const char *value) {
    if (!value || !fits(strlen(value)) || !write(std::string("put:") + key)) {
      return 0;
    }
    store()[ns_][key] = value;
    return strlen(value);
  }
  size_t putString(const char *key, const String &value) { return putString(key, value.c_str()); }
  String getString(const char *key, const String &def = String()) {
    const std::string *v = find(key);
    return v ? String(v->c_str()) : def;
  }

  size_t putBytes(const char *key, const void *value, size_t len) {
    if (!value || !write(std::string("put:") + key)) {
      return 0;
    }
    store()[ns_][key] = std::string(static_cast<const char *>(value), len);
    return len;
  }
  size_t getBytesLength(const char *key) {
    const std::string *v = find(key);
    return v ? v->size() : 0;
  }
  size_t getBytes(const char *key, void *buf, size_t maxLen) {
    const std::string *v = find(key);
    if (!v || v->size() > maxLen) {
      return 0;
    }
    memcpy(buf, v->data(), v->size());
    return v->size();
  }

  size_t putUChar(const char *key, uint8_t v) { return putNum(key, v, 1); }
  size_t putUShort(const char *key, uint16_t v) { return putNum(key, v, 2); }
  size_t putUInt(const char *key, uint32_t v) { return putNum(key, v, 4); }
  uint8_t getUChar(const char *key, uint8_t def = 0) { return static_cast<uint8_t>(getNum(key, def)); }
  uint16_t getUShort(const char *key, uint16_t def = 0) { return static_cast<uint16_t>(getNum(key, def)); }
  uint32_t getUInt(const char *key, uint32_t def = 0) { return static_cast<uint32_t>(getNum(key, def)); }

 private:
  std::string ns_;
  bool ro_ = false;
  bool open_ = false;

  static bool fits(size_t len) {
    if (room() == 0) {
      return true;
    }
    for (const auto &ns : store()) {
      for (const auto &kv : ns.second) {
        len += kv.second.size();
      }
    }
    return len <= room();
  }

  bool write(const std::string &what) {
    if (!open_ || ro_) {
      return false;
    }
    if (writesLeft() == 0) {
      return false;
    }
    if (writesLeft() > 0) {
      writesLeft()--;
    }
    writeLog().push_back(what);
    return true;
  }

  const std::string *find(const char *key) {
    auto n = store().find(ns_);
    if (n == store().end()) {
      return nullptr;
    }
    auto k = n->second.find(key);
    return k == n->second.end() ? nullptr : &k->second;
  }
  size_t putNum(const char *key, unsigned long v, size_t width) {
    if (!write(std::string("put:") + key)) {
      return 0;
    }
    store()[ns_][key] = std::to_string(v);
    return width;
  }
  unsigned long getNum(const char *key, unsigned long def) {
    const std::string *v = find(key);
    return v ? strtoul(v->c_str(), nullptr, 10) : def;
  }
};
